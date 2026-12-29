#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_CLIPBOARD_WRITE_JS_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_CLIPBOARD_WRITE_JS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../types/plugin_script.h"

namespace flutter_inappwebview_plugin {

// Pages loaded here are not a secure context, so navigator.clipboard is
// missing and "copy" buttons do nothing. This adds writeText only, through
// execCommand('copy'), which WebKit allows only during a user's click or key.
// Reading is deliberately not offered.
// Note: WebKit also treats a script the host runs (evaluateJavascript) as a user
// action, so a page can write (never read) from a listener such a script calls.
// execCommand('copy') alone allows the same.
class ClipboardWriteJS {
 public:
  static std::unique_ptr<PluginScript> CLIPBOARD_WRITE_JS_PLUGIN_SCRIPT(
      const std::optional<std::vector<std::string>>& allowedOriginRules,
      bool forMainFrameOnly) {
    static const char* source = R"JS(
(function() {
  if (navigator.clipboard) return;
  var doc = document;
  Object.defineProperty(navigator, 'clipboard', {configurable: true, value: Object.freeze({
    writeText: function(text) {
      return new Promise(function(resolve, reject) {
        var value = String(text), done = false;
        function onCopy(e) {
          e.clipboardData.setData('text/plain', value);
          e.preventDefault();
          e.stopImmediatePropagation();
          done = true;
        }
        // With a bare caret in a field WebKit allows the command only if the
        // page claims beforecopy. The user-action rule is checked before that.
        function onBeforeCopy(e) {
          e.preventDefault();
          e.stopImmediatePropagation();
        }
        window.addEventListener('beforecopy', onBeforeCopy, true);
        window.addEventListener('copy', onCopy, true);
        var ok = false;
        try { ok = doc.execCommand('copy'); }
        finally {
          window.removeEventListener('beforecopy', onBeforeCopy, true);
          window.removeEventListener('copy', onCopy, true);
        }
        if (ok && done) resolve();
        else reject(new DOMException('Write permission denied', 'NotAllowedError'));
      });
    }
  })});
})();
)JS";
    return std::make_unique<PluginScript>(
        "IN_APP_WEBVIEW_CLIPBOARD_WRITE_JS_PLUGIN_SCRIPT", source,
        UserScriptInjectionTime::atDocumentStart, forMainFrameOnly,
        allowedOriginRules, nullptr, false, std::vector<std::string>{});
  }
};

}  // namespace flutter_inappwebview_plugin

#endif
