import 'package:flutter/services.dart';

import 'dart:async';
import 'dart:convert';
import 'dart:math' as math;
import 'dart:typed_data';
import 'dart:ui';
import 'dart:ui' as ui show Image, instantiateImageCodec;

import 'package:flutter/foundation.dart' show listEquals;
import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/scheduler.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_inappwebview_platform_interface/flutter_inappwebview_platform_interface.dart'
    show IdGenerator;

import '../platform_util.dart';
import '_static_channel.dart';
import 'webview_creation_failure.dart';
import 'webview_render_mode.dart';

const Map<String, SystemMouseCursor> _cursors = {
  'none': SystemMouseCursors.none,
  'basic': SystemMouseCursors.basic,
  'click': SystemMouseCursors.click,
  'forbidden': SystemMouseCursors.forbidden,
  'wait': SystemMouseCursors.wait,
  'progress': SystemMouseCursors.progress,
  'contextMenu': SystemMouseCursors.contextMenu,
  'help': SystemMouseCursors.help,
  'text': SystemMouseCursors.text,
  'verticalText': SystemMouseCursors.verticalText,
  'cell': SystemMouseCursors.cell,
  'precise': SystemMouseCursors.precise,
  'move': SystemMouseCursors.move,
  'grab': SystemMouseCursors.grab,
  'grabbing': SystemMouseCursors.grabbing,
  'noDrop': SystemMouseCursors.noDrop,
  'alias': SystemMouseCursors.alias,
  'copy': SystemMouseCursors.copy,
  'disappearing': SystemMouseCursors.disappearing,
  'allScroll': SystemMouseCursors.allScroll,
  'resizeLeftRight': SystemMouseCursors.resizeLeftRight,
  'resizeUpDown': SystemMouseCursors.resizeUpDown,
  'resizeUpLeftDownRight': SystemMouseCursors.resizeUpLeftDownRight,
  'resizeUpRightDownLeft': SystemMouseCursors.resizeUpRightDownLeft,
  'resizeUp': SystemMouseCursors.resizeUp,
  'resizeDown': SystemMouseCursors.resizeDown,
  'resizeLeft': SystemMouseCursors.resizeLeft,
  'resizeRight': SystemMouseCursors.resizeRight,
  'resizeUpLeft': SystemMouseCursors.resizeUpLeft,
  'resizeUpRight': SystemMouseCursors.resizeUpRight,
  'resizeDownLeft': SystemMouseCursors.resizeDownLeft,
  'resizeDownRight': SystemMouseCursors.resizeDownRight,
  'resizeColumn': SystemMouseCursors.resizeColumn,
  'resizeRow': SystemMouseCursors.resizeRow,
  'zoomIn': SystemMouseCursors.zoomIn,
  'zoomOut': SystemMouseCursors.zoomOut,
};

SystemMouseCursor _getCursorByName(String name) =>
    _cursors[name] ?? SystemMouseCursors.basic;

/// The trackpad scroll-speed knob: how far the page moves per pixel of
/// finger travel. 1.0 is exact 1:1 tracking (measured); it was reported to
/// feel sluggish next to native precision-touchpad scrolling, which applies
/// gain plus inertia. Synthetic fling distances pass through this factor
/// too, so the glide scales together with the drag.
const double _kTrackpadGain = 1.5;

/// Converts trackpad pan pixels to WebView2 wheel units.
/// Mouse-wheel deltas are already wheel-derived and are not scaled.
///
/// WHEEL_DELTA (120) is one wheel notch and Chromium scrolls ~100px per
/// notch (measured against a real WebView2), so pan*120/100 gives exact 1:1
/// finger-to-page tracking, multiplied by the felt [_kTrackpadGain].
double _panToWheelUnits(double pan) => (pan * 120.0 / 100.0) * _kTrackpadGain;

// ~120 wheel units (one Chromium notch) per 10% pinch zoom: 120 / ln(1.1).
const double _kTrackpadPinchWheelScale = 1259.05;
const double _kTrackpadPinchNoiseThreshold = 0.001;

Offset _dominantAxis(Offset delta) =>
    delta.dx.abs() > delta.dy.abs() ? Offset(delta.dx, 0) : Offset(0, delta.dy);

/// Pointer button type
// Order must match InAppWebViewPointerEventKind (see in_app_webview.h)
enum PointerButton { none, primary, secondary, tertiary }

/// Pointer Event kind
// Order must match InAppWebViewPointerEventKind (see in_app_webview.h)
enum InAppWebViewPointerEventKind {
  activate,
  down,
  enter,
  leave,
  up,
  update,
  cancel,
}

/// Attempts to translate a button constant such as [kPrimaryMouseButton]
/// to a [PointerButton]
PointerButton _getButton(int value) {
  switch (value) {
    case kPrimaryMouseButton:
      return PointerButton.primary;
    case kSecondaryMouseButton:
      return PointerButton.secondary;
    case kTertiaryButton:
      return PointerButton.tertiary;
    default:
      return PointerButton.none;
  }
}

const MethodChannel _pluginChannel = IN_APP_WEBVIEW_STATIC_CHANNEL;

class CustomFlutterViewControllerValue {
  const CustomFlutterViewControllerValue({required this.isInitialized});

  final bool isInitialized;

  CustomFlutterViewControllerValue copyWith({bool? isInitialized}) {
    return CustomFlutterViewControllerValue(
      isInitialized: isInitialized ?? this.isInitialized,
    );
  }

  CustomFlutterViewControllerValue.uninitialized() : this(isInitialized: false);
}

/// The URL a creation request was going to load, read back from its creation
/// params. Hosts use it to match a failure to the content they requested.
String? _requestedUrlOf(dynamic arguments) {
  if (arguments is! Map) return null;
  final urlRequest = arguments['initialUrlRequest'];
  if (urlRequest is Map) {
    final url = urlRequest['url'];
    if (url != null) return url.toString();
  }
  final file = arguments['initialFile'];
  return file?.toString();
}

/// Controls a WebView and provides streams for various change events.
class CustomPlatformViewController
    extends ValueNotifier<CustomFlutterViewControllerValue> {
  final Completer<void> _creatingCompleter = Completer<void>();
  final String _creationRequestId = IdGenerator.generate();
  bool _initializeRequested = false;
  Future<void>? _disposeFuture;
  int _textureId = 0;
  bool _isDisposed = false;
  bool _disposeRequested = false;
  WindowsWebViewRenderMode _renderMode = WindowsWebViewRenderMode.composition;

  /// The rendering path, including the legacy composition compatibility default.
  ///
  /// Use the creation-details callback to obtain a verified native observation.
  WindowsWebViewRenderMode get renderMode => _renderMode;

  Future<void> get ready => _creatingCompleter.future;

  late MethodChannel _methodChannel;
  late EventChannel _eventChannel;
  StreamSubscription? _eventStreamSubscription;

  final StreamController<SystemMouseCursor> _cursorStreamController =
      StreamController<SystemMouseCursor>.broadcast();

  /// A stream reflecting the current cursor style.
  Stream<SystemMouseCursor> get _cursor => _cursorStreamController.stream;

  CustomPlatformViewController()
    : super(CustomFlutterViewControllerValue.uninitialized());

  /// Initializes the underlying platform view.
  ///
  /// [flutterViewId] is the [FlutterView] that hosts the widget; the native
  /// host window is parented under it. Null means the implicit view.
  Future<void> initialize({
    Function(int id)? onPlatformViewCreated,
    ValueChanged<WindowsWebViewCreationDetails>? onPlatformViewCreationDetails,
    Key? creationKey,
    dynamic arguments,
    int? flutterViewId,
  }) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    if (_initializeRequested) return _creatingCompleter.future;
    _initializeRequested = true;
    late final WindowsWebViewCreationResult created;
    try {
      final suppliedArguments = arguments as Map?;
      arguments = <dynamic, dynamic>{
        ...?suppliedArguments,
        'creationRequestId': _creationRequestId,
        'flutterViewId': ?flutterViewId,
      };
      created = WindowsWebViewCreationResult.fromNative(
        await _pluginChannel.invokeMethod<Object?>(
          'createInAppWebView',
          arguments,
        ),
      );
      _textureId = created.id;
      _renderMode = created.renderMode;
      final fallbackStage = created.fallbackStage;
      if (fallbackStage != null && !_disposeRequested) {
        WindowsWebViewHwndFallbacks.report(
          WindowsWebViewHwndFallback(
            stage: fallbackStage,
            hresult: created.fallbackHresult,
            requestedUrl: _requestedUrlOf(arguments),
            creationKey: creationKey,
          ),
        );
      }
    } catch (error, stackTrace) {
      // No native view exists; release waiters and prevent channel calls.
      _isDisposed = true;
      if (!_creatingCompleter.isCompleted) {
        _creatingCompleter.complete();
      }
      if (_disposeRequested &&
          error is PlatformException &&
          error.code == 'WEBVIEW_CREATION_CANCELLED') {
        return;
      }
      final failure = WindowsWebViewCreationFailure(
        error,
        stackTrace,
        requestedUrl: _requestedUrlOf(arguments),
        creationKey: creationKey,
      );
      WindowsWebViewCreationFailures.reportFailure(failure);
      rethrow;
    }

    if (_isDisposed) {
      await _pluginChannel.invokeMethod('dispose', {'id': _textureId});
      return;
    }

    _methodChannel = MethodChannel(
      'com.pichillilorenzo/custom_platform_view_$_textureId',
    );
    _eventChannel = EventChannel(
      'com.pichillilorenzo/custom_platform_view_${_textureId}_events',
    );
    _eventStreamSubscription = _eventChannel.receiveBroadcastStream().listen((
      event,
    ) {
      final map = event as Map<dynamic, dynamic>;
      switch (map['type']) {
        case 'cursorChanged':
          _cursorStreamController.add(_getCursorByName(map['value']));
          break;
      }
    });

    _methodChannel.setMethodCallHandler((call) {
      throw MissingPluginException('Unknown method ${call.method}');
    });

    value = value.copyWith(isInitialized: true);

    _creatingCompleter.complete();

    if (!_disposeRequested) {
      onPlatformViewCreationDetails?.call(created.creationDetails!);
      // The details callback may synchronously dispose its owner.
      if (!_disposeRequested) onPlatformViewCreated?.call(_textureId);
    }
  }

  @override
  Future<void> dispose() {
    _disposeRequested = true;
    return _disposeFuture ??= _dispose().then((_) {
      super.dispose();
    });
  }

  Future<void> _dispose() async {
    _cursorTimer?.cancel();
    if (!_initializeRequested) {
      _isDisposed = true;
      _creatingCompleter.complete();
    } else if (!_creatingCompleter.isCompleted && !_isDisposed) {
      var cancelled = false;
      try {
        cancelled =
            await _pluginChannel.invokeMethod<bool>(
              'cancelInAppWebViewCreation',
              {'creationRequestId': _creationRequestId},
            ) ==
            true;
      } on MissingPluginException {
        // An older native plugin must finish creation before its view is disposed.
      }
      if (cancelled) {
        _isDisposed = true;
        if (!_creatingCompleter.isCompleted) _creatingCompleter.complete();
        return;
      }
    }
    await _creatingCompleter.future;
    if (!_isDisposed) {
      if (_renderMode == WindowsWebViewRenderMode.hwnd) {
        await _setHostWindowHidden(true);
      }
      _isDisposed = true;
      await _eventStreamSubscription?.cancel();
      await _pluginChannel.invokeMethod('dispose', {"id": _textureId});
    }
  }

  /// Limits the number of frames per second to the given value.
  Future<void> setFpsLimit([int? maxFps = 0]) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setFpsLimit', maxFps);
  }

  /// Requests focus for the underlying WebView2 control via MoveFocus.
  Future<void> requestFocus() async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('requestFocus');
  }

  /// Like [requestFocus], but skips MoveFocus while the WebView2 input window
  /// already holds the Win32 keyboard focus — e.g. after the user clicked into
  /// the page. Returns whether MoveFocus was sent.
  ///
  /// Unlike `document.hasFocus()`, the native check is not fooled by a WebView
  /// that was hidden and shown again: the page then reports focus while the
  /// keyboard focus stays on the host window.
  Future<bool> requestFocusIfNeeded() async {
    if (_isDisposed) {
      return false;
    }
    assert(value.isInitialized);
    return await _methodChannel.invokeMethod<bool>('requestFocusIfNeeded') ??
        false;
  }

  /// Moves the native host window under the [FlutterView] [viewId], after the
  /// widget was reparented into another view.
  Future<void> setFlutterViewId(int viewId) async {
    await _creatingCompleter.future;
    return _setFlutterViewId(viewId);
  }

  Future<void> _setFlutterViewId(int viewId) async {
    if (_isDisposed) {
      return;
    }
    return _methodChannel.invokeMethod('setFlutterViewId', viewId);
  }

  /// Clears focus from the active element inside the WebView2 control.
  Future<void> clearFocus() async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('clearFocus');
  }

  /// Sends a Pointer (Touch) update
  Future<void> _setPointerUpdate(
    InAppWebViewPointerEventKind kind,
    int pointer,
    Offset position,
    double size,
    double pressure,
  ) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    _flushCursorPos();
    return _methodChannel.invokeMethod('setPointerUpdate', [
      pointer,
      kind.index,
      position.dx,
      position.dy,
      size,
      pressure,
    ]);
  }

  // A fast mouse reports up to ~1000 moves a second; each is a channel call
  // plus browser IPC. Moves inside one interval collapse into the last one.
  static const _cursorInterval = Duration(milliseconds: 8);
  Offset? _pendingCursorPos;
  Timer? _cursorTimer;

  /// Moves the virtual cursor to [position].
  Future<void> _setCursorPos(Offset position) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    if (_cursorTimer != null) {
      _pendingCursorPos = position;
      return;
    }
    _sendCursorPos(position);
    _cursorTimer = Timer(_cursorInterval, _onCursorInterval);
  }

  void _onCursorInterval() {
    _cursorTimer = null;
    final pending = _pendingCursorPos;
    if (pending != null) {
      _pendingCursorPos = null;
      _setCursorPos(pending);
    }
  }

  /// Sends a move still waiting for its interval, so that a click, wheel or
  /// touch lands where the pointer is now: native uses the last position.
  void _flushCursorPos() {
    final pending = _pendingCursorPos;
    if (pending == null || _isDisposed) {
      return;
    }
    _pendingCursorPos = null;
    _sendCursorPos(pending);
  }

  void _sendCursorPos(Offset position) {
    _methodChannel.invokeMethod('setCursorPos', [position.dx, position.dy]);
  }

  /// Indicates whether the specified [button] is currently down.
  Future<void> _setPointerButtonState(
    InAppWebViewPointerEventKind kind,
    PointerButton button,
  ) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    _flushCursorPos();
    return _methodChannel.invokeMethod('setPointerButton', <String, dynamic>{
      'kind': kind.index,
      'button': button.index,
    });
  }

  /// Sets the horizontal and vertical scroll delta.
  Future<void> _setScrollDelta(
    double dx,
    double dy, {
    bool ctrlKey = false,
  }) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    _flushCursorPos();
    return _methodChannel.invokeMethod('setScrollDelta', [
      dx,
      dy,
      if (ctrlKey) true,
    ]);
  }

  /// Sets the surface size to the provided [size].
  Future<void> _setSize(Size size, double scaleFactor) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setSize', [
      size.width,
      size.height,
      scaleFactor,
    ]);
  }

  /// Hides or shows the native window of [WindowsWebViewRenderMode.hwnd].
  Future<void> _setHostWindowHidden(bool hidden) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setHostWindowHidden', hidden);
  }

  /// Cuts the HWND-mode window out at [rects]: physical pixels of the window,
  /// four values (left, top, right, bottom) per rect.
  Future<void> _setHostWindowClip(Int32List rects) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setHostWindowClip', rects);
  }

  /// A JPEG of the page, or null when WebView2 did not capture it.
  Future<Uint8List?> _captureHostWindowPreview() async {
    if (_isDisposed) {
      return null;
    }
    final data = await _methodChannel.invokeMethod<String>(
      'captureHostWindowPreview',
    );
    return data == null ? null : base64Decode(data);
  }

  /// Sets the surface size to the provided [size].
  Future<void> _setPosition(Offset position, double scaleFactor) async {
    if (_isDisposed) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setPosition', [
      position.dx,
      position.dy,
      scaleFactor,
    ]);
  }
}

class CustomPlatformView extends StatefulWidget {
  /// An optional scale factor. Defaults to [FlutterView.devicePixelRatio] for
  /// rendering in native resolution.
  /// Setting this to 1.0 will disable high-DPI support.
  /// This should only be needed to mimic old behavior before high-DPI support
  /// was available.
  final double? scaleFactor;

  /// The [FilterQuality] used for scaling the texture's contents.
  /// Defaults to [FilterQuality.none] as this renders in native resolution
  /// unless specifying a [scaleFactor].
  final FilterQuality filterQuality;

  final dynamic creationParams;

  final Function(int id)? onPlatformViewCreated;

  /// Supplies the native observation before [onPlatformViewCreated].
  ///
  /// It is not delivered for a failed or abandoned creation. The existing
  /// integer callback remains unchanged.
  final ValueChanged<WindowsWebViewCreationDetails>?
  onPlatformViewCreationDetails;

  /// The caller-supplied key that identifies this creation attempt.
  ///
  /// It is carried on [WindowsWebViewCreationFailure] so listeners on the
  /// global failure stream can identify the failed widget even when multiple
  /// WebViews request the same URL.
  final Key? creationKey;

  const CustomPlatformView({
    this.creationParams,
    this.onPlatformViewCreated,
    this.onPlatformViewCreationDetails,
    this.creationKey,
    this.scaleFactor,
    this.filterQuality = FilterQuality.none,
  });

  @override
  _CustomPlatformViewState createState() => _CustomPlatformViewState();
}

class _CustomPlatformViewState extends State<CustomPlatformView>
    with
        PlatformUtilListener,
        SingleTickerProviderStateMixin,
        WidgetsBindingObserver {
  final GlobalKey _key = GlobalKey();
  final _downButtons = <int, PointerButton>{};

  // Set when the cursor left the view while a mouse button was still held and
  // the LEAVE was therefore withheld, so it can be delivered once the button
  // comes back up. See [MouseRegion.onExit] below for why it is withheld.
  bool _leaveDeferred = false;

  PointerDeviceKind _pointerKind = PointerDeviceKind.unknown;

  // Per-pointer touch state: down position and whether the sequence has so far
  // stayed within the tap slop. Focus is granted only for a single-finger tap,
  // never for scroll/pan or any multi-touch gesture. Keyed by pointer so a
  // second finger can't reset the first finger's sequence.
  final _touchDownPositions = <int, Offset>{};
  final _touchPointerIsTap = <int, bool>{};

  // Pending post-tap focus request; cancelled on a new tap or on dispose so it
  // can't fire after the user moved focus elsewhere or the view is gone.
  Timer? _tapFocusTimer;

  // Accumulates fractional wheel deltas so sub-pixel trackpad movement is not
  // lost when the native side truncates to short.
  double _scrollRemainderX = 0;
  double _scrollRemainderY = 0;
  double _zoomRemainder = 0;
  double _lastPanZoomScale = 1.0;
  bool _isPinchZooming = false;

  // Synthetic trackpad inertia; this view bypasses Flutter Scrollable, so it
  // must continue a fast pan after the fingers lift.
  VelocityTracker? _panVelocityTracker;
  Ticker? _flingTicker;
  ClampingScrollSimulation? _flingSimulation;
  Offset _flingDirection = Offset.zero;
  double _flingLastDistance = 0;

  MouseCursor _cursor = SystemMouseCursors.basic;

  bool _surfaceSizeReportScheduled = false;
  Size? _laidOutSize;
  (Size, double)? _reportedSurfaceSize;

  // HWND mode: the native window follows this view and hides while it is
  // not shown. Read in build, so a change rebuilds and runs the tracker.
  bool _tickerEnabled = true;
  int? _viewId;
  bool? _hostWindowHidden;
  static final _noClip = Int32List(0);
  Int32List _hostWindowClip = _noClip;
  bool _desiredHostHidden = true;
  Int32List _desiredHostClip = _noClip;
  (Offset, Size, double, double)? _surfacePlacement;

  // Flutter cannot paint over the window, so it is cut out or hidden under
  // Flutter content; this capture of the page is drawn in its place.
  // Own decoded pixels directly: these one-use captures must not fill the
  // application's shared ImageCache.
  ui.Image? _coverSnapshot;
  bool _coverSnapshotRequested = false;
  bool _awaitingCoverSnapshot = false;
  int _coverSnapshotGeneration = 0;

  final _controller = CustomPlatformViewController();
  final _focusNode = FocusNode();

  StreamSubscription? _cursorSubscription;

  late final AppLifecycleListener _listener;

  PlatformUtil _platformUtil = PlatformUtil.instance();

  // The view hosting this widget; null until the first dependency pass.
  FlutterView? _flutterView;
  bool _initializeRequested = false;
  int _hostChangeGeneration = 0;
  Future<void> _hostChangeFuture = Future<void>.value();

  @override
  void initState() {
    super.initState();

    _platformUtil.addListener(this);
    WidgetsBinding.instance.addObserver(this);

    _listener = AppLifecycleListener(
      onStateChange: (state) {
        if ([
          AppLifecycleState.resumed,
          AppLifecycleState.hidden,
        ].contains(state)) {
          _reportSurfaceSize();
          _reportWidgetPosition();
        }
      },
    );

    _cursorSubscription = _controller._cursor.listen((cursor) {
      if (!mounted) return;
      setState(() {
        _cursor = cursor;
      });
    });
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    final view = View.maybeOf(context);
    final previousViewId = _flutterView?.viewId;
    _flutterView = view;
    if (!_initializeRequested) {
      _initializeRequested = true;
      // initialize reports creation failures before rethrowing; this widget
      // has no creation-error callback, so consume the reported failure.
      _controller
          .initialize(
            onPlatformViewCreationDetails: (details) {
              if (!mounted) return;
              widget.onPlatformViewCreationDetails?.call(details);
            },
            onPlatformViewCreated: (id) {
              if (!mounted) return;
              widget.onPlatformViewCreated?.call(id);
              setState(() {});
              SchedulerBinding.instance.addPostFrameCallback(
                _trackPlatformView,
              );
            },
            creationKey: widget.creationKey,
            arguments: widget.creationParams,
            // The implicit view keeps the single-window creation arguments.
            flutterViewId:
                view?.viewId == PlatformDispatcher.instance.implicitView?.viewId
                ? null
                : view?.viewId,
          )
          .ignore();
      return;
    }
    if (view != null && view.viewId != previousViewId) {
      // Keep native rehosts ordered, but skip targets superseded while native
      // creation or an earlier rehost was pending. Those windows may be gone.
      final generation = ++_hostChangeGeneration;
      _hostChangeFuture = _hostChangeFuture
          .then((_) => _rehost(view.viewId, generation))
          .catchError((Object _) {});
    }
  }

  Future<void> _rehost(int viewId, int generation) async {
    await _controller.ready;
    if (!mounted || generation != _hostChangeGeneration) return;
    await _controller._setFlutterViewId(viewId);
    if (!mounted || generation != _hostChangeGeneration) return;
    _reportSurfaceSize();
    _reportWidgetPosition();
  }

  double get _scaleFactor =>
      widget.scaleFactor ??
      _flutterView?.devicePixelRatio ??
      PlatformDispatcher.instance.implicitView?.devicePixelRatio ??
      1.0;

  double _surfaceScale(RenderBox box, [Matrix4? transform]) {
    final matrix = transform ?? box.getTransformTo(null);
    final origin = MatrixUtils.transformPoint(matrix, Offset.zero);
    final unit = MatrixUtils.transformPoint(matrix, const Offset(1, 0));
    return _scaleFactor * (unit - origin).distance;
  }

  @override
  void didChangeMetrics() {
    _reportSurfaceSize();
    _reportWidgetPosition();
  }

  @override
  void onWindowMove() {
    _reportSurfaceSize();
    _reportWidgetPosition();
  }

  @override
  Widget build(BuildContext context) {
    _tickerEnabled = TickerMode.of(context);
    _viewId = View.of(context).viewId;
    return Focus(
      autofocus: true,
      focusNode: _focusNode,
      canRequestFocus: true,
      debugLabel: "flutter_inappwebview_windows_custom_platform_view",
      onFocusChange: (focused) {
        // Deliberately no native MoveFocus/blur here. A mouse click already
        // focuses the clicked element natively; a MoveFocus arriving after it
        // toggles that focus away (upstream #2736) and typing breaks. Touch is
        // handled in onPointerUp, which is the only case that needs it.
        if (!mounted || !_controller.value.isInitialized) return;
        // A pending post-tap grab must not pull focus back after it left.
        if (!focused) _tapFocusTimer?.cancel();
      },
      child: SizedBox.expand(key: _key, child: _buildInner()),
    );
  }

  Widget _buildInner() {
    // SizeChangedLayoutNotifier skips the first layout, which for a view built
    // before it was laid out (a kept-alive hidden page) is the only one.
    return LayoutBuilder(
      builder: (context, constraints) {
        if (constraints.biggest != _laidOutSize) {
          _laidOutSize = constraints.biggest;
          _reportSurfaceSize();
          SchedulerBinding.instance.addPostFrameCallback((_) {
            if (mounted) _reportWidgetPosition();
          });
        }
        return _buildContent();
      },
    );
  }

  Widget _buildContent() {
    return NotificationListener<SizeChangedLayoutNotification>(
      onNotification: (notification) {
        _reportSurfaceSize();
        _reportWidgetPosition();
        return true;
      },
      child: SizeChangedLayoutNotifier(
        child: !_controller.value.isInitialized
            ? const SizedBox()
            : _isHwndMode
            // The native window takes the input itself. The opaque listener
            // only makes this view a hit-test target for the coverage check.
            ? Listener(
                behavior: HitTestBehavior.opaque,
                child: _coverSnapshot == null
                    ? null
                    : RawImage(image: _coverSnapshot, fit: BoxFit.fill),
              )
            : Listener(
                onPointerHover: (ev) {
                  // ev.kind is for whatever reason not set to touch
                  // even on touch input
                  if (_pointerKind == PointerDeviceKind.touch) {
                    // Ignoring hover events on touch for now
                    return;
                  }
                  _controller._setCursorPos(ev.localPosition);
                },
                onPointerDown: (ev) {
                  _stopFling();
                  _reportSurfaceSize();
                  _reportWidgetPosition();
                  // A new gesture supersedes any pending post-tap focus.
                  _tapFocusTimer?.cancel();

                  if (!_focusNode.hasFocus) {
                    _focusNode.requestFocus();
                  }

                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    _touchDownPositions[ev.pointer] = ev.localPosition;
                    if (_touchDownPositions.length > 1) {
                      // A second finger means a multi-touch gesture (pinch/
                      // scroll) — no sequence may grant focus.
                      _touchPointerIsTap.updateAll((_, __) => false);
                      _touchPointerIsTap[ev.pointer] = false;
                    } else {
                      _touchPointerIsTap[ev.pointer] = true;
                    }
                    _controller._setPointerUpdate(
                      InAppWebViewPointerEventKind.down,
                      ev.pointer,
                      ev.localPosition,
                      ev.size,
                      ev.pressure,
                    );
                    return;
                  }
                  final button = _getButton(ev.buttons);
                  _downButtons[ev.pointer] = button;
                  _controller._setPointerButtonState(
                    InAppWebViewPointerEventKind.down,
                    button,
                  );
                },
                onPointerUp: (ev) {
                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    _controller._setPointerUpdate(
                      InAppWebViewPointerEventKind.up,
                      ev.pointer,
                      ev.localPosition,
                      ev.size,
                      ev.pressure,
                    );
                    // SendMouseInput grants the renderer focus natively on
                    // click, but SendPointerInput does not — without this a
                    // touch tap reaches the DOM yet the input never shows a
                    // caret and typing is impossible. Must run after Chromium
                    // finished processing the tap; earlier it gets reverted.
                    // Scroll/pan gestures are excluded so they don't steal
                    // focus from the app.
                    final wasTap =
                        _touchPointerIsTap.remove(ev.pointer) ?? false;
                    _touchDownPositions.remove(ev.pointer);
                    if (wasTap) {
                      _tapFocusTimer?.cancel();
                      _tapFocusTimer = Timer(
                        const Duration(milliseconds: 100),
                        () {
                          if (!mounted) return;
                          _controller.requestFocus();
                        },
                      );
                    }
                    return;
                  }
                  final button = _downButtons.remove(ev.pointer);
                  if (button != null) {
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.up,
                      button,
                    );
                  }
                  _flushDeferredLeave();
                },
                onPointerCancel: (ev) {
                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    _controller._setPointerUpdate(
                      InAppWebViewPointerEventKind.cancel,
                      ev.pointer,
                      ev.localPosition,
                      ev.size,
                      ev.pressure,
                    );
                    _touchPointerIsTap.remove(ev.pointer);
                    _touchDownPositions.remove(ev.pointer);
                    return;
                  }
                  final button = _downButtons.remove(ev.pointer);
                  if (button != null) {
                    // WebView2 has no mouse-cancel event. Its native state
                    // must still be released, otherwise later pointer moves
                    // continue to carry a button-down virtual key.
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.up,
                      button,
                    );
                  }
                  _flushDeferredLeave();
                },
                onPointerMove: (ev) {
                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    final downPosition = _touchDownPositions[ev.pointer];
                    if (downPosition != null &&
                        (ev.localPosition - downPosition).distance >
                            kTouchSlop) {
                      _touchPointerIsTap[ev.pointer] = false;
                    }
                    _controller._setPointerUpdate(
                      InAppWebViewPointerEventKind.update,
                      ev.pointer,
                      ev.localPosition,
                      ev.size,
                      ev.pressure,
                    );
                  } else {
                    _controller._setCursorPos(ev.localPosition);
                  }
                },
                onPointerSignal: (signal) {
                  if (signal is PointerScrollEvent) {
                    _controller._setCursorPos(signal.localPosition);
                    _stopFling();
                    _sendScrollDelta(
                      signal.scrollDelta.dx,
                      -signal.scrollDelta.dy,
                    );
                  } else if (signal is PointerScrollInertiaCancelEvent) {
                    // Sent by the engine when the user touches the trackpad
                    // during inertia — that touch must also halt the
                    // synthetic glide.
                    _stopFling();
                  }
                },
                onPointerPanZoomStart: (ev) {
                  _controller._setCursorPos(ev.localPosition);
                  _stopFling();
                  _scrollRemainderX = 0;
                  _scrollRemainderY = 0;
                  _zoomRemainder = 0;
                  _lastPanZoomScale = 1.0;
                  _isPinchZooming = false;
                  _panVelocityTracker = VelocityTracker.withKind(
                    PointerDeviceKind.trackpad,
                  );
                },
                onPointerPanZoomUpdate: (ev) {
                  if (!_isPinchZooming &&
                      (ev.scale - 1.0).abs() > _kTrackpadPinchNoiseThreshold) {
                    _isPinchZooming = true;
                    _panVelocityTracker = null;
                  }
                  if (_isPinchZooming) {
                    if (ev.scale.isFinite &&
                        ev.scale > 0 &&
                        _lastPanZoomScale > 0) {
                      final ratio = ev.scale / _lastPanZoomScale;
                      _lastPanZoomScale = ev.scale;
                      if (ratio != 1.0) {
                        _sendZoomDelta(
                          math.log(ratio) * _kTrackpadPinchWheelScale,
                        );
                      }
                    }
                    return;
                  }
                  _panVelocityTracker?.addPosition(ev.timeStamp, ev.pan);
                  _sendTrackpadScrollDelta(
                    _panToWheelUnits(ev.panDelta.dx),
                    _panToWheelUnits(ev.panDelta.dy),
                  );
                },
                onPointerPanZoomEnd: (ev) {
                  final wasPinchZooming = _isPinchZooming;
                  _lastPanZoomScale = 1.0;
                  _isPinchZooming = false;
                  _zoomRemainder = 0;
                  final tracker = _panVelocityTracker;
                  _panVelocityTracker = null;
                  if (!wasPinchZooming && tracker != null) {
                    _startFling(tracker.getVelocity());
                  }
                },
                child: MouseRegion(
                  cursor: _cursor,
                  onEnter: (ev) {
                    // The cursor may be coming back from a drag whose LEAVE was
                    // withheld; WebView2 was never told it left, so it must not
                    // be told it entered either.
                    if (_leaveDeferred) {
                      _leaveDeferred = false;
                      return;
                    }
                    final button = _getButton(ev.buttons);
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.enter,
                      button,
                    );
                  },
                  onExit: (ev) {
                    // A drag that leaves the view is still live: Flutter keeps
                    // routing its moves here until the button comes up, and
                    // dragging past the edge is how every platform extends a
                    // selection. Forwarding LEAVE now ends the gesture instead
                    // -- WebView2 turns it into WM_MOUSELEAVE and Chromium
                    // drops the drag, so the user releases the button to find
                    // the selection gone. Withhold it until the release.
                    if (_downButtons.isNotEmpty) {
                      _leaveDeferred = true;
                      return;
                    }
                    final button = _getButton(ev.buttons);
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.leave,
                      button,
                    );
                  },
                  child: Texture(
                    textureId: _controller._textureId,
                    filterQuality: widget.filterQuality,
                  ),
                ),
              ),
      ),
    );
  }

  /// Delivers the LEAVE that [MouseRegion.onExit] withheld because a button
  /// was still down. Called on button-up and on cancel; a no-op while any
  /// button remains held, so a multi-button drag keeps the view "entered"
  /// until the last one is released, and a no-op when the cursor came back
  /// inside, because [MouseRegion.onEnter] already cleared the deferral.
  void _flushDeferredLeave() {
    if (!_leaveDeferred || _downButtons.isNotEmpty) {
      return;
    }
    _leaveDeferred = false;
    _controller._setPointerButtonState(
      InAppWebViewPointerEventKind.leave,
      PointerButton.none,
    );
  }

  /// Forwards raw WM wheel data immediately, preserving fractional
  /// remainders. WM sign asymmetry: positive dy = up, positive dx = right.
  void _sendScrollDelta(double dx, double dy) {
    _scrollRemainderX += dx;
    _scrollRemainderY += dy;
    final flushX = _scrollRemainderX.truncateToDouble();
    final flushY = _scrollRemainderY.truncateToDouble();
    if (flushX == 0 && flushY == 0) {
      return;
    }
    _scrollRemainderX -= flushX;
    _scrollRemainderY -= flushY;
    _controller._setScrollDelta(flushX, flushY);
  }

  void _sendTrackpadScrollDelta(double dx, double dy) {
    final delta = _dominantAxis(Offset(dx, dy));
    // Content follows the fingers: fingers right = scroll left = negative
    // hwheel (WM_MOUSEHWHEEL positive means right, unlike the vertical axis).
    _sendScrollDelta(-delta.dx, delta.dy);
  }

  void _sendZoomDelta(double delta) {
    _zoomRemainder += delta;
    final flush = _zoomRemainder.truncateToDouble();
    if (flush == 0) {
      return;
    }
    _zoomRemainder -= flush;
    _controller._setScrollDelta(0, flush, ctrlKey: true);
  }

  /// Starts synthetic inertia after a fast lifted pan.
  void _startFling(Velocity velocity) {
    final speed = velocity.pixelsPerSecond.distance.clamp(
      0.0,
      kMaxFlingVelocity,
    );
    if (speed < kMinFlingVelocity) {
      return;
    }
    _flingDirection =
        velocity.pixelsPerSecond / velocity.pixelsPerSecond.distance;
    _flingSimulation = ClampingScrollSimulation(position: 0, velocity: speed);
    _flingLastDistance = 0;
    final ticker = _flingTicker ??= createTicker(_onFlingTick);
    ticker.stop();
    ticker.start();
  }

  void _stopFling() {
    _flingSimulation = null;
    _flingTicker?.stop();
  }

  void _onFlingTick(Duration elapsed) {
    final simulation = _flingSimulation;
    if (simulation == null) {
      _flingTicker?.stop();
      return;
    }
    final seconds = elapsed.inMicroseconds / Duration.microsecondsPerSecond;
    final distance = simulation.x(seconds);
    final step = distance - _flingLastDistance;
    _flingLastDistance = distance;
    if (simulation.isDone(seconds)) {
      _stopFling();
    }
    if (step != 0) {
      _sendTrackpadScrollDelta(
        _panToWheelUnits(_flingDirection.dx * step),
        _panToWheelUnits(_flingDirection.dy * step),
      );
    }
  }

  // Layout, pointer and window events can each ask for this several times per
  // frame; each one is a native round trip, so send at most once per frame.
  void _reportSurfaceSize() {
    if (_surfaceSizeReportScheduled) return;
    _surfaceSizeReportScheduled = true;
    SchedulerBinding.instance.addPostFrameCallback((_) {
      _surfaceSizeReportScheduled = false;
      if (mounted) _sendSurfaceSize();
    });
    SchedulerBinding.instance.ensureVisualUpdate();
  }

  void _sendSurfaceSize() async {
    final box = _key.currentContext?.findRenderObject() as RenderBox?;
    if (box != null && box.hasSize) {
      await _controller.ready;
      if (!mounted || !box.attached) return;
      final scale = _surfaceScale(box);
      if (scale.isFinite && scale > 0) {
        _sendChangedSurfaceSize(box.size, scale);
      }
    }
  }

  // Layout and paint tracking share one size report, including the first
  // layout of a page which was created while it was kept off screen.
  void _sendChangedSurfaceSize(Size size, double scale) {
    final current = (size, scale);
    if (_reportedSurfaceSize == current) return;
    _reportedSurfaceSize = current;
    unawaited(_controller._setSize(size, scale));
  }

  void _reportWidgetPosition() async {
    final box = _key.currentContext?.findRenderObject() as RenderBox?;
    if (box != null) {
      await _controller.ready;
      if (!mounted || !box.attached || _isHwndMode) return;
      final position = box.localToGlobal(Offset.zero);
      unawaited(_controller._setPosition(position, _scaleFactor));
    }
  }

  bool get _isHwndMode =>
      _controller.value.isInitialized &&
      _controller.renderMode == WindowsWebViewRenderMode.hwnd;

  /// A paint transform can change without laying out the WebView again.
  void _trackPlatformView(Duration _) {
    if (!mounted) return;
    final box = _key.currentContext?.findRenderObject() as RenderBox?;
    var hidden = !_tickerEnabled;
    var covered = false;
    var clip = _noClip;
    if (box == null || !box.attached || !box.hasSize) {
      hidden = true;
    } else {
      final transform = box.getTransformTo(null);
      // An unpainted kept-alive child (an inactive page) gets a zero transform.
      if (transform.determinant() == 0) {
        hidden = true;
      } else {
        final placement = (
          MatrixUtils.transformPoint(transform, Offset.zero),
          box.size,
          _surfaceScale(box, transform),
          _scaleFactor,
        );
        if (placement != _surfacePlacement) {
          _surfacePlacement = placement;
          _sendChangedSurfaceSize(placement.$2, placement.$3);
          unawaited(_controller._setPosition(placement.$1, placement.$4));
        }
        if (_isHwndMode) {
          final rects = _coveringRects(box, transform);
          if (rects == null) {
            covered = true;
            hidden = true;
          } else if (rects.isNotEmpty) {
            covered = true;
            clip = _hostClip(rects, placement.$1, placement.$4);
          }
        }
      }
    }
    if (_isHwndMode) {
      _updateHostWindow(
        hidden: hidden,
        clip: clip,
        covered: covered && _tickerEnabled,
      );
    }
    SchedulerBinding.instance.addPostFrameCallback(_trackPlatformView);
  }

  static const _coverSnapshotTimeout = Duration(milliseconds: 300);

  void _updateHostWindow({
    required bool hidden,
    required Int32List clip,
    required bool covered,
  }) {
    final newlyHiddenByCover = covered && hidden && !_desiredHostHidden;
    _desiredHostHidden = hidden;
    _desiredHostClip = clip;
    if (!covered) {
      _coverSnapshotRequested = false;
      _awaitingCoverSnapshot = false;
    } else if ((!_coverSnapshotRequested || newlyHiddenByCover) &&
        _hostWindowHidden == false) {
      // Captured before cutting or hiding: a hidden page may not render.
      // A persistent corner cover must not reuse its old capture when a
      // dialog later hides the whole page.
      _coverSnapshotRequested = true;
      _awaitingCoverSnapshot = true;
      unawaited(_captureCoverSnapshot(++_coverSnapshotGeneration));
    }
    // Only going under a cover waits for the capture; other hides do not.
    if (_awaitingCoverSnapshot) return;
    _sendHostWindowState();
    if (!covered && _coverSnapshot != null) {
      final previous = _coverSnapshot;
      setState(() => _coverSnapshot = null);
      previous?.dispose();
    }
  }

  Future<void> _captureCoverSnapshot(int generation) async {
    bool stillCovered() =>
        mounted &&
        _coverSnapshotRequested &&
        generation == _coverSnapshotGeneration;
    void release() {
      if (!stillCovered() || !_awaitingCoverSnapshot) return;
      _awaitingCoverSnapshot = false;
      _sendHostWindowState();
    }

    // Past the limit the window is cut or hidden anyway; a late capture is
    // still shown under it.
    final limit = Timer(_coverSnapshotTimeout, release);
    ui.Image? image;
    try {
      final bytes = await _controller._captureHostWindowPreview();
      if (bytes != null && stillCovered()) {
        final codec = await ui.instantiateImageCodec(bytes);
        try {
          if (stillCovered()) image = (await codec.getNextFrame()).image;
        } finally {
          codec.dispose();
        }
      }
    } catch (_) {
      image = null;
    }
    if (image == null || !stillCovered()) {
      image?.dispose();
      limit.cancel();
      release();
      return;
    }
    final previous = _coverSnapshot;
    setState(() => _coverSnapshot = image);
    previous?.dispose();
    // Cut the window only once the frame with the snapshot is painted.
    SchedulerBinding.instance.addPostFrameCallback((_) {
      limit.cancel();
      release();
    });
  }

  void _sendHostWindowState() {
    final hidden = _desiredHostHidden;
    // The cut is set before showing, so the window never flashes uncut.
    if (!hidden && !listEquals(_desiredHostClip, _hostWindowClip)) {
      _hostWindowClip = _desiredHostClip;
      unawaited(_controller._setHostWindowClip(_hostWindowClip));
    }
    if (hidden != _hostWindowHidden) {
      _hostWindowHidden = hidden;
      unawaited(_controller._setHostWindowHidden(hidden));
    }
  }

  /// Logical rects relative to [origin], rounded outward to physical pixels.
  static Int32List _hostClip(List<Rect> rects, Offset origin, double scale) {
    final values = Int32List(rects.length * 4);
    for (var i = 0; i < rects.length; i++) {
      final rect = rects[i].shift(-origin);
      values[i * 4] = (rect.left * scale).floor();
      values[i * 4 + 1] = (rect.top * scale).floor();
      values[i * 4 + 2] = (rect.right * scale).ceil();
      values[i * 4 + 3] = (rect.bottom * scale).ceil();
    }
    return values;
  }

  static const _maxClipRects = 16;

  /// Whether [decoration] fills its box. A transparent layer or a bare ring
  /// (a pane's focus border) does not cover what lies inside it.
  static bool _paints(Decoration decoration) {
    bool hasFill(Color? color, Gradient? gradient, DecorationImage? image) =>
        image != null ||
        (gradient != null
            ? gradient.colors.any((color) => color.a > 0)
            : (color?.a ?? 0) > 0);

    if (decoration is BoxDecoration) {
      return hasFill(decoration.color, decoration.gradient, decoration.image);
    }
    if (decoration is ShapeDecoration) {
      return hasFill(decoration.color, decoration.gradient, decoration.image);
    }
    // A custom decoration may paint anywhere inside its bounds.
    return true;
  }

  /// A paragraph hit also puts its layout ancestors on the path. Their full
  /// bounds only cover the view if they take input or have a known fill.
  static bool _coversTextHit(BoxHitTestEntry entry) {
    final box = entry.target;
    // Flutter already transformed this position. Its self-hit hook distinguishes
    // a custom box that takes input from one that only hit a child.
    // ignore: invalid_use_of_protected_member
    if (box.hitTestSelf(entry.localPosition)) return true;
    return switch (box) {
      RenderProxyBoxWithHitTestBehavior(:final behavior) =>
        behavior == HitTestBehavior.translucent,
      RenderDecoratedBox(:final decoration) =>
        (decoration is BoxDecoration || decoration is ShapeDecoration) &&
            _paints(decoration),
      RenderPhysicalModel(:final color) ||
      RenderPhysicalShape(:final color) => color.a > 0,
      _ => false,
    };
  }

  /// Global rects of Flutter content painted over the view, or null when the
  /// window has to hide entirely. Probes overlapping render bounds instead of
  /// a grid that misses small menus; custom hit shapes may need explicit pause.
  List<Rect>? _coveringRects(RenderBox box, Matrix4 transform) {
    final viewId = _viewId;
    if (viewId == null) return const [];
    final bounds = MatrixUtils.transformRect(transform, Offset.zero & box.size);
    // Cache the hit's ancestry, not whether a rect was covered: unrelated
    // objects can have the same bounds or centers.
    final hitAncestors = <Offset, Set<RenderObject>?>{};
    final rects = <Rect>[];
    Set<RenderObject>? coveringAncestorsAt(Offset position) =>
        hitAncestors.putIfAbsent(position, () {
          final result = HitTestResult();
          WidgetsBinding.instance.hitTestInView(result, position, viewId);
          for (final entry in result.path) {
            if (identical(entry.target, box)) return null;
            // A TextSpan target has no render ancestors; its paragraph follows.
            final target = entry.target;
            if (target is! RenderObject) continue;
            final ancestors = <RenderObject>{};
            RenderObject? ancestor = target;
            while (ancestor != null && !identical(ancestor, box)) {
              ancestors.add(ancestor);
              ancestor = ancestor.parent;
            }
            if (ancestor != null) continue;
            if (target is RenderParagraph || target is RenderEditable) {
              return {
                target,
                for (final hit in result.path)
                  if (hit is BoxHitTestEntry &&
                      ancestors.contains(hit.target) &&
                      _coversTextHit(hit))
                    hit.target,
              };
            }
            return ancestors;
          }
          // Preserve the conservative fallback when the view is not hit at all.
          return <RenderObject>{};
        });

    final centerCovered = coveringAncestorsAt(bounds.center) != null;

    void collect(RenderObject object, Rect clip, {bool ignored = false}) {
      if (rects.length > _maxClipRects) return;
      // Hits skip an ignoring subtree, yet what it paints (a tooltip) covers.
      ignored = ignored || (object is RenderIgnorePointer && object.ignoring);
      final transform = object.getTransformTo(null);
      if (transform.determinant() == 0) return;
      final overlap = MatrixUtils.transformRect(
        transform,
        object.paintBounds,
      ).intersect(clip);
      // AbsorbPointer consumes hits without adding itself to the hit path.
      if (!overlap.isEmpty &&
          (ignored
              ? object is RenderDecoratedBox && _paints(object.decoration)
              : (object is RenderAbsorbPointer && object.absorbing) ||
                    (coveringAncestorsAt(overlap.center)?.contains(object) ??
                        false))) {
        rects.add(overlap);
        return;
      }
      object.visitChildren((child) {
        if (!object.paintsChild(child)) return;
        final childClip = object.describeApproximatePaintClip(child);
        final clipped = childClip == null
            ? clip
            : clip.intersect(MatrixUtils.transformRect(transform, childClip));
        if (!clipped.isEmpty) collect(child, clipped, ignored: ignored);
      });
    }

    RenderObject child = box;
    for (var parent = child.parent; parent != null; parent = child.parent) {
      var afterChild = false;
      parent.visitChildren((sibling) {
        if (identical(sibling, child)) {
          afterChild = true;
          return;
        }
        if (!afterChild || !parent!.paintsChild(sibling)) return;
        final clip = parent.describeApproximatePaintClip(sibling);
        final clipped = clip == null
            ? bounds
            : bounds.intersect(
                MatrixUtils.transformRect(parent.getTransformTo(null), clip),
              );
        if (!clipped.isEmpty) collect(sibling, clipped);
      });
      if (rects.length > _maxClipRects) return null;
      child = parent;
    }
    // Hide when the walk missed what covers the center, or one rect covers
    // the whole view (a modal barrier).
    if (centerCovered && !rects.any((rect) => rect.contains(bounds.center))) {
      return null;
    }
    if (rects.any((rect) => rect.intersect(bounds) == bounds)) return null;
    return rects;
  }

  @override
  void dispose() {
    _coverSnapshotRequested = false;
    _coverSnapshot?.dispose();
    _tapFocusTimer?.cancel();
    _flingTicker?.dispose();
    _platformUtil.removeListener(this);
    WidgetsBinding.instance.removeObserver(this);
    _cursorSubscription?.cancel();
    _controller.dispose();
    _focusNode.dispose();
    _listener.dispose();
    super.dispose();
  }
}
