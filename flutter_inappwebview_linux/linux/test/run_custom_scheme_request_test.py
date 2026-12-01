#!/usr/bin/env python3
"""Compile actual custom-scheme methods; only external API behavior is doubled."""
import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile


CASES = ['routing-first', 'routing-last', 'headers', 'charset-fallback', 'charset-precedence', 'empty', 'null-response',
         'dart-error', 'disposal', 'absent-owner', 'unregistered-scheme',
         'reentrant-invoke', 'reentrant-finish', 'reentrant-two-pending', 'scheme-validation']
RED = {'routing-first': 'request must reach its own WebView',
       'routing-last': 'request must reach its own WebView',
       'headers': 'response CSP header must survive native delivery',
       'empty': 'empty bytes are a successful response',
       'charset-fallback': 'fallback Content-Type must carry the requested character encoding'}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--baseline-source', type=Path)
    parser.add_argument('--header-under-test', type=Path)
    parser.add_argument('--expect-owner-red', action='store_true')
    args = parser.parse_args()
    assert not (args.baseline_source and args.expect_owner_red)
    assert not args.expect_owner_red or args.header_under_test
    test_dir = Path(__file__).resolve().parent
    source_path = args.baseline_source or test_dir.parent / 'in_app_webview/in_app_webview.cc'
    source = source_path.read_text()
    start = source.index('void InAppWebView::RegisterCustomSchemes()')
    end = source.index('\n}  // namespace flutter_inappwebview_plugin', start)
    with tempfile.TemporaryDirectory(prefix='custom-scheme-test-') as directory:
        build = Path(directory)
        (build / 'wpe').mkdir()
        (build / 'wpe/webkit.h').write_text('// External API doubles are declared by the test.\n')
        (build / 'custom_scheme_methods_under_test.inc').write_text(source[start:end])
        flags = []
        if platform.system() == 'Darwin':
            sdk = os.environ.get('SDKROOT', '/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk')
            if not Path(sdk).is_dir():
                sdk = subprocess.check_output(['xcrun', '--show-sdk-path'], text=True, timeout=10).strip()
            flags += ['-isysroot', sdk]
        if args.header_under_test:
            flags += ['-DCUSTOM_SCHEME_HANDLER_HEADER="' + str(args.header_under_test.resolve()) + '"']
        executable = build / 'custom-scheme-request-test'
        subprocess.run([os.environ.get('CXX', 'c++'), *flags, '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-I', str(build), str(test_dir / 'custom_scheme_request_test.cc'), '-o', str(executable)],
                       check=True, timeout=60)
        cases = [*RED, 'null-response'] if args.baseline_source else CASES
        expected_red = RED if args.baseline_source else {}
        if args.expect_owner_red:
            cases = ['reentrant-two-pending']
            expected_red = {'reentrant-two-pending': 'closed owner must reject reentrant content for every pending request'}
        results = []
        for name in cases:
            result = subprocess.run([str(executable), name], text=True, capture_output=True, timeout=10)
            if name in expected_red:
                assert result.returncode == 1, (name, result.returncode, result.stdout, result.stderr)
                assert result.stderr.strip() == f'FAIL {name}: {expected_red[name]}', result.stderr
                results.append({'name': name, 'result': 'expected-red'})
            else:
                assert result.returncode == 0 and result.stdout.strip() == 'PASS ' + name and not result.stderr, result
                results.append({'name': name, 'result': 'pass'})
        print(json.dumps({'cases': results, 'source': str(source_path),
                          'real_webkit_runtime': False, 'validated': True}))


if __name__ == '__main__':
    main()
