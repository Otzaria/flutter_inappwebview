## Unreleased

- Copy and cut on WPEPlatform no longer abort the application: the plugin itself is the libwpe pasteboard backend, backed by the GTK clipboard, whatever the library search path is.
- Choose Ctrl+A/C/V/X/Y/Z by the key's place on layouts whose keys type no ASCII, such as Hebrew. Letters typed with AltGr are left alone.
- Paste into the focused frame. A paste of 8 KB or more with several lines no longer takes time that grows with the square of its lines.
- Open the native editing menu on a right click that the page did not handle on WPEPlatform, and report it through `onCreateContextMenu`. Add `navigator.clipboard.writeText` where the page has no Clipboard API.

- Closing a related view no longer removes the scripts and message handlers of the view it shares a script manager with.

- Make WebView disposal idempotent, stop pending input immediately, and release late creation results without notifying disposed owners.

- Keep the shared console bootstrap neutral for related views and apply policy only to the owning document on load, so parent/popup callbacks and allowlists stay independent across navigation.
- Let application shortcuts, including Alt+X, function keys, and Escape, reach the Flutter host while preserving WebView typing, editing, and AltGr input. Keep shortcut repeats and releases routed consistently with key-down.
- Isolate custom-scheme requests by their owning WebView on shared contexts, cancel pending requests on disposal, preserve response headers and valid empty payloads, and honor fallback character encodings without overriding an explicit MIME charset.
- Filter console before JavaScript string conversion once the document policy arrives and before native Flutter IPC, retain bounded batches through Dart, and synchronize console listeners across rebuilds and keep-alive reuse. Inline native subscriptions stay disabled until a live Dart controller attaches, including delayed keep-alive creation.

## 0.1.0-beta.1

- Resolved current Linux host handles after pending creation and queued rehosts, avoiding destroyed or replaced native windows.

- Attached popups and dialogs to each WebView's Flutter window, including keep-alive reuse, host destruction, and fractional-scale moves between windows.
- Kept FDO focus requests independent of visibility so hidden views remain hidden until explicitly shown.
- Reported native WebView initialization failures with their stage and original diagnostics, and released Dart creation waiters after failures.
- Coalesced surface size reports to one update per frame and kept texture offsets current before pointer input.
- Batched console notifications while preserving message order and immediate warning/error delivery.
- Released oversized fallback pixel buffers in WPEPlatform and WPEBackend-FDO SHM/EGL readback after substantial viewport reductions while reusing capacity for modest resizes.
- Deferred inline DMA-BUF imports to Flutter and coordinated EGL failures with the pixel fallback.
- Released unused CPU frame buffers after 30 seconds hidden on WPEPlatform and FDO, retaining the last frame and native image leases until a replacement arrives.
- Converted fallback pixel frames directly into packed RGBA buffers without an intermediate full-frame copy.
- Coalesced cursor hit testing to one update per animation frame.
- Enforced `disableHorizontalScroll` and `disableVerticalScroll` for wheel and
  trackpad input.
- Initial release.
