#!/usr/bin/env python3
"""Exercise the production GTK bridge with real GTK and both WPE WebKit APIs."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--prove-regression', action='store_true')
    args = parser.parse_args()
    test = Path(__file__).resolve().parent
    bridge = test.parent / 'in_app_webview/gtk_input_method_context.cc'
    environment = os.environ.copy()
    environment['G_DEBUG'] = 'fatal-criticals'
    environment['LIBGL_ALWAYS_SOFTWARE'] = '1'
    with tempfile.TemporaryDirectory(prefix='gtk-wpe-input-test-') as directory:
        conversion = Path(directory) / 'deletion'
        glib_flags = shlex.split(subprocess.check_output(
            ['pkg-config', '--cflags', '--libs', 'glib-2.0'], text=True))
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall',
                        '-Wextra', '-Werror', str(test / 'input_method_deletion_test.cc'),
                        *glib_flags, '-o', str(conversion)], check=True)
        subprocess.run([str(conversion)], check=True)
        for define, backend in [('HAVE_WPE_PLATFORM', 'wpe-platform-2.0'),
                                ('HAVE_WPE_BACKEND_LEGACY', 'wpebackend-fdo-1.0')]:
            modules = ['gtk+-3.0', 'wpe-webkit-2.0', backend]
            flags = shlex.split(subprocess.check_output(
                ['pkg-config', '--cflags', '--libs', *modules], text=True))
            executable = Path(directory) / define.lower()
            subprocess.run([
                os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-D' + define + '=1', *shlex.split(os.environ.get('CXXFLAGS', '')),
                str(bridge), str(test / 'gtk_input_method_context_test.cc'),
                *flags, *shlex.split(os.environ.get('LDFLAGS', '')),
                '-o', str(executable),
            ], check=True)
            if args.prove_regression:
                result = subprocess.run([str(executable), '--without-bridge'],
                                        env=environment, capture_output=True, text=True, timeout=90)
                assert result.returncode == 1 and 'Real DOM lost keyless IM commit' in result.stderr, (
                    'The unconnected WebView must reproduce the reported failure', result)
                print(define + ': confirmed regression without the bridge', flush=True)
            subprocess.run([str(executable)], env=environment, check=True, timeout=90)
            print(define + ': real GTK/WebKit input tests passed', flush=True)


if __name__ == '__main__':
    main()
