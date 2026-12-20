#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_MEDIA_SUSPENSION_MUTE_STATE_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_MEDIA_SUSPENSION_MUTE_STATE_H_

#include <optional>

namespace flutter_inappwebview_plugin {

/**
 * setAllMediaPlaybackSuspended mutes the page while playback is suspended, so
 * audio the JavaScript side cannot reach stays silent. The app's own mute
 * state (setMuted/isMuted) is kept apart from that: while suspended it is only
 * recorded and reported, and it is restored when playback is resumed.
 *
 * Every method returns the mute value WebKit must be set to, or nullopt when
 * WebKit's mute must not change.
 */
class MediaSuspensionMuteState {
 public:
  bool suspended() const { return suspended_; }

  std::optional<bool> setSuspended(bool suspended, bool webkitMuted) {
    if (suspended == suspended_) {
      return std::nullopt;
    }
    suspended_ = suspended;
    if (suspended) {
      requested_muted_ = webkitMuted;
      return true;
    }
    return requested_muted_;
  }

  std::optional<bool> setRequestedMuted(bool muted) {
    if (!suspended_) {
      return muted;
    }
    requested_muted_ = muted;
    return std::nullopt;
  }

  bool reportedMuted(bool webkitMuted) const {
    return suspended_ ? requested_muted_ : webkitMuted;
  }

 private:
  bool suspended_ = false;
  bool requested_muted_ = false;
};

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_MEDIA_SUSPENSION_MUTE_STATE_H_
