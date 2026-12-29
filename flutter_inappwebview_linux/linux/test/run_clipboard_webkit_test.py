#!/usr/bin/env python3
"""Run the production clipboard backend, paste and page scripts on real WPE WebKit.

Needs the WPE SDK, GTK, nlohmann-json and a display (xvfb-run). The backend is built as a shared
library, as in the plugin, and no libWPEBackend-default.so may be installed.
"""
import os
from pathlib import Path
import shlex
import signal
import subprocess
import tempfile

test = Path(__file__).resolve().parent
linux = test.parent


def page_script(name):
    text = (linux / 'plugin_scripts_js' / name).read_text()
    start = text.index('R"JS(')
    return text[start:text.index(')JS"', start) + 4]


with tempfile.TemporaryDirectory(prefix='clipboard-webkit-test-') as directory:
    build = Path(directory)
    (build / 'page_scripts_under_test.inc').write_text(
        'constexpr char kClipboardWriteJs[] = %s;\nconstexpr char kContextMenuProbeJs[] = %s;\n'
        % (page_script('clipboard_write_js.h'), page_script('context_menu_probe_js.h')))
    # user_content_controller.h needs only the name of Flutter's value type.
    (build / 'flutter_linux').mkdir()
    (build / 'flutter_linux/flutter_linux.h').write_text(
        '#pragma once\n#include <glib.h>\ntypedef struct _FlValue FlValue;\n')
    flags = shlex.split(subprocess.check_output(
        ['pkg-config', '--cflags', '--libs', 'wpe-webkit-2.0', 'wpe-platform-2.0',
         'wpe-platform-headless-2.0', 'wpe-1.0', 'gtk+-3.0'], text=True))
    # GCC warns where Clang, the compiler below in CI, does not.
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Werror', '-Wno-deprecated-declarations',
                    '-fsyntax-only', str(linux / 'wpe_clipboard/wpe_clipboard_backend.cc'),
                    *(flag for flag in flags if not flag.startswith(('-l', '-L', '-Wl')))],
                   check=True)
    compiler = [os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Werror',
                '-Wno-deprecated-declarations', '-I', str(build)]
    subprocess.run([*compiler, '-shared', '-fPIC',
                    str(linux / 'wpe_clipboard/wpe_clipboard_backend.cc'),
                    '-o', str(build / 'libclipboard_backend.so'), *flags], check=True)
    executable = build / 'clipboard-webkit-test'
    subprocess.run([*compiler, str(test / 'clipboard_webkit_test.cc'),
                    str(linux / 'in_app_webview/user_content_controller.cc'),
                    str(linux / 'types/plugin_script.cc'), '-o', str(executable),
                    '-L', str(build), '-lclipboard_backend', '-Wl,-rpath,' + str(build), *flags],
                   check=True)
    environment = {**os.environ, 'LIBGL_ALWAYS_SOFTWARE': '1'}
    without = subprocess.run([str(executable), '--without-backend'], env=environment, timeout=60)
    assert without.returncode == -signal.SIGABRT, (
        'Without the backend a copy must abort in libwpe; got %d' % without.returncode)
    subprocess.run([str(executable)], env=environment, check=True, timeout=120)
