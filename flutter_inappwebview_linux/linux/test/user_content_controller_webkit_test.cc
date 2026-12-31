#include <wpe/headless/wpe-headless.h>
#include <wpe/wpe-platform.h>
#include <wpe/webkit.h>

#include <iostream>
#include <stdexcept>

#include "../in_app_webview/user_content_controller.h"

using namespace flutter_inappwebview_plugin;

// These constructors normally share a translation unit with Flutter codec
// adapters. This test has no Flutter engine.
namespace flutter_inappwebview_plugin {
UserScript::UserScript(const std::optional<std::string>& groupName, const std::string& source,
                       UserScriptInjectionTime injectionTime, bool forMainFrameOnly,
                       const std::optional<std::vector<std::string>>& allowedOriginRules,
                       std::shared_ptr<ContentWorld> contentWorld)
    : groupName(groupName), source(source), injectionTime(injectionTime),
      forMainFrameOnly(forMainFrameOnly), allowedOriginRules(allowedOriginRules),
      contentWorld(std::move(contentWorld)) {}
bool UserScript::operator==(const UserScript& other) const { return source == other.source; }
}  // namespace flutter_inappwebview_plugin

namespace {

void check(bool success, const char* message) {
  if (!success) throw std::runtime_error(message);
}

struct View {
  WebKitWebView* view;
  std::unique_ptr<UserContentController> scripts;
  unsigned replies = 0;

  View(WPEDisplay* display, View* parent, const char* name)
      : view(WEBKIT_WEB_VIEW(parent
            ? g_object_new(WEBKIT_TYPE_WEB_VIEW, "related-view", parent->view,
                           "user-content-manager", webkit_web_view_get_user_content_manager(parent->view),
                           nullptr)
            : g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, nullptr))),
        scripts(std::make_unique<UserContentController>(view)) {
    std::string owner(name);
    scripts->setScriptMessageWithReplyHandler("callHandler", [this, owner](const auto& payload,
                                                                          auto* reply) {
      if (payload != owner) return false;
      ++replies;
      auto* context = jsc_context_new();
      auto* result = jsc_value_new_string(context, owner.c_str());
      webkit_script_message_reply_return_value(reply, result);
      g_object_unref(result);
      g_object_unref(context);
      return true;
    });
    scripts->addPluginScript(std::make_unique<PluginScript>(
        owner, "window." + owner + "Plugin = true;", UserScriptInjectionTime::atDocumentStart,
        true, std::nullopt, nullptr, false, std::vector<std::string>{"callHandler"}));
    scripts->addUserScript(std::make_shared<UserScript>(
        owner, "window." + owner + "User = true;", UserScriptInjectionTime::atDocumentStart,
        true, std::nullopt, nullptr));
    auto* wpe = webkit_web_view_get_wpe_view(view);
    g_signal_connect(wpe, "buffer-rendered", G_CALLBACK(+[](WPEView* view, WPEBuffer* buffer,
                                                           gpointer) {
      wpe_view_buffer_released(view, buffer);
    }), nullptr);
    wpe_toplevel_resize(wpe_view_get_toplevel(wpe), 400, 400);
    wpe_view_map(wpe);
  }

  ~View() {
    scripts.reset();
    g_object_unref(view);
  }

  void load() {
    auto* loop = g_main_loop_new(nullptr, false);
    auto signal = g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*,
                                   WebKitLoadEvent event, gpointer loop) {
      if (event == WEBKIT_LOAD_FINISHED) g_main_loop_quit(static_cast<GMainLoop*>(loop));
    }), loop);
    webkit_web_view_load_html(view, "<!doctype html><body>shared scripts</body>", "http://probe.test/");
    g_main_loop_run(loop);
    g_signal_handler_disconnect(view, signal);
    g_main_loop_unref(loop);
  }

  std::string run(const char* body) {
    struct Result { GMainLoop* loop; std::string value; };
    Result output{g_main_loop_new(nullptr, false), {}};
    webkit_web_view_call_async_javascript_function(
        view, body, -1, nullptr, nullptr, nullptr, nullptr,
        +[](GObject* source, GAsyncResult* async, gpointer data) {
          auto* output = static_cast<Result*>(data);
          GError* error = nullptr;
          auto* result = webkit_web_view_call_async_javascript_function_finish(
              WEBKIT_WEB_VIEW(source), async, &error);
          if (result) {
            auto* text = jsc_value_to_string(result);
            output->value = text;
            g_free(text);
            g_object_unref(result);
          } else if (error) {
            output->value = error->message;
          }
          g_clear_error(&error);
          g_main_loop_quit(output->loop);
        }, &output);
    g_main_loop_run(output.loop);
    g_main_loop_unref(output.loop);
    return output.value;
  }
};

void checkRelatedViews(WPEDisplay* display, bool closeParent) {
  auto parent = std::make_unique<View>(display, nullptr, "parent");
  auto popup = std::make_unique<View>(display, parent.get(), "popup");
  auto& closing = closeParent ? parent : popup;
  auto& remaining = closeParent ? popup : parent;
  const std::string owner = closeParent ? "popup" : "parent";
  const std::string peer = closeParent ? "parent" : "popup";

  remaining->load();
  check(remaining->run("return !!window.parentUser && !!window.popupUser;") == "true",
        "related views must share scripts before deletion");
  closing->scripts->removeAllUserScripts();
  remaining->load();
  const auto checkUser = "return !!window." + owner + "User && !window." + peer + "User;";
  check(remaining->run(checkUser.c_str()) == "true", "deletion must leave peer user scripts");
  check(remaining->run("return !!window.parentPlugin && !!window.popupPlugin;") == "true",
        "user script deletion must leave plugin scripts");
  closing.reset();
  remaining->load();
  const auto checkPlugin = "return !!window." + owner + "Plugin && !window." + peer + "Plugin;";
  check(remaining->run(checkPlugin.c_str()) == "true", "closing must leave only peer scripts");
  const auto message = "return await webkit.messageHandlers.callHandler.postMessage('" + owner + "');";
  check(remaining->run(message.c_str()) == owner && remaining->replies == 1,
        "the shared reply handler must remain registered after either view closes");
}

}  // namespace

int main() {
  auto* display = wpe_display_headless_new();
  try {
    check(wpe_display_connect(display, nullptr), "could not connect WPE headless display");
    checkRelatedViews(display, false);
    checkRelatedViews(display, true);
    g_object_unref(display);
    std::cout << "Related views preserve peer scripts and reply handlers in both close orders\n";
    return 0;
  } catch (const std::exception& error) {
    g_object_unref(display);
    std::cerr << error.what() << '\n';
    return 1;
  }
}
