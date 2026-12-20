#!/usr/bin/env python3
"""Compile production media suspension methods against a WPE API double."""
import os
from pathlib import Path
import platform
import shlex
import subprocess
import tempfile


test_dir = Path(__file__).resolve().parent
source = (test_dir.parent / "in_app_webview/in_app_webview.cc").read_text()


def extract_method(signature, source=source):
    start = source.index(signature)
    opening = source.index("{", start)
    depth = 1
    for position in range(opening + 1, len(source)):
        if source[position] == "{":
            depth += 1
        elif source[position] == "}":
            depth -= 1
            if depth == 0:
                return source[start:position + 1]
    raise ValueError("Unclosed method: " + signature)


sections = [extract_method(signature) for signature in (
    "void InAppWebView::setAllMediaPlaybackSuspended(",
    "void InAppWebView::requestMediaPlaybackState(",
    "bool InAppWebView::isMuted()",
    "void InAppWebView::setMuted(",
    "void InAppWebView::OnLoadChanged(",
)]

# The script must reach every document, also with the JavaScript bridge off.
prepare = extract_method("void InAppWebView::PrepareAndAddUserScripts()")
media_script = prepare.index("MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT(")
assert media_script < prepare.index("if (!javaScriptBridgeEnabled)"), \
    "the media suspension script must not depend on the JavaScript bridge"
assert "media_suspension_controller_name_, false" in prepare[media_script:media_script + 300], \
    "a shared content manager must not embed a view's state in future scripts"
load_changed = extract_method("void InAppWebView::OnLoadChanged(")
assert "load_event == WEBKIT_LOAD_COMMITTED || load_event == WEBKIT_LOAD_FINISHED" in load_changed
assert load_changed.index("cancelAll()") < load_changed.index("SET_SUSPENDED_JS_SOURCE(")
assert load_changed.index("SET_SUSPENDED_JS_SOURCE(") < load_changed.index("channel_delegate_ == nullptr")
assert "media_suspension_mute_state_.suspended()" in load_changed
assert "replacePluginScript" not in sections[0], "suspension must not rewrite a shared script store"

with tempfile.TemporaryDirectory(prefix="webview-media-suspension-test-") as directory:
    build_dir = Path(directory)
    (build_dir / "media_suspension_under_test.inc").write_text("\n".join(sections))
    flags = shlex.split(os.environ.get("CXXFLAGS", ""))
    if platform.system() == "Darwin":
        sdk = os.environ.get("SDKROOT") or subprocess.check_output(
            ["xcrun", "--show-sdk-path"], text=True).strip()
        flags += ["-isysroot", sdk]
    executable = build_dir / "media_suspension_test"
    subprocess.run([
        os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", *flags, "-I", str(build_dir),
        str(test_dir / "media_suspension_test.cc"), "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)
