#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_IDLE_ANIMATIONS_JS_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_IDLE_ANIMATIONS_JS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../types/content_world.h"
#include "../types/plugin_script.h"

namespace flutter_inappwebview_plugin {

// The view is rendered in software, so an animation that never ends keeps
// several cores busy for as long as the page is open. After a quiet period this
// pauses only the endless ones; the next pointer, key or wheel action in the
// frame lets them go on. Finite animations, video, canvas and scripts are left
// alone. It runs in its own world, out of the page's reach.
class IdleAnimationsJS {
 public:
  static std::unique_ptr<PluginScript> IDLE_ANIMATIONS_JS_PLUGIN_SCRIPT(
      const std::optional<std::vector<std::string>>& allowedOriginRules) {
    static const char* source = R"JS(
(function() {
  var paused = [], idleTimer = 0, checkTimer = 0;
  function still() {
    document.getAnimations().forEach(function(a) {
      if (a.playState === 'running' && a.effect &&
          a.effect.getTiming().iterations === Infinity) {
        a.pause();
        paused.push(a);
      }
    });
  }
  function wake() {
    clearTimeout(idleTimer);
    clearInterval(checkTimer);
    paused.forEach(function(a) { if (a.playState === 'paused') a.play(); });
    paused = [];
    idleTimer = setTimeout(function() {
      still();
      checkTimer = setInterval(still, 5000);  // ones that started since
    }, 10000);
  }
  ['pointermove', 'pointerdown', 'keydown', 'wheel'].forEach(function(type) {
    window.addEventListener(type, wake, {capture: true, passive: true});
  });
  window.addEventListener('load', wake);
  wake();
})();
)JS";
    return std::make_unique<PluginScript>(
        "IN_APP_WEBVIEW_IDLE_ANIMATIONS_JS_PLUGIN_SCRIPT", source,
        UserScriptInjectionTime::atDocumentStart, false, allowedOriginRules,
        ContentWorld::world("aag-idle"), false, std::vector<std::string>{});
  }
};

}  // namespace flutter_inappwebview_plugin

#endif
