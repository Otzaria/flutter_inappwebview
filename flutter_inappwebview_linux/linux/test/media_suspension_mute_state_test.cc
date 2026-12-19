// setAllMediaPlaybackSuspended mutes the page; the app's own mute state must
// survive it untouched.
#include <cassert>
#include <cstdio>
#include <optional>

#include "../in_app_webview/media_suspension_mute_state.h"

using flutter_inappwebview_plugin::MediaSuspensionMuteState;

int main() {
  {
    // Unmuted page: muted while suspended, unmuted on resume.
    MediaSuspensionMuteState state;
    assert(!state.suspended());
    assert(state.setSuspended(true, false) == std::optional<bool>(true));
    assert(state.suspended());
    assert(!state.reportedMuted(true));
    assert(state.setSuspended(false, true) == std::optional<bool>(false));
    assert(!state.suspended());
  }
  {
    // A page the app muted stays muted after resume.
    MediaSuspensionMuteState state;
    assert(state.setSuspended(true, true) == std::optional<bool>(true));
    assert(state.reportedMuted(true));
    assert(state.setSuspended(false, true) == std::optional<bool>(true));
  }
  {
    // Repeated calls change nothing.
    MediaSuspensionMuteState state;
    assert(state.setSuspended(false, false) == std::nullopt);
    assert(state.setSuspended(true, false).has_value());
    assert(state.setSuspended(true, true) == std::nullopt);
    assert(!state.reportedMuted(true));
  }
  {
    // setMuted while suspended is recorded and applied on resume.
    MediaSuspensionMuteState state;
    assert(state.setSuspended(true, false).has_value());
    assert(state.setRequestedMuted(true) == std::nullopt);
    assert(state.reportedMuted(true));
    assert(state.setSuspended(false, true) == std::optional<bool>(true));

    assert(state.setSuspended(true, true).has_value());
    assert(state.setRequestedMuted(false) == std::nullopt);
    assert(!state.reportedMuted(true));
    assert(state.setSuspended(false, true) == std::optional<bool>(false));
  }
  {
    // Not suspended: setMuted/isMuted are WebKit's own.
    MediaSuspensionMuteState state;
    assert(state.setRequestedMuted(true) == std::optional<bool>(true));
    assert(state.setRequestedMuted(false) == std::optional<bool>(false));
    assert(state.reportedMuted(true));
    assert(!state.reportedMuted(false));
  }
  std::puts("media_suspension_mute_state_test: ok");
  return 0;
}
