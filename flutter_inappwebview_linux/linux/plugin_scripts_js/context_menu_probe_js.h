#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_CONTEXT_MENU_PROBE_JS_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_CONTEXT_MENU_PROBE_JS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../types/content_world.h"
#include "../types/plugin_script.h"

namespace flutter_inappwebview_plugin {

// WebKit emits no "context-menu" signal here, and only the page knows whether
// it handles the right click itself. This runs in its own world (the page can
// neither see it nor call its message handler) and reports, after the page's
// handlers ran, whether to show a menu and what it may offer.
class ContextMenuProbeJS {
 public:
  static constexpr const char* kWorld = "aag-context-menu";
  static constexpr const char* kHandler = "aagContextMenu";

  static std::unique_ptr<PluginScript> CONTEXT_MENU_PROBE_JS_PLUGIN_SCRIPT(
      const std::optional<std::vector<std::string>>& allowedOriginRules) {
    static const char* source = R"JS(
(function() {
  function decide(event) {
    if (!event.isTrusted) return;
    window.removeEventListener('contextmenu', decide, false);
    if (event.defaultPrevented) return;
    // Left to itself WebKit waits for a menu of its own, which is never shown
    // here, and drops every later mouse event until that menu closes.
    event.preventDefault();
    var el = event.composedPath()[0];
    var field = el && (el.tagName === 'TEXTAREA' ||
        (el.tagName === 'INPUT' && el.selectionStart !== null));
    var editable = field ? !el.readOnly && !el.disabled : !!(el && el.isContentEditable);
    var selected = field ? el.selectionStart !== el.selectionEnd
                         : String(window.getSelection()).length > 0;
    window.webkit.messageHandlers.aagContextMenu.postMessage(
        (editable ? 1 : 0) + (selected ? 2 : 0));
  }
  // Registered while the event is on its way down, so it runs after the page's
  // own window listeners. A page that stops propagation gets no menu from here.
  window.addEventListener('contextmenu', function(event) {
    // A faked event that nobody cancels leaves WebKit a menu position, and the
    // next real right click then blocks the mouse waiting for a menu.
    if (!event.isTrusted) {
      event.preventDefault();
      return;
    }
    // One left behind by a page that stopped the last click goes first.
    window.removeEventListener('contextmenu', decide, false);
    window.addEventListener('contextmenu', decide, false);
  }, true);
})();
)JS";
    return std::make_unique<PluginScript>(
        "IN_APP_WEBVIEW_CONTEXT_MENU_PROBE_JS_PLUGIN_SCRIPT", source,
        UserScriptInjectionTime::atDocumentStart, false, allowedOriginRules,
        ContentWorld::world(kWorld), false, std::vector<std::string>{});
  }
};

}  // namespace flutter_inappwebview_plugin

#endif
