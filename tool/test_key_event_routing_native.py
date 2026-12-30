#!/usr/bin/env python3
"""Check key routing of a macOS web view hosted by Flutter.

On macOS this compiles the production router together with the production
InAppWebView overrides, then drives a real WKWebView with native key events.
--source-checks-only also works on non-Apple hosts; it does not execute Swift.
"""

import argparse
from pathlib import Path
import subprocess
import sys
import tempfile

from swift_source import extract_swift_block

ROOT = Path(__file__).resolve().parents[1]
SOURCES = (ROOT / "flutter_inappwebview_macos/macos/flutter_inappwebview_macos/Sources/"
           "flutter_inappwebview_macos/InAppWebView")
ROUTER = SOURCES / "HostedKeyEventRouter.swift"
PROBE = ROOT / "tool/key_event_routing_probe/macos.swift"

GLUE_SIGNATURES = [
    "override public func keyDown(with event: NSEvent)",
    "override public func performKeyEquivalent(with event: NSEvent) -> Bool",
]

web_view = (SOURCES / "InAppWebView.swift").read_text(encoding="utf-8")
glue = [extract_swift_block(web_view, signature) for signature in GLUE_SIGNATURES]

assert "private let keyEventRouter = HostedKeyEventRouter()" in web_view
assert glue[0].index("willHandleKeyDown") < glue[0].index("super.keyDown(with: event)")
assert "window?.firstResponder === self" in glue[1], "only the focused web view takes keys"

parser = argparse.ArgumentParser()
parser.add_argument("--source-checks-only", action="store_true")
args = parser.parse_args()
if args.source_checks_only:
    print("Key event routing wiring checks passed (no Swift execution)")
    raise SystemExit(0)

with tempfile.TemporaryDirectory() as directory:
    directory = Path(directory)
    probe = directory / "probe.swift"
    probe.write_text(PROBE.read_text(encoding="utf-8").replace("__GLUE__", "\n\n".join(glue)),
                     encoding="utf-8")
    binary = directory / "probe"
    subprocess.run(["xcrun", "swiftc", "-swift-version", "5", "-parse-as-library",
                    str(ROUTER), str(probe), "-o", str(binary)], check=True)
    result = subprocess.run([str(binary)], timeout=300)
    sys.exit(result.returncode)
