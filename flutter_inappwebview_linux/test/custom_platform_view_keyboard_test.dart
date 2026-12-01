import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_inappwebview_linux/src/in_app_webview/custom_platform_view.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  const manager = MethodChannel(
    'com.pichillilorenzo/flutter_inappwebview_manager',
  );
  const view = MethodChannel('com.pichillilorenzo/custom_platform_view_1');
  const events = MethodChannel(
    'com.pichillilorenzo/custom_platform_view_1_events',
  );
  late List<Map<dynamic, dynamic>> nativeKeys;
  late List<KeyEvent> hostKeys;

  KeyEventResult hostHandler(KeyEvent event) {
    hostKeys.add(event);
    return KeyEventResult.handled;
  }

  setUp(() {
    nativeKeys = [];
    hostKeys = [];
    final messenger =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    messenger.setMockMethodCallHandler(
      manager,
      (call) async => call.method == 'createInAppWebView' ? 1 : null,
    );
    messenger.setMockMethodCallHandler(view, (call) async {
      if (call.method == 'sendKeyEvent') {
        nativeKeys.add(call.arguments as Map<dynamic, dynamic>);
      }
      return null;
    });
    messenger.setMockMethodCallHandler(events, (call) async => null);
    FocusManager.instance.addLateKeyEventHandler(hostHandler);
  });

  tearDown(() {
    FocusManager.instance.removeLateKeyEventHandler(hostHandler);
    final messenger =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    for (final channel in [manager, view, events]) {
      messenger.setMockMethodCallHandler(channel, null);
    }
  });

  Future<FocusNode> mount(WidgetTester tester, {FocusNode? otherFocus}) async {
    await tester.pumpWidget(
      MaterialApp(
        home: Scaffold(
          body: Column(
            children: [
              const Expanded(child: CustomPlatformView()),
              if (otherFocus != null)
                Focus(focusNode: otherFocus, child: const SizedBox()),
            ],
          ),
        ),
      ),
    );
    await tester.pumpAndSettle();
    final focus = tester.widget<Focus>(
      find.byWidgetPredicate(
        (widget) =>
            widget is Focus &&
            widget.debugLabel ==
                'flutter_inappwebview_linux_custom_platform_view',
      ),
    );
    focus.focusNode!.requestFocus();
    await tester.pump();
    expect(FocusManager.instance.primaryFocus, same(focus.focusNode));
    nativeKeys.clear();
    hostKeys.clear();
    return focus.focusNode!;
  }

  // Flutter's legacy Linux test key map omits F24 and AltGraph. Dispatch
  // modern KeyEvents through the real hardware and focus handlers for them.
  void dispatch(KeyEvent event) {
    HardwareKeyboard.instance.handleKeyEvent(event);
    ServicesBinding.instance.keyEventManager.keyMessageHandler!(
      KeyMessage([event], null),
    );
  }

  Future<void> chord(
    WidgetTester tester,
    List<LogicalKeyboardKey> modifiers,
    LogicalKeyboardKey key, {
    String? character,
  }) async {
    for (final modifier in modifiers) {
      await tester.sendKeyDownEvent(modifier, platform: 'linux');
    }
    await tester.sendKeyEvent(key, platform: 'linux', character: character);
    for (final modifier in modifiers.reversed) {
      await tester.sendKeyUpEvent(modifier, platform: 'linux');
    }
  }

  testWidgets('Alt letter shortcuts and Ctrl+1 reach WebKit and the host', (
    tester,
  ) async {
    await mount(tester);
    for (final key in [
      LogicalKeyboardKey.keyA,
      LogicalKeyboardKey.keyC,
      LogicalKeyboardKey.keyV,
      LogicalKeyboardKey.keyX,
      LogicalKeyboardKey.keyY,
      LogicalKeyboardKey.keyZ,
    ]) {
      hostKeys.clear();
      nativeKeys.clear();
      await chord(tester, [LogicalKeyboardKey.altLeft], key);
      expect(hostKeys.map((event) => event.logicalKey), [key, key]);
      expect(hostKeys.first, isA<KeyDownEvent>());
      expect(hostKeys.last, isA<KeyUpEvent>());
      // Both deliveries are intentional, even when the host handles the key.
      expect(nativeKeys.map((event) => event['type']), [0, 0, 1, 1]);
    }
    hostKeys.clear();
    await chord(tester, [
      LogicalKeyboardKey.controlLeft,
    ], LogicalKeyboardKey.digit1);
    expect(hostKeys.map((event) => event.logicalKey), [
      LogicalKeyboardKey.digit1,
      LogicalKeyboardKey.digit1,
    ]);
    hostKeys.clear();
    await chord(
      tester,
      [LogicalKeyboardKey.controlLeft, LogicalKeyboardKey.altLeft],
      LogicalKeyboardKey.digit1,
      character: '1',
    );
    expect(hostKeys.map((event) => event.logicalKey), [
      LogicalKeyboardKey.digit1,
      LogicalKeyboardKey.digit1,
    ]);
    await tester.pumpWidget(const SizedBox());
  });

  testWidgets(
    'function keys and Escape support host fullscreen and cancellation',
    (tester) async {
      var fullscreen = false;
      KeyEventResult fullscreenHandler(KeyEvent event) {
        if (event is KeyDownEvent) {
          if (event.logicalKey == LogicalKeyboardKey.f11) {
            fullscreen = !fullscreen;
          }
          if (event.logicalKey == LogicalKeyboardKey.escape) {
            fullscreen = false;
          }
        }
        return KeyEventResult.ignored;
      }

      FocusManager.instance.addLateKeyEventHandler(fullscreenHandler);
      addTearDown(
        () =>
            FocusManager.instance.removeLateKeyEventHandler(fullscreenHandler),
      );
      await mount(tester);
      await tester.sendKeyEvent(LogicalKeyboardKey.f11, platform: 'linux');
      expect(fullscreen, isTrue);
      await tester.sendKeyEvent(LogicalKeyboardKey.escape, platform: 'linux');
      expect(fullscreen, isFalse);
      await tester.sendKeyEvent(LogicalKeyboardKey.f1, platform: 'linux');
      dispatch(
        const KeyDownEvent(
          physicalKey: PhysicalKeyboardKey.f24,
          logicalKey: LogicalKeyboardKey.f24,
          timeStamp: Duration.zero,
        ),
      );
      dispatch(
        const KeyUpEvent(
          physicalKey: PhysicalKeyboardKey.f24,
          logicalKey: LogicalKeyboardKey.f24,
          timeStamp: Duration.zero,
        ),
      );
      await tester.pump();
      expect(
        hostKeys.whereType<KeyDownEvent>().map((event) => event.logicalKey),
        [
          LogicalKeyboardKey.f11,
          LogicalKeyboardKey.escape,
          LogicalKeyboardKey.f1,
          LogicalKeyboardKey.f24,
        ],
      );
      expect(nativeKeys.where((event) => event['type'] == 0), hasLength(4));
      await tester.pumpWidget(const SizedBox());
    },
  );

  testWidgets(
    'typing, Shift typing, and modifier-only layout changes stay in the page',
    (tester) async {
      await mount(tester);
      await tester.sendKeyEvent(
        LogicalKeyboardKey.keyX,
        platform: 'linux',
        character: 'x',
      );
      await chord(
        tester,
        [LogicalKeyboardKey.shiftLeft],
        LogicalKeyboardKey.keyX,
        character: 'X',
      );
      await chord(tester, [
        LogicalKeyboardKey.altLeft,
      ], LogicalKeyboardKey.shiftLeft);
      for (final key in [
        LogicalKeyboardKey.controlLeft,
        LogicalKeyboardKey.controlRight,
        LogicalKeyboardKey.altLeft,
        LogicalKeyboardKey.altRight,
        LogicalKeyboardKey.metaLeft,
        LogicalKeyboardKey.metaRight,
      ]) {
        await tester.sendKeyEvent(key, platform: 'linux');
      }
      expect(hostKeys, isEmpty);
      expect(nativeKeys, isNotEmpty);
      await tester.pumpWidget(const SizedBox());
    },
  );

  testWidgets(
    'Ctrl and Meta editing chords, including Ctrl+Alt, stay in the page',
    (tester) async {
      await mount(tester);
      for (final modifiers in [
        [LogicalKeyboardKey.controlLeft],
        [LogicalKeyboardKey.metaLeft],
        [LogicalKeyboardKey.controlLeft, LogicalKeyboardKey.shiftLeft],
        [LogicalKeyboardKey.controlLeft, LogicalKeyboardKey.altLeft],
      ]) {
        for (final key in [
          LogicalKeyboardKey.keyA,
          LogicalKeyboardKey.keyC,
          LogicalKeyboardKey.keyV,
          LogicalKeyboardKey.keyX,
          LogicalKeyboardKey.keyY,
          LogicalKeyboardKey.keyZ,
          LogicalKeyboardKey.insert,
        ]) {
          await chord(tester, modifiers, key);
        }
      }
      for (final key in [
        LogicalKeyboardKey.arrowLeft,
        LogicalKeyboardKey.arrowRight,
        LogicalKeyboardKey.arrowUp,
        LogicalKeyboardKey.arrowDown,
        LogicalKeyboardKey.home,
        LogicalKeyboardKey.end,
        LogicalKeyboardKey.backspace,
        LogicalKeyboardKey.delete,
      ]) {
        await chord(tester, [LogicalKeyboardKey.controlLeft], key);
        await chord(tester, [LogicalKeyboardKey.altLeft], key);
      }
      expect(hostKeys, isEmpty);
      expect(nativeKeys, isNotEmpty);
      await tester.pumpWidget(const SizedBox());
    },
  );

  testWidgets(
    'AltGr and Ctrl+Alt composed text do not trigger host shortcuts',
    (tester) async {
      await mount(tester);
      dispatch(
        const KeyDownEvent(
          physicalKey: PhysicalKeyboardKey.altRight,
          logicalKey: LogicalKeyboardKey.altGraph,
          timeStamp: Duration.zero,
        ),
      );
      dispatch(
        const KeyDownEvent(
          physicalKey: PhysicalKeyboardKey.keyQ,
          logicalKey: LogicalKeyboardKey.keyQ,
          character: '@',
          timeStamp: Duration.zero,
        ),
      );
      dispatch(
        const KeyUpEvent(
          physicalKey: PhysicalKeyboardKey.keyQ,
          logicalKey: LogicalKeyboardKey.keyQ,
          timeStamp: Duration.zero,
        ),
      );
      dispatch(
        const KeyUpEvent(
          physicalKey: PhysicalKeyboardKey.altRight,
          logicalKey: LogicalKeyboardKey.altGraph,
          timeStamp: Duration.zero,
        ),
      );
      await chord(
        tester,
        [LogicalKeyboardKey.controlLeft, LogicalKeyboardKey.altRight],
        LogicalKeyboardKey.keyQ,
        character: '@',
      );
      await tester.pump();
      expect(hostKeys, isEmpty);
      expect(
        nativeKeys.where(
          (event) => event['keyCode'] == 64 && event['type'] == 0,
        ),
        hasLength(2),
      );
      await tester.pumpWidget(const SizedBox());
    },
  );

  testWidgets(
    'shortcut repeats and release keep their route after modifier release',
    (tester) async {
      await mount(tester);
      await tester.sendKeyDownEvent(
        LogicalKeyboardKey.controlLeft,
        platform: 'linux',
      );
      await tester.sendKeyDownEvent(
        LogicalKeyboardKey.digit1,
        platform: 'linux',
      );
      await tester.sendKeyUpEvent(
        LogicalKeyboardKey.controlLeft,
        platform: 'linux',
      );
      await tester.sendKeyRepeatEvent(
        LogicalKeyboardKey.digit1,
        platform: 'linux',
      );
      await tester.sendKeyUpEvent(LogicalKeyboardKey.digit1, platform: 'linux');
      expect(hostKeys, hasLength(3));
      expect(hostKeys[0], isA<KeyDownEvent>());
      expect(hostKeys[1], isA<KeyRepeatEvent>());
      expect(hostKeys[2], isA<KeyUpEvent>());
      expect(nativeKeys.map((event) => event['type']), [0, 0, 1, 2, 1]);
      hostKeys.clear();
      await tester.sendKeyEvent(
        LogicalKeyboardKey.digit1,
        platform: 'linux',
        character: '1',
      );
      expect(
        hostKeys,
        isEmpty,
        reason: 'A later plain press must not inherit the old route',
      );
      await tester.pumpWidget(const SizedBox());
    },
  );

  testWidgets(
    'adding a modifier while typing does not leak repeats or release',
    (tester) async {
      await mount(tester);
      await tester.sendKeyDownEvent(
        LogicalKeyboardKey.keyQ,
        platform: 'linux',
        character: 'q',
      );
      await tester.sendKeyDownEvent(
        LogicalKeyboardKey.controlLeft,
        platform: 'linux',
      );
      await tester.sendKeyRepeatEvent(
        LogicalKeyboardKey.keyQ,
        platform: 'linux',
      );
      await tester.sendKeyUpEvent(LogicalKeyboardKey.keyQ, platform: 'linux');
      await tester.sendKeyUpEvent(
        LogicalKeyboardKey.controlLeft,
        platform: 'linux',
      );
      expect(hostKeys, isEmpty);
      await tester.pumpWidget(const SizedBox());
    },
  );
  testWidgets('losing focus discards shortcut routes before a later held key', (
    tester,
  ) async {
    final otherFocus = FocusNode();
    addTearDown(otherFocus.dispose);
    final webFocus = await mount(tester, otherFocus: otherFocus);
    await tester.sendKeyDownEvent(
      LogicalKeyboardKey.controlLeft,
      platform: 'linux',
    );
    await tester.sendKeyDownEvent(LogicalKeyboardKey.digit1, platform: 'linux');
    otherFocus.requestFocus();
    await tester.pump();
    await tester.sendKeyUpEvent(LogicalKeyboardKey.digit1, platform: 'linux');
    await tester.sendKeyUpEvent(
      LogicalKeyboardKey.controlLeft,
      platform: 'linux',
    );
    await tester.sendKeyDownEvent(
      LogicalKeyboardKey.digit1,
      platform: 'linux',
      character: '1',
    );
    webFocus.requestFocus();
    await tester.pump();
    hostKeys.clear();
    await tester.sendKeyRepeatEvent(
      LogicalKeyboardKey.digit1,
      platform: 'linux',
      character: '1',
    );
    await tester.sendKeyUpEvent(LogicalKeyboardKey.digit1, platform: 'linux');
    expect(hostKeys, isEmpty);
    await tester.pumpWidget(const SizedBox());
  });
}
