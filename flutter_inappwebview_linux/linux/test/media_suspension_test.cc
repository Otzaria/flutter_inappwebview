// Production setAllMediaPlaybackSuspended/isMuted/setMuted/requestMediaPlaybackState
// (extracted by run_media_suspension_test.py) against a WPE API double.
#include <cassert>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// === WPE WebKit double ===
using gboolean = int;
#define TRUE 1
#define FALSE 0
struct WebKitWebView {
  bool muted = false;
  bool playingAudio = false;
};
using gpointer = void*;
enum WebKitLoadEvent { WEBKIT_LOAD_STARTED, WEBKIT_LOAD_REDIRECTED,
                       WEBKIT_LOAD_COMMITTED, WEBKIT_LOAD_FINISHED };
static bool WEBKIT_IS_WEB_VIEW(WebKitWebView* view) { return view != nullptr; }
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

struct PendingCalls {
  int cancelled = 0;
  void cancelAll() { ++cancelled; }
};
struct ChannelDelegate {
  void onLoadStart(const std::string&) {}
  void onPageCommitVisible(const std::string&) {}
  void onLoadStop(const std::string&) {}
};

class InAppWebView {
 public:
  void setAllMediaPlaybackSuspended(bool suspended);
  bool isMuted() const;
  void setMuted(bool muted);
  void requestMediaPlaybackState(std::function<void(int)> callback);
  static void OnLoadChanged(WebKitWebView* view, WebKitLoadEvent event, gpointer data);
  void HideAllPopups() {}
  void updateConsoleMessagePolicy() {}
  std::optional<std::string> getUrl() const { return "https://fixture.test"; }

  void evaluateJavascript(const std::string& source, const std::optional<std::string>& worldName,
                          std::function<void(const std::optional<std::string>&)> callback) {
    assert(!worldName.has_value());
    evaluated.push_back(source);
    cancelledAtEvaluation.push_back(pending_java_script_calls_->cancelled);
    if (callback) callback(evaluateResult);
  }
  void callAsyncJavaScript(const std::string& source, const std::string& arguments,
                           const std::vector<std::string>& keys,
                           const std::optional<std::string>& worldName,
                           std::function<void(const std::string&)> callback) {
    assert(arguments == "{}");
    assert(keys.empty());
    assert(!worldName.has_value());
    assert(source.find("await c.hasMediaInFrames()") != std::string::npos);
    evaluated.push_back(source);
    callback(asyncResult);
  }

  WebKitWebView view;
  WebKitWebView* webview_ = &view;
  std::shared_ptr<PendingCalls> pending_java_script_calls_ = std::make_shared<PendingCalls>();
  ChannelDelegate delegate;
  ChannelDelegate* channel_delegate_ = &delegate;
  std::string media_suspension_controller_name_ = "_flutter_inappwebview_media_test";
  MediaSuspensionMuteState media_suspension_mute_state_;
  std::vector<std::string> evaluated;
  std::vector<int> cancelledAtEvaluation;
  std::optional<std::string> evaluateResult;
  std::string asyncResult;
};

#include "media_suspension_under_test.inc"

}  // namespace flutter_inappwebview_plugin

using namespace flutter_inappwebview_plugin;

static bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

static int playbackState(InAppWebView& webView, std::optional<std::string> jsResult) {
  webView.evaluateResult = std::move(jsResult);
  webView.asyncResult = nlohmann::json{
      {"value", webView.evaluateResult ? nlohmann::json(std::stoi(*webView.evaluateResult))
                                      : nlohmann::json(nullptr)},
      {"error", nullptr}}.dump();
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

  // Bootstrap is neutral and per-document; it can be registered more than
  // once in the shared content manager of parent/popup views.
  const auto script = MediaPlaybackSuspensionJS::MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT(name, false);
  assert(script->groupName ==
         MediaPlaybackSuspensionJS::MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT_GROUP_NAME);
  assert(script->injectionTime == UserScriptInjectionTime::atDocumentStart);
  assert(!script->forMainFrameOnly);
  assert(contains(script->source, "('" + name + "', false);"));

  // Suspend: native mute and current documents, without rewriting shared scripts.
  webView.evaluated.clear();
  webView.setAllMediaPlaybackSuspended(true);
  assert(webView.view.muted);
  assert(!webView.isMuted());
  assert(webView.evaluated.size() == 1);
  assert(contains(webView.evaluated[0], "window['" + name + "']"));
  assert(contains(webView.evaluated[0], "setSuspended(true)"));
  assert(contains(webView.evaluated[0], "_ready',apply,{once:true}"));

  // Repeated call: re-applied to current documents, mute unchanged.
  webView.setAllMediaPlaybackSuspended(true);
  assert(webView.evaluated.size() == 2);
  assert(webView.view.muted);

  // Navigation, including cached documents, applies only this view's state.
  // The new evaluation must be enqueued after cancelling old-document calls,
  // and must work while no Dart channel is attached (e.g. rehosting).
  webView.channel_delegate_ = nullptr;
  InAppWebView::OnLoadChanged(&webView.view, WEBKIT_LOAD_COMMITTED, &webView);
  assert(webView.pending_java_script_calls_->cancelled == 1);
  assert(webView.cancelledAtEvaluation.back() == 1);
  assert(contains(webView.evaluated.back(), "setSuspended(true)"));
  InAppWebView::OnLoadChanged(&webView.view, WEBKIT_LOAD_FINISHED, &webView);
  assert(webView.pending_java_script_calls_->cancelled == 1);
  assert(contains(webView.evaluated.back(), "setSuspended(true)"));
  InAppWebView::OnLoadChanged(nullptr, WEBKIT_LOAD_COMMITTED, &webView);
  assert(webView.pending_java_script_calls_->cancelled == 1);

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
  for (const auto& invalid : {"invalid JSON", "null", "[]", "{\"value\":true,\"error\":null}",
                              "{\"value\":1,\"error\":\"cancelled\"}", "{\"value\":1}"}) {
    webView.asyncResult = invalid;
    int result = -1;
    webView.requestMediaPlaybackState([&result](int value) { result = value; });
    assert(result == 0);
  }
  webView.view.playingAudio = false;

  // Resume: the app's mute state comes back.
  webView.setAllMediaPlaybackSuspended(false);
  assert(webView.view.muted);  // setMuted(true) while suspended
  assert(webView.isMuted());
  assert(contains(webView.evaluated.back(), "setSuspended(false)"));
  InAppWebView otherView;
  InAppWebView::OnLoadChanged(&otherView.view, WEBKIT_LOAD_COMMITTED, &otherView);
  assert(contains(otherView.evaluated.back(), "setSuspended(false)"));
  webView.setMuted(false);
  assert(!webView.view.muted);

  webView.setAllMediaPlaybackSuspended(true);
  webView.setAllMediaPlaybackSuspended(false);
  assert(!webView.view.muted);

  std::puts("media_suspension_test: ok");
  return 0;
}
