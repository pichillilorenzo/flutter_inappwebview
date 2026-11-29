import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/_static_channel.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/custom_platform_view.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  const channel = MethodChannel('com.pichillilorenzo/custom_platform_view_7');
  const events = EventChannel(
    'com.pichillilorenzo/custom_platform_view_7_events',
  );
  late List<MethodCall> calls;
  late String mode;
  late int creations;

  setUp(() {
    calls = [];
    creations = 0;
    mode = 'hwnd';
    final messenger =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    messenger.setMockMethodCallHandler(IN_APP_WEBVIEW_STATIC_CHANNEL, (
      call,
    ) async {
      if (call.method != 'createInAppWebView') return null;
      creations++;
      return {'id': 7, 'renderMode': mode};
    });
    messenger.setMockMethodCallHandler(channel, (call) async {
      calls.add(call);
      return null;
    });
    messenger.setMockStreamHandler(
      events,
      MockStreamHandler.inline(onListen: (arguments, sink) {}),
    );
  });
  tearDown(() {
    final messenger =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    messenger.setMockMethodCallHandler(IN_APP_WEBVIEW_STATIC_CHANNEL, null);
    messenger.setMockMethodCallHandler(channel, null);
    messenger.setMockStreamHandler(events, null);
  });

  Widget host(double scale) => MaterialApp(
    home: Align(
      alignment: Alignment.topLeft,
      child: Transform.scale(
        scale: scale,
        alignment: Alignment.topLeft,
        child: const Padding(
          padding: EdgeInsets.only(left: 30, top: 20),
          child: SizedBox(width: 300, height: 200, child: CustomPlatformView()),
        ),
      ),
    ),
  );

  Rect painted(WidgetTester tester) {
    final box = tester.renderObject<RenderBox>(find.byType(CustomPlatformView));
    return MatrixUtils.transformRect(
      box.getTransformTo(null),
      Offset.zero & box.size,
    );
  }

  Future<void> frame(WidgetTester tester) async {
    await tester.pump();
    await tester.pump();
    await tester.pump();
  }

  void verifyGeometry(WidgetTester tester, double scale, double dpi) {
    final bounds = painted(tester);
    final size =
        calls.lastWhere((c) => c.method == 'setSize').arguments as List;
    final position =
        calls.lastWhere((c) => c.method == 'setPosition').arguments as List;
    expect(
      (size[0] as num) * (size[2] as num),
      closeTo(bounds.width * dpi, .001),
    );
    expect(
      (size[1] as num) * (size[2] as num),
      closeTo(bounds.height * dpi, .001),
    );
    expect(
      size[2],
      closeTo(dpi * scale, .001),
      reason: 'content rasterization includes paint scale',
    );
    expect(
      (position[0] as num) * (position[2] as num),
      closeTo(bounds.left * dpi, .001),
    );
    expect(
      (position[1] as num) * (position[2] as num),
      closeTo(bounds.top * dpi, .001),
    );
    expect(
      position[2],
      dpi,
      reason: 'window coordinates have already been transformed',
    );
  }

  Future<void> verifyPointer(WidgetTester tester, double scale) async {
    final start = painted(tester).topLeft;
    final mouse = await tester.createGesture(kind: PointerDeviceKind.mouse);
    await mouse.addPointer(location: start + Offset(10 * scale, 10 * scale));
    for (final local in [const Offset(40, 30), const Offset(299, 199)]) {
      await mouse.moveTo(start + local * scale);
      // The existing channel coalesces pointer moves in an 8 ms interval.
      await tester.pump(const Duration(milliseconds: 10));
      await frame(tester);
      final cursor =
          calls.lastWhere((c) => c.method == 'setCursorPos').arguments as List;
      expect(cursor[0], closeTo(local.dx, .001));
      expect(cursor[1], closeTo(local.dy, .001));
    }
    await mouse.removePointer();
  }

  for (final backend in ['hwnd', 'composition']) {
    for (final dpi in [1.0, 2.0]) {
      for (final scale in [.75, 1.25, 1.5]) {
        testWidgets(
          '$backend: scale $scale / DPI $dpi maps surface and native position',
          (tester) async {
            mode = backend;
            tester.view.devicePixelRatio = dpi;
            tester.view.physicalSize = const Size(1000, 800) * dpi;
            addTearDown(tester.view.reset);
            await tester.pumpWidget(host(scale));
            await frame(tester);
            verifyGeometry(tester, scale, dpi);
            if (backend == 'composition') {
              await verifyPointer(tester, scale);
            }
            await tester.pumpWidget(const SizedBox.shrink());
            await tester.pump();
          },
        );
      }
    }

    testWidgets(
      '$backend: paint-only scale updates without recreating or relaying out the WebView',
      (tester) async {
        mode = backend;
        tester.view.devicePixelRatio = 2;
        tester.view.physicalSize = const Size(2000, 1600);
        addTearDown(tester.view.reset);
        final scale = ValueNotifier(1.0);
        addTearDown(scale.dispose);
        await tester.pumpWidget(
          ValueListenableBuilder<double>(
            valueListenable: scale,
            builder: (context, value, _) => host(value),
          ),
        );
        await frame(tester);
        final state = tester.state(find.byType(CustomPlatformView));
        for (final value in [1.5, 1.25, 1.0]) {
          calls.clear();
          scale.value = value;
          await frame(tester);
          verifyGeometry(tester, value, 2);
          if (backend == 'composition') {
            await verifyPointer(tester, value);
          }
          expect(tester.state(find.byType(CustomPlatformView)), same(state));
          expect(creations, 1);
        }
        await tester.pumpWidget(const SizedBox.shrink());
        await tester.pump();
      },
    );
  }
}
