// Production setAllMediaPlaybackSuspended/isMuted/setMuted/requestMediaPlaybackState
// (extracted by run_media_suspension_test.py) against a WPE API double.
#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// === WPE WebKit double ===
using gboolean = int;
#define TRUE 1
#define FALSE 0
struct WebKitWebView {
  bool muted = false;
  bool playingAudio = false;
};
static gboolean webkit_web_view_get_is_muted(WebKitWebView* view) { return view->muted; }
static void webkit_web_view_set_is_muted(WebKitWebView* view, gboolean muted) {
  view->muted = muted == TRUE;
}
static gboolean webkit_web_view_is_playing_audio(WebKitWebView* view) {
  return view->playingAudio;
}

// === PluginScript double (the real one needs flutter_linux) ===
#define FLUTTER_INAPPWEBVIEW_PLUGIN_PLUGIN_SCRIPT_H_
namespace flutter_inappwebview_plugin {
enum class UserScriptInjectionTime { atDocumentStart = 0, atDocumentEnd = 1 };
struct PluginScript {
  std::string groupName;
  std::string source;
  UserScriptInjectionTime injectionTime;
  bool forMainFrameOnly;
  PluginScript(const std::string& groupName, const std::string& source,
               UserScriptInjectionTime injectionTime, bool forMainFrameOnly,
               const std::optional<std::vector<std::string>>&, std::nullptr_t, bool,
               const std::vector<std::string>&)
      : groupName(groupName),
        source(source),
        injectionTime(injectionTime),
        forMainFrameOnly(forMainFrameOnly) {}
};
}  // namespace flutter_inappwebview_plugin

#include "../in_app_webview/media_suspension_mute_state.h"
#include "../plugin_scripts_js/media_playback_suspension_js.h"

namespace flutter_inappwebview_plugin {

struct UserContentController {
  std::vector<std::unique_ptr<PluginScript>> replaced;
  void replacePluginScript(std::unique_ptr<PluginScript> script) {
    replaced.push_back(std::move(script));
  }
};

class InAppWebView {
 public:
  void setAllMediaPlaybackSuspended(bool suspended);
  bool isMuted() const;
  void setMuted(bool muted);
  void requestMediaPlaybackState(std::function<void(int)> callback);

  void evaluateJavascript(const std::string& source, const std::optional<std::string>& worldName,
                          std::function<void(const std::optional<std::string>&)> callback) {
    assert(!worldName.has_value());
    evaluated.push_back(source);
    if (callback) callback(evaluateResult);
  }

  WebKitWebView view;
  WebKitWebView* webview_ = &view;
  UserContentController controller;
  UserContentController* user_content_controller_ = &controller;
  std::string media_suspension_controller_name_ = "_flutter_inappwebview_media_test";
  MediaSuspensionMuteState media_suspension_mute_state_;
  std::vector<std::string> evaluated;
  std::optional<std::string> evaluateResult;
};

#include "media_suspension_under_test.inc"

}  // namespace flutter_inappwebview_plugin

using namespace flutter_inappwebview_plugin;

static bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

static int playbackState(InAppWebView& webView, std::optional<std::string> jsResult) {
  webView.evaluateResult = std::move(jsResult);
  int state = -1;
  webView.requestMediaPlaybackState([&state](int value) { state = value; });
  return state;
}

int main() {
  InAppWebView webView;
  const std::string name = webView.media_suspension_controller_name_;

  // Not suspended: WebKit's own state.
  webView.view.playingAudio = true;
  assert(playbackState(webView, std::nullopt) == 3);  // PLAYING
  webView.view.playingAudio = false;
  assert(playbackState(webView, std::string("1")) == 1);  // PAUSED
  assert(playbackState(webView, std::string("0")) == 0);  // NONE

  // Suspend: the page is muted, new documents start suspended, current ones are told.
  webView.evaluated.clear();
  webView.setAllMediaPlaybackSuspended(true);
  assert(webView.view.muted);
  assert(!webView.isMuted());
  assert(webView.controller.replaced.size() == 1);
  const PluginScript& script = *webView.controller.replaced.back();
  assert(script.groupName ==
         MediaPlaybackSuspensionJS::MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT_GROUP_NAME);
  assert(script.injectionTime == UserScriptInjectionTime::atDocumentStart);
  assert(!script.forMainFrameOnly);
  assert(contains(script.source, "('" + name + "', true);"));
  assert(webView.evaluated.size() == 1);
  assert(contains(webView.evaluated[0], "window['" + name + "']"));
  assert(contains(webView.evaluated[0], "setSuspended(true)"));

  // Repeated call: re-applied to current documents, script and mute unchanged.
  webView.setAllMediaPlaybackSuspended(true);
  assert(webView.controller.replaced.size() == 1);
  assert(webView.evaluated.size() == 2);
  assert(webView.view.muted);

  // While suspended: the app's mute requests are kept apart; media is SUSPENDED.
  webView.setMuted(true);
  assert(webView.isMuted());
  webView.setMuted(false);
  assert(webView.view.muted);
  assert(!webView.isMuted());
  webView.setMuted(true);
  webView.view.playingAudio = true;  // a muted page may still report audio
  assert(playbackState(webView, std::string("1")) == 2);  // SUSPENDED
  assert(playbackState(webView, std::string("0")) == 0);  // NONE
  assert(contains(webView.evaluated.back(), "window['" + name + "']"));
  webView.view.playingAudio = false;

  // Resume: the app's mute state comes back.
  webView.setAllMediaPlaybackSuspended(false);
  assert(webView.view.muted);  // setMuted(true) while suspended
  assert(webView.isMuted());
  assert(webView.controller.replaced.size() == 2);
  assert(contains(webView.controller.replaced.back()->source, "('" + name + "', false);"));
  assert(contains(webView.evaluated.back(), "setSuspended(false)"));
  webView.setMuted(false);
  assert(!webView.view.muted);

  webView.setAllMediaPlaybackSuspended(true);
  webView.setAllMediaPlaybackSuspended(false);
  assert(!webView.view.muted);

  std::puts("media_suspension_test: ok");
  return 0;
}
