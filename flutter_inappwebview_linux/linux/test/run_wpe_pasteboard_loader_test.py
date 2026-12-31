#!/usr/bin/env python3
"""Check the pinned WPEPlatform runtime works without a legacy libwpe backend."""

import os
from pathlib import Path
import resource
import shlex
import signal
import subprocess
import tempfile


test = Path(__file__).resolve().parent
backend = test.parent / "wpe_clipboard/wpe_clipboard.cc"
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
flags = shlex.split(subprocess.check_output(
    ["pkg-config", "--cflags", "--libs", "wpe-webkit-2.0", "wpe-1.0", "gtk+-3.0"],
    text=True, timeout=10))
with tempfile.TemporaryDirectory(prefix="wpe-pasteboard-loader-") as directory:
    build = Path(directory)
    source = build / "probe.cc"
    source.write_text(r'''
#include <cstring>
#include <wpe/wpe.h>
#include "wpe_clipboard.h"

int main(int argc, char**) {
  if (argc == 1) flutter_inappwebview_plugin::InstallWpeClipboard();
  auto* pasteboard = wpe_pasteboard_get_singleton();
  const char text[] = "test";
  const char mime[] = "text/plain;charset=utf-8";
  wpe_pasteboard_string_pair pair{};
  wpe_pasteboard_string_initialize(&pair.type, mime, sizeof(mime) - 1);
  wpe_pasteboard_string_initialize(&pair.string, text, sizeof(text) - 1);
  wpe_pasteboard_string_map item{&pair, 1};
  wpe_pasteboard_write(pasteboard, &item);
  wpe_pasteboard_string result{};
  wpe_pasteboard_get_string(pasteboard, mime, &result);
  const bool matches = result.length == sizeof(text) - 1 &&
                       std::memcmp(text, result.data, result.length) == 0;
  wpe_pasteboard_string_free(&result);
  wpe_pasteboard_string_free(&pair.string);
  wpe_pasteboard_string_free(&pair.type);
  return matches ? 0 : 1;
}
''')
    compiler = [os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror"]
    library = build / "libwpe_clipboard_test.so"
    subprocess.run([*compiler, "-DHAVE_WPE_PLATFORM=1", "-shared", "-fPIC", str(backend),
                    "-o", str(library), *flags, "-ldl"], check=True, timeout=60)
    executable = build / "probe"
    subprocess.run([*compiler, "-I", str(backend.parent), str(source), str(library),
                    "-Wl,-rpath," + str(build), "-o", str(executable), *flags], check=True, timeout=60)
    missing = subprocess.run([str(executable), "--no-loader"], cwd=build, capture_output=True, timeout=20)
    assert missing.returncode == -signal.SIGABRT, (
        f"Expected libwpe to abort without a backend, got {missing.returncode}: {missing.stderr!r}")
    subprocess.run([str(executable)], check=True, timeout=20)
    print("WPE pasteboard works without the default backend")
