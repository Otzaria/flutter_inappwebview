# Linux media playback suspension

The production installer is the raw JavaScript string in
`plugin_scripts_js/media_playback_suspension_js.h`. Tests extract that string;
there is no separately maintained copy of the implementation.

## Invariants

- Constructor proxies register every realtime AudioContext, preserve native
  prototypes/options/aliases/subclass construction, and leave OfflineAudioContext
  alone. Factory methods and `destination` are no longer wrapped.
- Native resume/suspend are asynchronous. State listeners and weak completion
  callbacks enforce suspension even when a resume was already in flight. Each
  context has at most one controller-issued suspend in flight at a time.
- Per-object state and deferred Promise waiters live in WeakMaps. Only WeakRefs
  are enumerable; holding media for later restoration never gives the controller
  a strong reference to the element, context or shadow root.
- Only playback held by the controller is restored. Page suspend/close and media
  pause/load/source replacement cancel deferred operations with AbortError.
- Play events are observed on media elements and on open/closed shadow roots.
  Mutation observation runs only while suspended, handles added subtrees, and
  also observes source changes on held detached elements. There is no periodic
  timer. Declarative open shadow roots are discovered on suspension.
- The top frame sends state changes directly to all descendants, including
  cross-origin frames. New child documents request the current state. Media
  queries use per-request replies, not a cache of previously loaded frames;
  scriptless/unresponsive frames time out after 500 ms. The native async
  JavaScript API awaits the result and handles cancellation/invalid results.
- Related popup views share a content manager, so bootstrap scripts are neutral
  and idempotent. State changes never rewrite the shared script store. Native
  load COMMITTED/FINISHED callbacks apply each view's own state; child frames
  synchronize with their own top window. Native mute persists across navigation.
  A one-shot ready event handles COMMITTED preceding bootstrap installation,
  without polling or waiting for subresources to finish loading.

## Portable tests

```sh
node flutter_inappwebview_linux/linux/test/media_playback_suspension_js_test.js
python3 flutter_inappwebview_linux/linux/test/run_media_suspension_test.py
c++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
  flutter_inappwebview_linux/linux/test/media_suspension_mute_state_test.cc \
  -o /tmp/media-suspension-mute-test
/tmp/media-suspension-mute-test
```

The Python runner extracts the actual native media/mute methods and actual
navigation callbacks, compiles them
against WebKit API doubles with warnings as errors and ASan/UBSan, and exercises
state changes, error results and independent view states without rewriting shared
scripts. It requires
the same nlohmann/json headers used by production (`nlohmann-json3-dev` on Debian
and Ubuntu; use `CXXFLAGS=-I/path/to/include` for a custom include directory).

## Real browsers

```sh
cd flutter_inappwebview_linux/linux/test/media_suspension_browser
npm ci
npx playwright install --with-deps chromium webkit
npm test
BROWSER=webkit npm test
```

`BROWSER_EXECUTABLE_PATH` optionally selects an existing browser executable.
Fixtures use two local HTTP origins and generated silent WAV data. Tests cover
asynchronous Web Audio, frozen audio time, constructor compatibility, cancellation,
autoplay in open/closed/declarative shadows, nested cross-origin frames, stale
initial state in new frames, missing controllers and concurrent queries.
Chromium additionally runs a real garbage collection check using `--expose-gc`;
WebKit runs the deterministic weak-reference check in the portable suite.
Both browser engines run in the media-suspension workflow on Linux.

These tests are not a full Flutter plugin build or a PipeWire integration test.
Before release, run the app with WPE WebKit on Linux and verify that hiding a
plugin closes its audio stream and stops background processing, and that showing
it restores only the audio the controller held. Check a Web Audio graph in a
cross-origin iframe too. Native mute is a fallback for uninstrumented documents;
mute alone does not establish that audio processing stopped.
