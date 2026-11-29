#!/usr/bin/env python3
"""Exercise unchanged production viewport methods with WebView2/Win32 doubles."""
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
    package = Path(__file__).resolve().parents[1]
    native = package / 'windows'
    source = (native / 'in_app_webview/in_app_webview.cpp').read_text()
    methods = [definition(source, signature) for signature in (
        'void InAppWebView::setSurfaceSize(',
        'void InAppWebView::setPosition(',
        'void InAppWebView::setCursorPos(',
    )]
    translation = '\n'.join([
        '#include "viewport_scale_test_support.h"',
        'namespace flutter_inappwebview_plugin {', *methods, '}',
        (native / 'test/viewport_scale_test_main.cpp').read_text(),
    ])
    with tempfile.TemporaryDirectory(prefix='webview-scale-') as temp:
        path = Path(temp)
        cpp = path / 'viewport.cpp'
        cpp.write_text(translation)
        binary = path / 'viewport'
        command = [os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall',
                   '-Wextra', '-Werror', f'-I{native / "test"}', str(cpp),
                   '-o', str(binary)]
        if args.sanitize:
            command[1:1] = ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
        subprocess.run(command, check=True)
        subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    main()
