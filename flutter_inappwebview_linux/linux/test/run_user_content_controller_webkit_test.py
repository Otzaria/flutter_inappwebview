#!/usr/bin/env python3
"""Exercise production user-script ownership against real WPE WebKit."""

import os
from pathlib import Path
import shlex
import subprocess
import tempfile


test = Path(__file__).resolve().parent
linux = test.parent
with tempfile.TemporaryDirectory(prefix="wpe-content-controller-") as directory:
    build = Path(directory)
    (build / "flutter_linux").mkdir()
    (build / "flutter_linux/flutter_linux.h").write_text(
        "#pragma once\n#include <glib.h>\ntypedef struct _FlValue FlValue;\n")
    flags = shlex.split(subprocess.check_output(
        ["pkg-config", "--cflags", "--libs", "wpe-webkit-2.0", "wpe-platform-headless-2.0"],
        text=True, timeout=10))
    executable = build / "user-content-controller-test"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-I", str(build),
                    str(test / "user_content_controller_webkit_test.cc"),
                    str(linux / "in_app_webview/user_content_controller.cc"),
                    str(linux / "types/plugin_script.cc"), "-o", str(executable), *flags],
                   check=True, timeout=90)
    subprocess.run([str(executable)], check=True, timeout=60,
                   env={**os.environ, "LIBGL_ALWAYS_SOFTWARE": "1"})
