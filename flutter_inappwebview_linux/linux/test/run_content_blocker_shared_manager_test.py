#!/usr/bin/env python3
"""Compile the production ContentBlockerHandler against a fake WebKit filter API.

Related (popup) views share one WebKitUserContentManager; the fake keeps one
filter per identifier in each manager, as WebKit does.
"""
import argparse
import os
from pathlib import Path
import platform
import subprocess
import tempfile


test_dir = Path(__file__).resolve().parent
blocker_dir = test_dir.parent / "content_blocker"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--source-dir", type=Path, default=blocker_dir)
args = parser.parse_args()
source = (args.source_dir / "content_blocker_handler.cc").read_text()
header = (args.source_dir / "content_blocker_handler.h").read_text()

# The test supplies the JSON conversion, so that nlohmann/json is not needed.
body = source[source.index("namespace flutter_inappwebview_plugin {"):]
convert_start = body.index("std::string ContentBlockerHandler::convertToJsonString(")
convert_end = body.index("void ContentBlockerHandler::loadOrCompile(", convert_start)
body = body[:convert_start] + body[convert_end:]

with tempfile.TemporaryDirectory(prefix="content-blocker-test-") as directory:
    build_dir = Path(directory)
    for name, contents in [
        ("content_blocker_handler_under_test.h", header),
        ("content_blocker_handler_under_test.inc", body),
        ("flutter_linux/flutter_linux.h", "// Declared by the test.\n"),
        ("wpe/webkit.h", "// Declared by the test.\n"),
    ]:
        (build_dir / name).parent.mkdir(exist_ok=True)
        (build_dir / name).write_text(contents)
    flags = []
    if platform.system() == "Darwin":
        sdk = os.environ.get("SDKROOT", "/Library/Developer/CommandLineTools/SDKs/MacOSX26.5.sdk")
        if not Path(sdk).is_dir():
            sdk = subprocess.check_output(["xcrun", "--show-sdk-path"], text=True).strip()
        flags += ["-isysroot", sdk]
    executable = build_dir / "content_blocker_shared_manager_test"
    subprocess.run([
        os.environ.get("CXX", "c++"), *flags, "-std=c++17", "-g",
        "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I", str(build_dir), str(test_dir / "content_blocker_shared_manager_test.cc"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)
print("Content blocker shared manager tests passed")
