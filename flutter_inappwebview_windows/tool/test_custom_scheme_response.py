#!/usr/bin/env python3
"""Execute production WebView2 response assembly against narrow COM/stream doubles."""
import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile

from test_hidden_texture_trim import definition

CASES = ['utf8', 'no-encoding', 'existing-charset', 'explicit-type', 'gzip',
         'binary', 'empty', 'missing-type', 'invalid-encoding',
         'quoted-encoding', 'quoted-parameter', 'charset-after-quote', 'creation-failure']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true')
    parser.add_argument('--baseline-source', type=Path)
    args = parser.parse_args()
    native = Path(__file__).resolve().parents[1] / 'windows'
    source = args.baseline_source or native / 'types/custom_scheme_response.cpp'
    body = definition(source.read_text(), 'wil::com_ptr<ICoreWebView2WebResourceResponse> CustomSchemeResponse::toWebView2Response(')
    translation = '\n'.join(['#include "custom_scheme_response_test_support.h"',
                             'namespace flutter_inappwebview_plugin {', body, '}',
                             (native / 'test/custom_scheme_response_test_main.cpp').read_text()])
    with tempfile.TemporaryDirectory(prefix='webview-custom-response-') as directory:
        path = Path(directory)
        cpp = path / 'response.cpp'
        cpp.write_text(translation)
        binary = path / 'response'
        flags = []
        if platform.system() == 'Darwin':
            flags += ['-isysroot', os.environ.get('SDKROOT', '/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk')]
        if args.sanitize:
            flags += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
        subprocess.run([os.environ.get('CXX', 'c++'), *flags, '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-I', str(native / 'test'), str(cpp), '-o', str(binary)], check=True, timeout=60)
        cases = ['utf8', 'binary', 'creation-failure'] if args.baseline_source else CASES
        results = []
        for name in cases:
            run = subprocess.run([str(binary), name], text=True, capture_output=True, timeout=10)
            if args.baseline_source and name == 'utf8':
                assert run.returncode == 1 and run.stderr.strip() == 'FAIL utf8: Content-Type mismatch', run
                results.append({'case': name, 'expected_red': True})
            else:
                assert run.returncode == 0 and run.stdout.strip() == 'PASS ' + name and not run.stderr, run
                results.append({'case': name, 'passed': True})
        print(json.dumps({'source': str(source), 'cases': results, 'real_webview2': False}))


if __name__ == '__main__':
    main()
