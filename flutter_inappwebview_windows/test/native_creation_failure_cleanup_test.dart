import 'dart:io';

import 'package:flutter_test/flutter_test.dart';

String _readNativeSource(String path) =>
    File(path).readAsStringSync().replaceAll('\r\n', '\n');

void main() {
  test('visible webview creation failure destroys its host window', () {
    final source = _readNativeSource(
      'windows/in_app_webview/in_app_webview_manager.cpp',
    );
    final ownership = source.substring(
      source.indexOf('const auto creation = std::make_shared<PendingCreation>'),
      source.indexOf('creation->result = std::move(result_);'),
    );
    expect(ownership, contains('pendingWebViewHosts_.erase(host);'));
    expect(ownership, contains('DestroyWindow(host);'));
    final failure = source.substring(
      source.indexOf('const auto fail ='),
      source.indexOf('const auto createHost ='),
    );
    expect(failure, contains('pendingCreations_.erase(creation);'));
    expect(failure, contains('creation->host.complete();'));
    expect(failure, contains('reply->Error("0", message);'));
    expect(
      failure.indexOf('creation->host.complete();'),
      lessThan(failure.indexOf('reply->Error("0", message);')),
    );
    expect(
      source,
      contains(
        'inAppWebView.reset();\n'
        '              fail("Cannot create the InAppWebView instance ("',
      ),
    );
    expect(
      source,
      contains(
        'const std::string stage = failureStage->empty() ? "" : '
        '" (" + *failureStage + ")";\n'
        '          fail("Cannot create the InAppWebView instance" '
        '+ stage + "! HRESULT " + getHRErrorString(errorCode));',
      ),
    );
  });

  test('headless webview creation failure destroys its host window', () {
    final source = _readNativeSource(
      'windows/headless_in_app_webview/headless_in_app_webview_manager.cpp',
    );

    expect(
      source,
      contains(
        'DestroyWindow(hwnd);\n'
        '          const std::string stage = failureStage->empty() ? "" : '
        '" (" + *failureStage + ")";\n'
        '          result_->Error("0", "Cannot create the HeadlessInAppWebView instance" '
        '+ stage + "! HRESULT " + getHRErrorString(errorCode));',
      ),
    );
  });

  test('a webview without CoreWebView2 is returned as a creation error', () {
    final source = _readNativeSource(
      'windows/in_app_webview/in_app_webview_manager.cpp',
    );

    expect(
      source,
      contains(
        'if (!inAppWebView->webView) {\n'
        '            inAppWebView.reset();\n'
        '            fail("Cannot create the InAppWebView surface!");\n'
        '            return;',
      ),
    );
  });
}
