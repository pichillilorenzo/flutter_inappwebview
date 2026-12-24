import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/custom_platform_view.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  testWidgets(
    'syncs cursor position before mouse down/up and clears native focus without stealing sibling TextField focus',
    (WidgetTester tester) async {
      const pluginChannel = MethodChannel(
        'com.pichillilorenzo/flutter_inappwebview_manager',
      );
      const viewChannel = MethodChannel(
        'com.pichillilorenzo/custom_platform_view_7',
      );
      const eventChannel = MethodChannel(
        'com.pichillilorenzo/custom_platform_view_7_events',
      );
      const platformUtilChannel = MethodChannel(
        'com.pichillilorenzo/flutter_inappwebview_platformutil',
      );
      final recordedCalls = <MethodCall>[];

      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(pluginChannel, (call) async {
            if (call.method == 'createInAppWebView') {
              return 7;
            }
            return null;
          });
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(viewChannel, (call) async {
            recordedCalls.add(call);
            return null;
          });
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(eventChannel, (call) async => null);
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
          .setMockMethodCallHandler(platformUtilChannel, (call) async => null);

      addTearDown(() {
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
            .setMockMethodCallHandler(pluginChannel, null);
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
            .setMockMethodCallHandler(viewChannel, null);
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
            .setMockMethodCallHandler(eventChannel, null);
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
            .setMockMethodCallHandler(platformUtilChannel, null);
      });

      final textFieldFocus = FocusNode();
      addTearDown(textFieldFocus.dispose);

      await tester.pumpWidget(
        MaterialApp(
          home: Scaffold(
            body: Column(
              children: [
                SizedBox(
                  height: 48,
                  child: TextField(
                    key: const ValueKey<String>('host_text_field'),
                    focusNode: textFieldFocus,
                  ),
                ),
                const Expanded(
                  child: CustomPlatformView(
                    creationParams: <String, Object?>{},
                  ),
                ),
              ],
            ),
          ),
        ),
      );
      await tester.pumpAndSettle();
      recordedCalls.clear();

      // Click directly without prior hover (e.g. touchpad tap or returning from another window).
      final webViewRect = tester.getRect(find.byType(CustomPlatformView));
      final clickPoint = Offset(webViewRect.left + 90, webViewRect.top + 60);
      final gesture = await tester.startGesture(
        clickPoint,
        kind: PointerDeviceKind.mouse,
        buttons: kPrimaryMouseButton,
      );
      await tester.pump();
      await gesture.up();
      await tester.pump();

      final pointerCalls = recordedCalls
          .where(
            (call) =>
                call.method == 'setCursorPos' ||
                call.method == 'setPointerButton',
          )
          .toList(growable: false);
      final downIndex = pointerCalls.indexWhere(
        (call) =>
            call.method == 'setPointerButton' &&
            call.arguments is Map &&
            (call.arguments as Map)['kind'] ==
                InAppWebViewPointerEventKind.down.index,
      );
      final upIndex = pointerCalls.indexWhere(
        (call) =>
            call.method == 'setPointerButton' &&
            call.arguments is Map &&
            (call.arguments as Map)['kind'] ==
                InAppWebViewPointerEventKind.up.index,
      );
      expect(downIndex, greaterThan(0));
      expect(pointerCalls[downIndex - 1].method, 'setCursorPos');
      expect(pointerCalls[downIndex - 1].arguments, <double>[90.0, 60.0]);
      expect(pointerCalls[downIndex].arguments, <String, Object>{
        'kind': InAppWebViewPointerEventKind.down.index,
        'button': PointerButton.primary.index,
      });
      expect(upIndex, greaterThan(downIndex + 1));
      expect(pointerCalls[upIndex - 1].method, 'setCursorPos');
      expect(pointerCalls[upIndex - 1].arguments, <double>[90.0, 60.0]);
      expect(pointerCalls[upIndex].arguments, <String, Object>{
        'kind': InAppWebViewPointerEventKind.up.index,
        'button': PointerButton.primary.index,
      });

      // Moving focus to a sibling Flutter TextField should invoke clearFocus
      // and must not be stolen back by a delayed timer.
      recordedCalls.clear();
      await tester.tap(find.byKey(const ValueKey<String>('host_text_field')));
      await tester.pump();
      expect(textFieldFocus.hasFocus, isTrue);
      expect(recordedCalls.any((call) => call.method == 'clearFocus'), isTrue);

      await tester.pump(const Duration(milliseconds: 100));
      expect(textFieldFocus.hasFocus, isTrue);
    },
  );
}
