import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:flutter_inappwebview_windows/src/in_app_webview/custom_platform_view.dart';
import 'package:flutter_test/flutter_test.dart';

const _textureId = 42;

void main() {
  testWidgets('disposes a view created after its widget was removed', (
    tester,
  ) async {
    final creation = Completer<int>();
    final channels = _ViewChannels(creation: creation.future);

    await tester.pumpWidget(channels.widget);
    await tester.pumpWidget(const SizedBox());
    expect(channels.disposed, isEmpty);

    creation.complete(_textureId);
    await _settleDisposal(tester);

    expect(tester.takeException(), isNull);
    expect(channels.created, isEmpty);
    expect(channels.sizes, isEmpty);
    expect(channels.positions, isEmpty);
    expect(channels.disposed, [_textureId]);
  });

  testWidgets('notifies the host and disposes a created view once', (
    tester,
  ) async {
    final channels = _ViewChannels();

    await tester.pumpWidget(channels.widget);
    await tester.pumpAndSettle();
    expect(channels.created, [_textureId]);
    expect(channels.disposed, isEmpty);

    await tester.pumpWidget(const SizedBox());
    await _settleDisposal(tester);
    expect(channels.disposed, [_textureId]);
  });

  testWidgets('reports creation failure once without disposing a view', (
    tester,
  ) async {
    final creation = Completer<int>();
    final channels = _ViewChannels(creation: creation.future);

    await tester.pumpWidget(channels.widget);
    creation.completeError(PlatformException(code: 'create_failed'));
    await tester.pumpAndSettle();
    expect(
      tester.takeException(),
      isA<PlatformException>().having(
        (error) => error.code,
        'code',
        'create_failed',
      ),
    );

    await tester.pumpWidget(const SizedBox());
    await _settleDisposal(tester);
    expect(tester.takeException(), isNull);
    expect(channels.created, isEmpty);
    expect(channels.disposed, isEmpty);
  });

  testWidgets('reports the new pixel ratio even when layout is unchanged', (
    tester,
  ) async {
    final channels = _ViewChannels();
    addTearDown(tester.view.resetDevicePixelRatio);
    final initialScale = tester.view.devicePixelRatio;
    await tester.pumpWidget(_view());
    await tester.pumpAndSettle();
    channels.expectGeometry(width: 120, scale: initialScale);

    final newScale = initialScale == 2 ? 1.5 : 2.0;
    tester.view.devicePixelRatio = newScale;
    await tester.pumpAndSettle();
    channels.expectGeometry(width: 120, scale: newScale);
  });

  testWidgets('keeps an explicit scale factor across pixel ratio changes', (
    tester,
  ) async {
    final channels = _ViewChannels();
    addTearDown(tester.view.resetDevicePixelRatio);
    tester.view.devicePixelRatio = 1;
    await tester.pumpWidget(_view(scaleFactor: 1.5));
    await tester.pumpAndSettle();
    channels.expectGeometry(width: 120, scale: 1.5);

    tester.view.devicePixelRatio = 2;
    await tester.pumpAndSettle();
    expect(channels.sizes, everyElement(equals([120, 80, 1.5])));
    expect(channels.positions, everyElement(equals([10, 20, 1.5])));

    await tester.pumpWidget(_view(width: 150, scaleFactor: 1.5));
    await tester.pumpAndSettle();
    channels.expectGeometry(width: 150, scale: 1.5);
  });
}

Future<void> _settleDisposal(WidgetTester tester) async {
  await tester.pumpAndSettle();
  // EventChannel subscription cancellation can complete outside the fake clock.
  await tester.runAsync(() => Future<void>.value());
  await tester.pump();
}

Widget _view({double width = 120, double? scaleFactor}) {
  return Align(
    alignment: Alignment.topLeft,
    child: Padding(
      padding: const EdgeInsets.only(left: 10, top: 20),
      child: SizedBox(
        width: width,
        height: 80,
        child: CustomPlatformView(scaleFactor: scaleFactor),
      ),
    ),
  );
}

class _ViewChannels {
  final created = <int>[];
  final disposed = <int>[];
  final sizes = <Object?>[];
  final positions = <Object?>[];

  Widget get widget => CustomPlatformView(onPlatformViewCreated: created.add);

  _ViewChannels({Future<int>? creation}) {
    const manager = MethodChannel(
      'com.pichillilorenzo/flutter_inappwebview_manager',
    );
    const view = 'com.pichillilorenzo/custom_platform_view_$_textureId';
    final messenger =
        TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
    messenger.setMockMethodCallHandler(manager, (call) async {
      switch (call.method) {
        case 'createInAppWebView':
          return creation ?? _textureId;
        case 'dispose':
          disposed.add(call.arguments['id'] as int);
          return null;
        default:
          throw MissingPluginException(call.method);
      }
    });
    messenger.setMockMethodCallHandler(
      const MethodChannel('${view}_events'),
      (call) async => null,
    );
    messenger.setMockMethodCallHandler(const MethodChannel(view), (call) async {
      switch (call.method) {
        case 'setSize':
          sizes.add(call.arguments);
        case 'setPosition':
          positions.add(call.arguments);
      }
      return null;
    });
  }

  void expectGeometry({required double width, required double scale}) {
    expect(sizes, isNotEmpty);
    expect(sizes.last, [width, 80, scale]);
    expect(positions, isNotEmpty);
    expect(positions.last, [10, 20, scale]);
    sizes.clear();
    positions.clear();
  }
}
