#!/usr/bin/env python3
"""Test the WPE clipboard loader and native editing against the selected SDK."""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--system-clipboard", action="store_true", help="require the patched WPE SDK")
args = parser.parse_args()
test = Path(__file__).resolve().parent
backend = test.parent / "wpe_clipboard/wpe_clipboard.cc"
flags = shlex.split(subprocess.check_output(
    ["pkg-config", "--cflags", "--libs", "wpe-webkit-2.0", "wpe-platform-headless-2.0", "gtk+-3.0"],
    text=True, timeout=10))
with tempfile.TemporaryDirectory(prefix="wpe-clipboard-") as directory:
    build = Path(directory)
    compiler = [os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror"]
    library = build / "libclipboard_test.so"
    subprocess.run([*compiler, "-DHAVE_WPE_PLATFORM=1", "-shared", "-fPIC", str(backend),
                    "-o", str(library), *flags, "-ldl"], check=True, timeout=60)
    executable = build / "clipboard-test"
    subprocess.run([*compiler, str(test / "wpe_clipboard_webkit_test.cc"), "-o", str(executable),
                    str(library), "-Wl,-rpath," + str(build), *flags], check=True, timeout=60)
    subprocess.run([str(executable), *(["--system-clipboard"] if args.system_clipboard else [])],
                   check=True, timeout=60, env={**os.environ, "LIBGL_ALWAYS_SOFTWARE": "1"})
