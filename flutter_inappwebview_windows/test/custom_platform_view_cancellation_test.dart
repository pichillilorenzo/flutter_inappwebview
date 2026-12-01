import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/_static_channel.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/custom_platform_view.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/webview_creation_failure.dart';

const _deadline = Duration(seconds: 3);

PlatformException _cancelled() => PlatformException(
  code: 'WEBVIEW_CREATION_CANCELLED',
  message: 'InAppWebView creation was cancelled.',
);

class _NativeRequest {
  final started = Completer<String?>();
  final response = Completer<Object?>();
  final cancelReceived = Completer<void>();
  final cancelResponse = Completer<bool>();
  String? id;
  bool supportsCancellation = true;
}

class _NativeHarness {
  final requests = <String, _NativeRequest>{};
  final calls = <MethodCall>[];
  final viewCalls = <MethodCall>[];
  final eventCalls = <MethodCall>[];
  final controllers = <CustomPlatformViewController>[];
  final channels = <MethodChannel>[];
  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;

  _NativeHarness() {
    messenger.setMockMethodCallHandler(IN_APP_WEBVIEW_STATIC_CHANNEL, (
      call,
    ) async {
      calls.add(call);
      final arguments = call.arguments as Map;
      if (call.method == 'createInAppWebView') {
        final request = requests[arguments['testLabel']]!;
        request.id = arguments['creationRequestId'] as String?;
        request.started.complete(request.id);
        final response = await request.response.future;
        final id = response is int ? response : (response as Map?)?['id'];
        if (id is int) {
          for (final suffix in ['', '_events']) {
            final channel = MethodChannel(
              'com.pichillilorenzo/custom_platform_view_$id$suffix',
            );
            channels.add(channel);
            messenger.setMockMethodCallHandler(channel, (call) async {
              (suffix.isEmpty ? viewCalls : eventCalls).add(call);
              return null;
            });
          }
        }
        return response;
      }
      if (call.method == 'cancelInAppWebViewCreation') {
        final request = requests.values.singleWhere(
          (request) => request.id == arguments['creationRequestId'],
        );
        request.cancelReceived.complete();
        if (!request.supportsCancellation) throw MissingPluginException();
        return request.cancelResponse.future;
      }
      if (call.method == 'dispose') return null;
      throw StateError('Unexpected native method: ${call.method}');
    });
  }

  _NativeRequest request(String label) => requests[label] = _NativeRequest();

  CustomPlatformViewController controller() {
    final result = CustomPlatformViewController();
    controllers.add(result);
    return result;
  }

  List<MethodCall> get disposals =>
      calls.where((call) => call.method == 'dispose').toList();

  Future<void> close() async {
    try {
      final disposals = controllers.map((controller) => controller.dispose());
      final completion = Future.wait(disposals);
      for (final request in requests.values) {
        if (!request.cancelResponse.isCompleted) {
          request.cancelResponse.complete(true);
        }
        if (request.started.isCompleted && !request.response.isCompleted) {
          request.response.complete(999);
        }
      }
      await completion.timeout(_deadline);
      await Future<void>.delayed(Duration.zero);
    } finally {
      messenger.setMockMethodCallHandler(IN_APP_WEBVIEW_STATIC_CHANNEL, null);
      for (final channel in channels) {
        messenger.setMockMethodCallHandler(channel, null);
      }
    }
  }
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  late _NativeHarness native;
  late List<WindowsWebViewCreationFailure> failures;
  late StreamSubscription<WindowsWebViewCreationFailure> failureSubscription;

  setUp(() {
    native = _NativeHarness();
    failures = [];
    failureSubscription = WindowsWebViewCreationFailures.stream.listen(
      failures.add,
    );
  });

  tearDown(() async {
    try {
      await native.close();
    } finally {
      await failureSubscription.cancel();
    }
  });

  test(
    'pending dispose cancels by its own ID before creation replies',
    () async {
      final request = native.request('first');
      final controller = native.controller();
      final arguments = {'testLabel': 'first', 'creationRequestId': 'supplied'};
      var ownerCallbacks = 0;
      final creation = controller.initialize(
        arguments: arguments,
        flutterViewId: 37,
        onPlatformViewCreated: (_) => ownerCallbacks++,
      );
      final requestId = await request.started.future.timeout(_deadline);
      final disposal = controller.dispose();
      expect(identical(disposal, controller.dispose()), isTrue);
      await Future<void>.delayed(Duration.zero);
      expect(
        native.calls.map((call) => call.method),
        contains('cancelInAppWebViewCreation'),
      );
      await request.cancelReceived.future.timeout(_deadline);
      expect(requestId, isNotEmpty);
      expect(requestId, isNot('supplied'));
      expect(arguments['creationRequestId'], 'supplied');
      expect((native.calls.first.arguments as Map)['flutterViewId'], 37);
      request.cancelResponse.complete(true);
      await disposal.timeout(_deadline);
      await controller.ready.timeout(_deadline);
      expect(request.response.isCompleted, isFalse);
      expect(native.disposals, isEmpty);
      request.response.completeError(_cancelled());
      await creation.timeout(_deadline);
      await Future<void>.delayed(Duration.zero);
      expect(ownerCallbacks, 0);
      expect(failures, isEmpty);
      expect(native.calls.map((call) => call.method), [
        'createInAppWebView',
        'cancelInAppWebViewCreation',
      ]);
    },
  );

  test(
    'cancel error does not replace the native cancellation acknowledgment',
    () async {
      final request = native.request('first');
      final controller = native.controller();
      final creation = controller.initialize(arguments: {'testLabel': 'first'});
      await request.started.future.timeout(_deadline);
      var disposed = false;
      final disposal = controller.dispose().then((_) => disposed = true);
      await request.cancelReceived.future.timeout(_deadline);
      request.response.completeError(_cancelled());
      await creation.timeout(_deadline);
      await Future<void>.delayed(Duration.zero);
      expect(disposed, isFalse);
      request.cancelResponse.complete(true);
      await disposal.timeout(_deadline);
      expect(failures, isEmpty);
      expect(native.disposals, isEmpty);
    },
  );

  test('committed creation is disposed once when cancellation loses', () async {
    final request = native.request('first');
    final controller = native.controller();
    var ownerCallbacks = 0;
    final creation = controller.initialize(
      arguments: {'testLabel': 'first'},
      onPlatformViewCreated: (_) => ownerCallbacks++,
    );
    await request.started.future.timeout(_deadline);
    final disposal = controller.dispose();
    await request.cancelReceived.future.timeout(_deadline);
    request.response.complete({'id': 101, 'renderMode': 'hwnd'});
    await creation.timeout(_deadline);
    request.cancelResponse.complete(false);
    await disposal.timeout(_deadline);
    expect(native.disposals.map((call) => call.arguments), [
      {'id': 101},
    ]);
    expect(ownerCallbacks, 0);
    expect(
      native.viewCalls.map((call) => call.method),
      contains('setHostWindowHidden'),
    );
    expect(failures, isEmpty);
  });

  test('older native plugin retains the wait then dispose protocol', () async {
    final request = native.request('legacy')..supportsCancellation = false;
    final controller = native.controller();
    final creation = controller.initialize(arguments: {'testLabel': 'legacy'});
    await request.started.future.timeout(_deadline);
    var disposed = false;
    final disposal = controller.dispose().then((_) => disposed = true);
    await request.cancelReceived.future.timeout(_deadline);
    await Future<void>.delayed(Duration.zero);
    expect(disposed, isFalse);
    request.response.complete(102);
    await creation.timeout(_deadline);
    await disposal.timeout(_deadline);
    expect(native.disposals.map((call) => call.arguments), [
      {'id': 102},
    ]);
    expect(failures, isEmpty);
  });

  test('cancelling one controller leaves the other creation active', () async {
    final first = native.request('first');
    final second = native.request('second');
    final firstController = native.controller();
    final secondController = native.controller();
    var secondCallbacks = 0;
    final firstCreation = firstController.initialize(
      arguments: {'testLabel': 'first'},
    );
    final secondCreation = secondController.initialize(
      arguments: {'testLabel': 'second'},
      onPlatformViewCreated: (_) => secondCallbacks++,
    );
    final ids = await Future.wait([
      first.started.future,
      second.started.future,
    ]).timeout(_deadline);
    expect(ids.toSet(), hasLength(2));
    final firstDisposal = firstController.dispose();
    await first.cancelReceived.future.timeout(_deadline);
    first.cancelResponse.complete(true);
    first.response.completeError(_cancelled());
    await Future.wait([firstCreation, firstDisposal]).timeout(_deadline);
    expect(second.cancelReceived.isCompleted, isFalse);
    expect(second.response.isCompleted, isFalse);
    second.response.complete({'id': 202, 'renderMode': 'composition'});
    await secondCreation.timeout(_deadline);
    expect(secondCallbacks, 1);
    await secondController.dispose().timeout(_deadline);
    expect(native.disposals.map((call) => call.arguments), [
      {'id': 202},
    ]);
    expect(failures, isEmpty);
  });

  test(
    'unexpected late success after accepted cancellation is released',
    () async {
      final request = native.request('first');
      final controller = native.controller();
      var ownerCallbacks = 0;
      final creation = controller.initialize(
        arguments: {'testLabel': 'first'},
        onPlatformViewCreated: (_) => ownerCallbacks++,
      );
      await request.started.future.timeout(_deadline);
      final disposal = controller.dispose();
      await request.cancelReceived.future.timeout(_deadline);
      request.cancelResponse.complete(true);
      await disposal.timeout(_deadline);
      request.response.complete({'id': 303, 'renderMode': 'composition'});
      await creation.timeout(_deadline);
      expect(native.disposals.map((call) => call.arguments), [
        {'id': 303},
      ]);
      expect(native.eventCalls, isEmpty);
      expect(native.viewCalls, isEmpty);
      expect(ownerCallbacks, 0);
      expect(failures, isEmpty);
    },
  );

  test(
    'unsolicited cancellation remains an observable creation failure',
    () async {
      final request = native.request('first');
      final controller = native.controller();
      final expectation = expectLater(
        controller.initialize(arguments: {'testLabel': 'first'}),
        throwsA(
          isA<PlatformException>().having(
            (error) => error.code,
            'code',
            'WEBVIEW_CREATION_CANCELLED',
          ),
        ),
      );
      await request.started.future.timeout(_deadline);
      request.response.completeError(_cancelled());
      await expectation.timeout(_deadline);
      await Future<void>.delayed(Duration.zero);
      expect(failures, hasLength(1));
      expect(request.cancelReceived.isCompleted, isFalse);
      await controller.dispose().timeout(_deadline);
      expect(native.disposals, isEmpty);
    },
  );
}
