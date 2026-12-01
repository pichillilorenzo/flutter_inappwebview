import 'package:flutter/services.dart';

import 'dart:async';
import 'dart:ui';

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/scheduler.dart';
import 'package:flutter/widgets.dart';

import '_static_channel.dart';
import 'key_mappings.dart';

const Map<String, SystemMouseCursor> _cursors = {
  // CSS cursor names (used by WebKit and GDK)
  'none': SystemMouseCursors.none,
  'default': SystemMouseCursors.basic,
  'pointer': SystemMouseCursors.click,
  'text': SystemMouseCursors.text,
  'vertical-text': SystemMouseCursors.verticalText,
  'wait': SystemMouseCursors.wait,
  'progress': SystemMouseCursors.progress,
  'help': SystemMouseCursors.help,
  'crosshair': SystemMouseCursors.precise,
  'move': SystemMouseCursors.move,
  'all-scroll': SystemMouseCursors.allScroll,
  'grab': SystemMouseCursors.grab,
  'grabbing': SystemMouseCursors.grabbing,
  'not-allowed': SystemMouseCursors.forbidden,
  'no-drop': SystemMouseCursors.noDrop,
  'context-menu': SystemMouseCursors.contextMenu,
  'cell': SystemMouseCursors.cell,
  'copy': SystemMouseCursors.copy,
  'alias': SystemMouseCursors.alias,
  'col-resize': SystemMouseCursors.resizeColumn,
  'row-resize': SystemMouseCursors.resizeRow,
  'n-resize': SystemMouseCursors.resizeUp,
  's-resize': SystemMouseCursors.resizeDown,
  'e-resize': SystemMouseCursors.resizeRight,
  'w-resize': SystemMouseCursors.resizeLeft,
  'ns-resize': SystemMouseCursors.resizeUpDown,
  'ew-resize': SystemMouseCursors.resizeLeftRight,
  'ne-resize': SystemMouseCursors.resizeUpRight,
  'nw-resize': SystemMouseCursors.resizeUpLeft,
  'se-resize': SystemMouseCursors.resizeDownRight,
  'sw-resize': SystemMouseCursors.resizeDownLeft,
  'nesw-resize': SystemMouseCursors.resizeUpRightDownLeft,
  'nwse-resize': SystemMouseCursors.resizeUpLeftDownRight,
  'zoom-in': SystemMouseCursors.zoomIn,
  'zoom-out': SystemMouseCursors.zoomOut,
  // Legacy internal names (for backward compatibility)
  'basic': SystemMouseCursors.basic,
  'click': SystemMouseCursors.click,
  'forbidden': SystemMouseCursors.forbidden,
  'contextMenu': SystemMouseCursors.contextMenu,
  'verticalText': SystemMouseCursors.verticalText,
  'precise': SystemMouseCursors.precise,
  'noDrop': SystemMouseCursors.noDrop,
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

/// Pointer button type
enum PointerButton { none, primary, secondary, tertiary }

/// Pointer Event kind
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

/// Reports native WebView creation failures from Linux platform views.
///
/// The widget handles the failure internally so it does not produce an
/// unhandled asynchronous error. Applications can listen here to inspect the
/// original channel error and its stack trace. Native failures are reported as
/// [PlatformException] values with their stage and native error details.
class LinuxWebViewCreationFailure {
  const LinuxWebViewCreationFailure(this.error, this.stackTrace);

  /// The original error returned by the platform channel.
  final Object error;

  /// The stack captured when creation failed.
  final StackTrace stackTrace;
}

class LinuxWebViewCreationDiagnostics {
  LinuxWebViewCreationDiagnostics._();

  static final StreamController<LinuxWebViewCreationFailure> _errors =
      StreamController<LinuxWebViewCreationFailure>.broadcast();

  /// A broadcast stream of WebView creation failures.
  static Stream<LinuxWebViewCreationFailure> get creationErrors =>
      _errors.stream;

  static void _report(Object error, StackTrace stackTrace) =>
      _errors.add(LinuxWebViewCreationFailure(error, stackTrace));
}

/// Native handles of the window that hosts a given Flutter view:
/// the `GtkWindow*` and `FlView*` addresses of that window.
typedef LinuxWebViewHostHandles = ({int windowHandle, int flutterViewHandle});

/// Multi-window support: maps a [FlutterView.viewId] to the native handles of
/// its host window, so popups and dialogs attach to the window that actually
/// shows the webview instead of the window cached at plugin registration.
class LinuxWebViewHostWindow {
  LinuxWebViewHostWindow._();

  /// Set by the application. Returning null hosts the webview on the window
  /// cached at plugin registration (the main view).
  static LinuxWebViewHostHandles? Function(int flutterViewId)? resolver;
}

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

/// Controls a WebView and provides streams for various change events.
class CustomPlatformViewController
    extends ValueNotifier<CustomFlutterViewControllerValue> {
  final Completer<void> _creatingCompleter = Completer<void>();
  bool _initializeRequested = false;
  bool _disposeRequested = false;
  Future<void>? _disposeFuture;
  int _textureId = 0;
  bool _isDisposed = false;
  Object? _creationError;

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
  Future<void> initialize({
    Function(int id)? onPlatformViewCreated,
    dynamic arguments,
  }) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    if (_initializeRequested) return _creatingCompleter.future;
    _initializeRequested = true;
    try {
      _textureId = (await _pluginChannel.invokeMethod<int>(
        'createInAppWebView',
        arguments,
      ))!;
    } catch (error, stackTrace) {
      _creationError = error;
      _isDisposed = true;
      if (!_creatingCompleter.isCompleted) {
        _creatingCompleter.complete();
      }
      LinuxWebViewCreationDiagnostics._report(error, stackTrace);
      if (error is! PlatformException) {
        FlutterError.reportError(
          FlutterErrorDetails(
            exception: error,
            stack: stackTrace,
            library: 'flutter_inappwebview_linux',
            context: ErrorDescription('while creating a Linux WebView'),
          ),
        );
      }
      Error.throwWithStackTrace(error, stackTrace);
    }

    // Native Linux creation is synchronous. A disposed owner still waits for
    // its reply, then releases the returned view without attaching callbacks.
    if (_disposeRequested) {
      _creatingCompleter.complete();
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

    if (!_disposeRequested) onPlatformViewCreated?.call(_textureId);
  }

  @override
  Future<void> dispose() {
    _disposeRequested = true;
    _cursorTimer?.cancel();
    _cursorTimer = null;
    _pendingCursorPos = null;
    return _disposeFuture ??= _dispose().then((_) {
      super.dispose();
    });
  }

  Future<void> _dispose() async {
    if (!_initializeRequested) {
      _isDisposed = true;
      _creatingCompleter.complete();
    }
    await _creatingCompleter.future;
    if (!_isDisposed) {
      _isDisposed = true;
      await _eventStreamSubscription?.cancel();
      if (_creationError == null) {
        await _pluginChannel.invokeMethod('dispose', {"id": _textureId});
      }
    }
  }

  /// Sets the surface size to the provided [size].
  Future<void> _setSize(Size size, double scaleFactor) async {
    if (_isDisposed || _disposeRequested || _creationError != null) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setSize', [
      size.width,
      size.height,
      scaleFactor,
    ]);
  }

  /// Sets the texture offset (position within the Flutter window).
  Future<void> _setTextureOffset(Offset offset) async {
    if (_isDisposed || _disposeRequested || _creationError != null) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setTextureOffset', [
      offset.dx,
      offset.dy,
    ]);
  }

  // A fast mouse reports up to ~1000 moves a second; each is a channel call
  // plus browser IPC. Moves inside one interval collapse into the last one.
  static const _cursorInterval = Duration(milliseconds: 8);
  Offset? _pendingCursorPos;
  Timer? _cursorTimer;

  /// Moves the virtual cursor to [position].
  Future<void> _setCursorPos(Offset position) async {
    if (_isDisposed || _disposeRequested) {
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

  // Native input uses the last cursor position; flush before buttons or wheel.
  void _flushCursorPos() {
    final pending = _pendingCursorPos;
    if (pending == null || _isDisposed || _disposeRequested) {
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
    if (_isDisposed || _disposeRequested) {
      return;
    }
    assert(value.isInitialized);
    _flushCursorPos();
    return _methodChannel.invokeMethod('setPointerButton', <String, dynamic>{
      'kind': kind.index,
      'button': button.index,
      'clickCount': 1,
    });
  }

  /// Indicates whether the specified [button] is currently down with click count.
  Future<void> _setPointerButtonStateWithClickCount(
    InAppWebViewPointerEventKind kind,
    PointerButton button,
    int clickCount,
  ) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    assert(value.isInitialized);
    _flushCursorPos();
    return _methodChannel.invokeMethod('setPointerButton', <String, dynamic>{
      'kind': kind.index,
      'button': button.index,
      'clickCount': clickCount,
    });
  }

  /// Sets the horizontal and vertical scroll delta.
  Future<void> _setScrollDelta(double dx, double dy) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    assert(value.isInitialized);
    _flushCursorPos();
    return _methodChannel.invokeMethod('setScrollDelta', [dx, dy]);
  }

  /// Sends a key event to the webview.
  Future<void> _sendKeyEvent(
    int type,
    int keyCode,
    int scanCode,
    int modifiers,
    String? characters,
  ) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('sendKeyEvent', <String, dynamic>{
      'type': type, // 0=press, 1=release
      'keyCode': keyCode,
      'scanCode': scanCode,
      'modifiers': modifiers,
      'characters': characters,
    });
  }

  /// Sends a touch event to the webview.
  /// [type]: 0=down, 1=up, 2=move, 3=cancel
  /// [touchPoints]: List of touch point maps with {id, x, y, type}
  Future<void> _sendTouchEvent(
    int type,
    int id,
    double x,
    double y,
    List<Map<String, dynamic>> touchPoints,
  ) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('sendTouchEvent', <String, dynamic>{
      'type': type,
      'id': id,
      'x': x,
      'y': y,
      'touchPoints': touchPoints,
    });
  }

  /// Sets the focus state of the webview.
  /// This is called when the Flutter widget gains or loses focus.
  Future<void> _setFocused(bool focused) async {
    if (_isDisposed || _disposeRequested) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setFocused', focused);
  }

  /// Rehosts the webview on another window after it moved between windows.
  /// A null [host] means the window cached at plugin registration.
  Future<void> _setHostView(LinuxWebViewHostHandles? host) async {
    if (_isDisposed || _disposeRequested || _creationError != null) {
      return;
    }
    assert(value.isInitialized);
    return _methodChannel.invokeMethod('setHostView', <String, dynamic>{
      if (host != null) 'windowHandle': host.windowHandle,
      if (host != null) 'flutterViewHandle': host.flutterViewHandle,
    });
  }
}

class CustomPlatformView extends StatefulWidget {
  /// An optional scale factor. Defaults to [FlutterView.devicePixelRatio] for
  /// rendering in native resolution.
  /// Setting this to 1.0 will disable high-DPI support.
  final double? scaleFactor;

  /// The [FilterQuality] used for scaling the texture's contents.
  /// Defaults to [FilterQuality.none] as this renders in native resolution.
  final FilterQuality filterQuality;

  final dynamic creationParams;

  final Function(int id)? onPlatformViewCreated;

  const CustomPlatformView({
    this.creationParams,
    this.onPlatformViewCreated,
    this.scaleFactor,
    this.filterQuality = FilterQuality.none,
    Key? key,
  }) : super(key: key);

  @override
  _CustomPlatformViewState createState() => _CustomPlatformViewState();
}

class _CustomPlatformViewState extends State<CustomPlatformView>
    with WidgetsBindingObserver {
  final GlobalKey _key = GlobalKey();
  final _downButtons = <int, PointerButton>{};

  PointerDeviceKind _pointerKind = PointerDeviceKind.unknown;

  MouseCursor _cursor = SystemMouseCursors.basic;

  final _controller = CustomPlatformViewController();
  final _focusNode = FocusNode();
  // Keep the route chosen on key-down through repeats and key-up, even if a
  // modifier is released before the shortcut's main key.
  final _appShortcutKeys = <PhysicalKeyboardKey>{};

  StreamSubscription? _cursorSubscription;
  bool _surfaceSizeReportScheduled = false;
  bool _surfaceSizeReportWaitingForReady = false;
  bool _surfaceSizeReportDirty = false;
  bool _textureOffsetReportScheduled = false;
  bool _textureOffsetReportWaitingForReady = false;
  bool _textureOffsetReportDirty = false;
  double? _lastObservedScaleFactor;
  Size? _laidOutSize;
  bool _initializeStarted = false;
  int? _hostFlutterViewId;
  int _hostChangeGeneration = 0;
  Future<void> _hostViewSyncFuture = Future<void>.value();

  // Track click timing for double-click detection
  DateTime? _lastClickTime;
  Offset? _lastClickPosition;
  int _clickCount = 0;
  static const _doubleClickTimeout = Duration(milliseconds: 400);
  static const _doubleClickDistance = 5.0;

  // Track active touch points for multi-touch support
  final _activeTouchPoints = <int, Offset>{};

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);

    _cursorSubscription = _controller._cursor.listen((cursor) {
      if (!mounted) {
        return;
      }
      setState(() {
        _cursor = cursor;
      });
    });
  }

  // Creation needs View.of (the host window), so it runs here, not initState.
  void _initializeController(LinuxWebViewHostHandles? host) {
    dynamic arguments = widget.creationParams;
    if (host != null &&
        (arguments == null || arguments is Map<String, dynamic>)) {
      arguments = <String, dynamic>{
        ...?arguments as Map<String, dynamic>?,
        'windowHandle': host.windowHandle,
        'flutterViewHandle': host.flutterViewHandle,
      };
    }
    unawaited(
      _controller
          .initialize(
            onPlatformViewCreated: (id) {
              if (!mounted) {
                return;
              }
              widget.onPlatformViewCreated?.call(id);
              setState(() {});
            },
            arguments: arguments,
          )
          .catchError((Object _) {}),
    );
  }

  void _syncHostView() {
    final viewId = View.of(context).viewId;
    if (!_initializeStarted) {
      _initializeStarted = true;
      _hostFlutterViewId = viewId;
      _initializeController(LinuxWebViewHostWindow.resolver?.call(viewId));
      return;
    }
    if (_hostFlutterViewId == viewId) {
      return;
    }
    // The widget was reparented into another window (e.g. a tab moved).
    _hostFlutterViewId = viewId;
    final generation = ++_hostChangeGeneration;
    _hostViewSyncFuture = _hostViewSyncFuture
        .then((_) => _rehost(viewId, generation))
        .catchError((Object _) {});
  }

  Future<void> _rehost(int viewId, int generation) async {
    await _controller.ready;
    if (!mounted || generation != _hostChangeGeneration) {
      return;
    }

    // Creation and earlier rehosts may finish after this window was destroyed
    // or its native handles changed. Resolve only when this rehost can run.
    // A null result must still reset the previous host to the default window.
    final host = LinuxWebViewHostWindow.resolver?.call(viewId);
    await _controller._setHostView(host);
    if (!mounted || generation != _hostChangeGeneration) {
      return;
    }

    // setHostView resets the native surface geometry. Replay both values even
    // when Flutter's logical size and effective scale have not changed.
    _scheduleSurfaceSizeReport();
    _scheduleTextureOffsetReport();
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _syncHostView();
    final scaleFactor = _effectiveScaleFactor;
    if (_lastObservedScaleFactor != scaleFactor) {
      _lastObservedScaleFactor = scaleFactor;
      _scheduleSurfaceSizeReport();
      _scheduleTextureOffsetReport();
    }
  }

  @override
  void didChangeMetrics() {
    super.didChangeMetrics();
    if (widget.scaleFactor != null) {
      return;
    }
    final scaleFactor = _effectiveScaleFactor;
    if (_lastObservedScaleFactor != scaleFactor) {
      _lastObservedScaleFactor = scaleFactor;
      _scheduleSurfaceSizeReport();
    }
  }

  @override
  void didUpdateWidget(covariant CustomPlatformView oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.scaleFactor != widget.scaleFactor) {
      _lastObservedScaleFactor = _effectiveScaleFactor;
      _scheduleSurfaceSizeReport();
    }
  }

  double get _effectiveScaleFactor =>
      widget.scaleFactor ?? View.of(context).devicePixelRatio;

  @override
  Widget build(BuildContext context) {
    return Focus(
      autofocus: true,
      focusNode: _focusNode,
      canRequestFocus: true,
      debugLabel: "flutter_inappwebview_linux_custom_platform_view",
      onFocusChange: (focused) {
        if (!focused) {
          // Releases may arrive at a different focus node. Do not reuse an
          // earlier shortcut route when this WebView receives focus again.
          _appShortcutKeys.clear();
        }
        // WebKit must know the focus state before input reaches text fields.
        if (_controller.value.isInitialized) {
          _controller._setFocused(focused);
        }
      },
      onKeyEvent: _handleKeyEvent,
      child: SizedBox.expand(key: _key, child: _buildInner()),
    );
  }

  KeyEventResult _handleKeyEvent(FocusNode node, KeyEvent event) {
    if (!_controller.value.isInitialized) {
      return KeyEventResult.ignored;
    }

    // Determine event type: 0=press, 1=release
    int type;
    if (event is KeyDownEvent) {
      type = 0;
    } else if (event is KeyUpEvent) {
      type = 1;
    } else if (event is KeyRepeatEvent) {
      type = 2; // Repeat event
    } else {
      return KeyEventResult.ignored;
    }

    // Build modifiers bitmask matching WPE's wpe_input_modifier enum:
    // Control = bit 0, Shift = bit 1, Alt = bit 2, Meta = bit 3
    int modifiers = 0;
    if (HardwareKeyboard.instance.isControlPressed)
      modifiers |= 1; // wpe_input_keyboard_modifier_control
    if (HardwareKeyboard.instance.isShiftPressed)
      modifiers |= 2; // wpe_input_keyboard_modifier_shift
    if (HardwareKeyboard.instance.isAltPressed)
      modifiers |= 4; // wpe_input_keyboard_modifier_alt
    if (HardwareKeyboard.instance.isMetaPressed)
      modifiers |= 8; // wpe_input_keyboard_modifier_meta

    // For Ctrl/Meta combinations, don't send the character
    final hasControlOrMeta = (modifiers & 0x9) != 0; // Ctrl=1 or Meta=8
    String? characters = hasControlOrMeta ? null : event.character;

    // Get X11 keysym for the key
    final keyCode = getX11Keysym(event.logicalKey, event.character);

    // Get X11 keycode from physical key (USB HID -> evdev -> X11)
    final usbHid = event.physicalKey.usbHidUsage & 0xFFFF;
    final scanCode = usbHidToX11Keycode(usbHid);

    _controller._sendKeyEvent(type, keyCode, scanCode, modifiers, characters);

    // The key already went to WebKit. For app-level chords (Ctrl/Alt/Meta +
    // a non-editing key) and function keys, also let the event continue up
    // the Flutter focus tree, so the host app's shortcuts (e.g. a
    // FocusManager late key handler) still work while the WebView is focused.
    // Escape also continues to the host so it can exit fullscreen entered with
    // F11. Delivery to WebKit and the host is intentional, not exclusive.
    // Text typing and editing chords stay consumed by the WebView.
    final bool isAppShortcut;
    if (event is KeyDownEvent) {
      isAppShortcut = _isAppShortcutKey(event, modifiers);
      if (isAppShortcut) {
        _appShortcutKeys.add(event.physicalKey);
      } else {
        _appShortcutKeys.remove(event.physicalKey);
      }
    } else if (event is KeyUpEvent) {
      isAppShortcut = _appShortcutKeys.remove(event.physicalKey);
    } else {
      isAppShortcut = _appShortcutKeys.contains(event.physicalKey);
    }
    if (isAppShortcut) {
      return KeyEventResult.ignored;
    }
    return KeyEventResult.handled;
  }

  static final Set<LogicalKeyboardKey> _webViewEditingKeys = {
    LogicalKeyboardKey.keyA,
    LogicalKeyboardKey.keyC,
    LogicalKeyboardKey.keyV,
    LogicalKeyboardKey.keyX,
    LogicalKeyboardKey.keyZ,
    LogicalKeyboardKey.keyY,
    LogicalKeyboardKey.insert,
  };

  static final Set<LogicalKeyboardKey> _webViewNavigationKeys = {
    LogicalKeyboardKey.arrowLeft,
    LogicalKeyboardKey.arrowRight,
    LogicalKeyboardKey.arrowUp,
    LogicalKeyboardKey.arrowDown,
    LogicalKeyboardKey.home,
    LogicalKeyboardKey.end,
    LogicalKeyboardKey.backspace,
    LogicalKeyboardKey.delete,
  };

  static final Set<LogicalKeyboardKey> _modifierKeys = {
    ...LogicalKeyboardKey.expandSynonyms({
      LogicalKeyboardKey.control,
      LogicalKeyboardKey.shift,
      LogicalKeyboardKey.alt,
      LogicalKeyboardKey.meta,
    }),
    LogicalKeyboardKey.altGraph,
  };

  static bool _isAppShortcutKey(KeyEvent event, int modifiers) {
    final key = event.logicalKey;
    if (_modifierKeys.contains(key)) return false;
    final isFunctionKey =
        key.keyId >= LogicalKeyboardKey.f1.keyId &&
        key.keyId <= LogicalKeyboardKey.f24.keyId;
    if (isFunctionKey || key == LogicalKeyboardKey.escape) return true;
    // Ctrl=1, Alt=4, Meta=8 (Shift alone is plain typing).
    final isChord = (modifiers & 0xD) != 0;
    if (!isChord) return false;
    // AltGr may be reported as its own key or as Ctrl+right-Alt with a
    // character. Left-Alt chords remain available to application shortcuts.
    if (HardwareKeyboard.instance.isLogicalKeyPressed(
          LogicalKeyboardKey.altGraph,
        ) ||
        ((modifiers & 0xD) == 0x5 &&
            HardwareKeyboard.instance.isLogicalKeyPressed(
              LogicalKeyboardKey.altRight,
            ) &&
            (event.character?.isNotEmpty ?? false))) {
      return false;
    }
    if (_webViewNavigationKeys.contains(key)) return false;
    // Alt+X is an application shortcut; Ctrl/Meta+X is text editing. The
    // native Linux clipboard path also consumes Ctrl+Alt editing chords.
    final hasControlOrMeta = (modifiers & 0x9) != 0;
    return !hasControlOrMeta || !_webViewEditingKeys.contains(key);
  }

  Widget _buildInner() {
    return LayoutBuilder(
      builder: (context, constraints) {
        if (_laidOutSize != constraints.biggest) {
          _laidOutSize = constraints.biggest;
          _scheduleSurfaceSizeReport();
          _scheduleTextureOffsetReport();
        }
        return _buildContent();
      },
    );
  }

  Widget _buildContent() {
    return NotificationListener<SizeChangedLayoutNotification>(
      onNotification: (notification) {
        _scheduleSurfaceSizeReport();
        _scheduleTextureOffsetReport();
        return true;
      },
      child: SizeChangedLayoutNotifier(
        child: _controller.value.isInitialized
            ? Listener(
                behavior: HitTestBehavior.opaque,
                onPointerHover: (ev) {
                  if (_pointerKind == PointerDeviceKind.touch) {
                    return;
                  }
                  _controller._setCursorPos(ev.localPosition);
                },
                onPointerDown: (ev) async {
                  _scheduleSurfaceSizeReport();
                  // Position-only moves do not trigger a size notification.
                  // Send the current offset before forwarding this input.
                  unawaited(_reportTextureOffset());

                  final needsFocus = !_focusNode.hasFocus;
                  if (needsFocus) {
                    // Await focus so WebKit applies this click to the element
                    // instead of consuming it just to activate the view.
                    if (_controller.value.isInitialized) {
                      await _controller._setFocused(true);
                    }
                    _focusNode.requestFocus();
                  }

                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    // Handle touch event
                    _activeTouchPoints[ev.pointer] = ev.localPosition;
                    _sendTouchEvent(
                      0,
                      ev.pointer,
                      ev.localPosition,
                    ); // 0 = down
                    return;
                  }

                  // Update cursor position first
                  _controller._setCursorPos(ev.localPosition);

                  final button = _getButton(ev.buttons);
                  _downButtons[ev.pointer] = button;

                  // Detect double/triple click
                  final now = DateTime.now();
                  final timeSinceLastClick = _lastClickTime != null
                      ? now.difference(_lastClickTime!)
                      : const Duration(days: 1);
                  final distanceFromLastClick = _lastClickPosition != null
                      ? (ev.localPosition - _lastClickPosition!).distance
                      : double.infinity;

                  if (timeSinceLastClick < _doubleClickTimeout &&
                      distanceFromLastClick < _doubleClickDistance) {
                    _clickCount++;
                    if (_clickCount > 3) _clickCount = 1;
                  } else {
                    _clickCount = 1;
                  }

                  _lastClickTime = now;
                  _lastClickPosition = ev.localPosition;

                  // Send click with count for double/triple click
                  _controller._setPointerButtonStateWithClickCount(
                    InAppWebViewPointerEventKind.down,
                    button,
                    _clickCount,
                  );
                },
                onPointerUp: (ev) {
                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    // Handle touch event
                    _activeTouchPoints[ev.pointer] = ev.localPosition;
                    _sendTouchEvent(1, ev.pointer, ev.localPosition); // 1 = up
                    _activeTouchPoints.remove(ev.pointer);
                    return;
                  }
                  final button = _downButtons.remove(ev.pointer);
                  if (button != null) {
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.up,
                      button,
                    );
                  }
                },
                onPointerCancel: (ev) {
                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    // Handle touch cancel
                    _activeTouchPoints.remove(ev.pointer);
                    _sendTouchEvent(
                      3,
                      ev.pointer,
                      ev.localPosition,
                    ); // 3 = cancel
                    return;
                  }
                  final button = _downButtons.remove(ev.pointer);
                  if (button != null) {
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.cancel,
                      button,
                    );
                  }
                },
                onPointerMove: (ev) {
                  _pointerKind = ev.kind;
                  if (ev.kind == PointerDeviceKind.touch) {
                    // Handle touch move
                    _activeTouchPoints[ev.pointer] = ev.localPosition;
                    _sendTouchEvent(
                      2,
                      ev.pointer,
                      ev.localPosition,
                    ); // 2 = move
                    return;
                  }
                  _controller._setCursorPos(ev.localPosition);
                },
                onPointerSignal: (signal) {
                  if (signal is PointerScrollEvent) {
                    _controller._setScrollDelta(
                      -signal.scrollDelta.dx,
                      -signal.scrollDelta.dy,
                    );
                  }
                },
                onPointerPanZoomUpdate: (ev) {
                  _controller._setScrollDelta(ev.panDelta.dx, ev.panDelta.dy);
                },
                child: MouseRegion(
                  cursor: _cursor,
                  onEnter: (ev) {
                    final button = _getButton(ev.buttons);
                    _controller._setPointerButtonState(
                      InAppWebViewPointerEventKind.enter,
                      button,
                    );
                  },
                  onExit: (ev) {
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
              )
            : const SizedBox(),
      ),
    );
  }

  /// Sends a touch event to the webview with all active touch points
  void _sendTouchEvent(int type, int pointerId, Offset position) {
    // Build list of all active touch points for multi-touch support
    final touchPoints = _activeTouchPoints.entries.map((entry) {
      // Determine the type for each touch point in the event
      // The main touch point uses the event type, others are motion
      int pointType = entry.key == pointerId ? type : 2; // 2 = motion
      return <String, dynamic>{
        'id': entry.key,
        'x': entry.value.dx,
        'y': entry.value.dy,
        'type': pointType,
      };
    }).toList();

    _controller._sendTouchEvent(
      type,
      pointerId,
      position.dx,
      position.dy,
      touchPoints,
    );
  }

  void _scheduleSurfaceSizeReport() {
    _surfaceSizeReportDirty = true;
    if (_surfaceSizeReportScheduled || _surfaceSizeReportWaitingForReady) {
      return;
    }

    _surfaceSizeReportScheduled = true;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      _surfaceSizeReportScheduled = false;
      unawaited(_flushSurfaceSizeReport());
    });
    SchedulerBinding.instance.ensureVisualUpdate();
  }

  Future<void> _flushSurfaceSizeReport() async {
    if (!mounted || !_surfaceSizeReportDirty) {
      return;
    }

    _surfaceSizeReportWaitingForReady = true;
    await _controller.ready;
    _surfaceSizeReportWaitingForReady = false;
    if (!mounted) {
      return;
    }

    // Read geometry only after creation completes so several pending layout
    // changes collapse to the latest logical size and scale factor.
    _surfaceSizeReportDirty = false;
    final box = _key.currentContext?.findRenderObject() as RenderBox?;
    if (box != null && box.hasSize) {
      await _controller._setSize(box.size, _effectiveScaleFactor);
    }

    if (_surfaceSizeReportDirty) {
      _scheduleSurfaceSizeReport();
    }
  }

  void _scheduleTextureOffsetReport() {
    _textureOffsetReportDirty = true;
    if (_textureOffsetReportScheduled || _textureOffsetReportWaitingForReady) {
      return;
    }

    _textureOffsetReportScheduled = true;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      _textureOffsetReportScheduled = false;
      unawaited(_flushTextureOffsetReport());
    });
    SchedulerBinding.instance.ensureVisualUpdate();
  }

  Future<void> _flushTextureOffsetReport() async {
    if (!mounted || !_textureOffsetReportDirty) {
      return;
    }

    if (!_controller.value.isInitialized) {
      _textureOffsetReportWaitingForReady = true;
      await _controller.ready;
      _textureOffsetReportWaitingForReady = false;
      if (!mounted || !_controller.value.isInitialized) {
        return;
      }
    }

    _textureOffsetReportDirty = false;
    await _reportTextureOffset();
    if (_textureOffsetReportDirty) {
      _scheduleTextureOffsetReport();
    }
  }

  Future<void> _reportTextureOffset() {
    if (!mounted || !_controller.value.isInitialized) {
      return Future<void>.value();
    }
    final box = _key.currentContext?.findRenderObject() as RenderBox?;
    if (box != null && box.hasSize) {
      // Invoke the channel synchronously so FIFO ordering puts this offset
      // ahead of pointer/touch messages, without waiting for the native reply.
      return _controller._setTextureOffset(box.localToGlobal(Offset.zero));
    }
    return Future<void>.value();
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
    _cursorSubscription?.cancel();
    _controller.dispose();
    _focusNode.dispose();
  }
}
