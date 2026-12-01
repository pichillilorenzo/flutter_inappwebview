import 'dart:async';

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_inappwebview_linux/src/in_app_webview/custom_platform_view.dart';
import 'package:flutter_test/flutter_test.dart';

const _manager = MethodChannel(
  'com.pichillilorenzo/flutter_inappwebview_manager',
);
const _view = MethodChannel('com.pichillilorenzo/custom_platform_view_70');
const _events = MethodChannel(
  'com.pichillilorenzo/custom_platform_view_70_events',
);
const _deadline = Duration(seconds: 1);

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  final messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  late Completer<Object?> creation;
  late List<MethodCall> calls;
  late List<MethodCall> viewCalls;
  late List<MethodCall> eventCalls;
  late List<LinuxWebViewCreationFailure> failures;
  late StreamSubscription<LinuxWebViewCreationFailure> subscription;
  Completer<void>? releaseDisposal;

  setUp(() {
    creation = Completer<Object?>();
    calls = [];
    viewCalls = [];
    eventCalls = [];
    failures = [];
    releaseDisposal = null;
    subscription = LinuxWebViewCreationDiagnostics.creationErrors.listen(
      failures.add,
    );
    messenger.setMockMethodCallHandler(_manager, (call) async {
      calls.add(call);
      if (call.method == 'createInAppWebView') return creation.future;
      if (call.method == 'dispose') await releaseDisposal?.future;
      return null;
    });
    messenger.setMockMethodCallHandler(_view, (call) async {
      viewCalls.add(call);
      return null;
    });
    messenger.setMockMethodCallHandler(_events, (call) async {
      eventCalls.add(call);
      return null;
    });
  });
  tearDown(() async {
    await subscription.cancel();
    for (final channel in [_manager, _view, _events]) {
      messenger.setMockMethodCallHandler(channel, null);
    }
  });

  test(
    'dispose before initialize resolves ready and cannot create later',
    () async {
      final controller = CustomPlatformViewController();
      final disposal = controller.dispose();
      expect(identical(disposal, controller.dispose()), isTrue);
      await disposal.timeout(_deadline);
      await controller.ready.timeout(_deadline);
      await controller.initialize();
      await controller.dispose();
      expect(calls, isEmpty);
    },
  );

  test(
    'pending success is released once without publishing initialization',
    () async {
      final controller = CustomPlatformViewController();
      var callbacks = 0;
      var notifications = 0;
      controller.addListener(() => notifications++);
      final initialized = controller.initialize(
        onPlatformViewCreated: (_) => callbacks++,
      );
      final duplicateInitialization = controller.initialize();
      var disposed = false;
      final disposal = controller.dispose();
      unawaited(disposal.then((_) => disposed = true));
      expect(identical(disposal, controller.dispose()), isTrue);
      await Future<void>.delayed(Duration.zero);
      expect(disposed, isFalse);
      creation.complete(70);
      await Future.wait([
        initialized,
        duplicateInitialization,
        disposal,
      ]).timeout(_deadline);
      expect(callbacks, 0);
      expect(notifications, 0);
      expect(controller.value.isInitialized, isFalse);
      expect(calls.map((call) => call.method), [
        'createInAppWebView',
        'dispose',
      ]);
      expect(calls.last.arguments, {'id': 70});
      expect(eventCalls, isEmpty);
      expect(viewCalls, isEmpty);
      expect(failures, isEmpty);
      await controller.dispose();
    },
  );

  test('pending failure releases disposal and preserves diagnostics', () async {
    final controller = CustomPlatformViewController();
    final initialized = expectLater(
      controller.initialize(),
      throwsA(isA<PlatformException>()),
    );
    final disposal = controller.dispose();
    expect(identical(disposal, controller.dispose()), isTrue);
    creation.completeError(PlatformException(code: 'WEBVIEW_CREATION_FAILED'));
    await Future.wait([initialized, disposal]).timeout(_deadline);
    await controller.ready.timeout(_deadline);
    await Future<void>.delayed(Duration.zero);
    expect(failures, hasLength(1));
    expect(calls.map((call) => call.method), ['createInAppWebView']);
    expect(eventCalls, isEmpty);
  });

  test(
    'live repeated disposal shares completion and cancels events once',
    () async {
      final controller = CustomPlatformViewController();
      creation.complete(70);
      await controller.initialize();
      await Future<void>.delayed(Duration.zero);
      releaseDisposal = Completer<void>();
      final disposal = controller.dispose();
      expect(identical(disposal, controller.dispose()), isTrue);
      await Future<void>.delayed(Duration.zero);
      expect(calls.where((call) => call.method == 'dispose'), hasLength(1));
      expect(eventCalls.map((call) => call.method), ['listen', 'cancel']);
      releaseDisposal!.complete();
      await disposal.timeout(_deadline);
      await controller.dispose();
    },
  );

  test(
    'a listener disposing initialization suppresses the owner callback',
    () async {
      final controller = CustomPlatformViewController();
      var callbacks = 0;
      Future<void>? disposal;
      controller.addListener(() => disposal = controller.dispose());
      creation.complete(70);
      await controller.initialize(onPlatformViewCreated: (_) => callbacks++);
      await disposal!.timeout(_deadline);
      expect(callbacks, 0);
      expect(calls.where((call) => call.method == 'dispose'), hasLength(1));
    },
  );

  for (final fail in [false, true]) {
    testWidgets(
      'removed widget handles delayed creation ${fail ? 'failure' : 'success'}',
      (tester) async {
        creation = Completer<Object?>();
        var callbacks = 0;
        await tester.pumpWidget(
          MaterialApp(
            home: SizedBox(
              width: 200,
              height: 100,
              child: CustomPlatformView(
                onPlatformViewCreated: (_) => callbacks++,
              ),
            ),
          ),
        );
        await tester.pumpWidget(const SizedBox());
        if (fail) {
          creation.completeError(
            PlatformException(code: 'WEBVIEW_CREATION_FAILED'),
          );
        } else {
          creation.complete(70);
        }
        await tester.pumpAndSettle();
        await tester.runAsync(() async {
          await Future<void>.delayed(Duration.zero);
        });
        await tester.pumpAndSettle();
        expect(callbacks, 0);
        expect(tester.takeException(), isNull);
        expect(eventCalls, isEmpty);
        expect(calls.map((call) => call.method), [
          'createInAppWebView',
          if (!fail) 'dispose',
        ]);
        expect(failures, hasLength(fail ? 1 : 0));
      },
    );
  }

  testWidgets('pending cursor input stops while native disposal is pending', (
    tester,
  ) async {
    creation = Completer<Object?>()..complete(70);
    await tester.pumpWidget(
      const MaterialApp(
        home: Center(
          child: SizedBox(width: 200, height: 100, child: CustomPlatformView()),
        ),
      ),
    );
    await tester.pumpAndSettle();
    final center = tester.getCenter(find.byType(CustomPlatformView));
    final mouse = TestPointer(1, PointerDeviceKind.mouse);
    await tester.sendEventToBinding(mouse.hover(center));
    await tester.sendEventToBinding(mouse.hover(center + const Offset(7, 0)));
    releaseDisposal = Completer<void>();
    await tester.pumpWidget(const SizedBox());
    viewCalls.clear();
    await tester.pump(const Duration(milliseconds: 16));
    expect(viewCalls.where((call) => call.method == 'setCursorPos'), isEmpty);
    releaseDisposal!.complete();
    await tester.pumpAndSettle();
    expect(tester.takeException(), isNull);
  });
}
