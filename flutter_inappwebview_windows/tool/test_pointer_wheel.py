#!/usr/bin/env python3
"""Exercise production wheel forwarding with WebView2 doubles on any host."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from test_hidden_texture_trim import definition


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--sanitize', action='store_true')
    args = parser.parse_args()
    native = Path(__file__).resolve().parents[1] / 'windows'
    source = (native / 'in_app_webview/in_app_webview.cpp').read_text()
    methods = [definition(source, signature) for signature in (
        'void InAppWebView::sendScroll(',
        'void InAppWebView::setScrollDelta(',
    )]
    translation = '\n'.join([
        '#include "pointer_wheel_test_support.h"',
        'namespace flutter_inappwebview_plugin {', *methods, '}',
        (native / 'test/pointer_wheel_test_main.cpp').read_text(),
    ])
    with tempfile.TemporaryDirectory(prefix='webview-wheel-') as temp:
        path = Path(temp)
        cpp = path / 'wheel.cpp'
        cpp.write_text(translation)
        binary = path / 'wheel'
        command = [os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall',
                   '-Wextra', '-Werror', f'-I{native / "test"}', str(cpp),
                   '-o', str(binary)]
        if args.sanitize:
            command[1:1] = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
        subprocess.run(command, check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
