#ifndef FLUTTER_INAPPWEBVIEW_PLUGIN_MEDIA_PLAYBACK_SUSPENSION_JS_H_
#define FLUTTER_INAPPWEBVIEW_PLUGIN_MEDIA_PLAYBACK_SUSPENSION_JS_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../types/plugin_script.h"

namespace flutter_inappwebview_plugin {

/**
 * JavaScript half of setAllMediaPlaybackSuspended on WPE WebKit.
 *
 * WKWebView suspends every media session of the page (media elements and Web
 * Audio, in every frame) and blocks playback until it is resumed. WPE WebKit
 * has no such API, so this script, injected at document start into every
 * frame, emulates it:
 *
 * - It tracks realtime AudioContexts (through BaseAudioContext/AudioContext
 *   prototype hooks, the page's globals are left untouched) and media
 *   elements started through play(), only through WeakRefs.
 * - While suspended it suspends the running contexts and pauses the playing
 *   media elements, and defers play()/resume() requests of the page until
 *   playback is resumed; then it restarts only what it held itself.
 * - The top frame forwards the state to every descendant frame with
 *   postMessage (cross-origin frames included); a frame only accepts the state
 *   from window.top. Documents created later receive the state through the
 *   initiallySuspended argument, which native code updates on every change.
 *
 * Native code also mutes the page while suspended, so audio that the script
 * cannot reach (a frame without the script, a message still in flight) stays
 * silent.
 */
class MediaPlaybackSuspensionJS {
 public:
  inline static const std::string MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT_GROUP_NAME =
      "IN_APP_WEBVIEW_MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT";

  // The installer function; MEDIA_PLAYBACK_SUSPENSION_JS_SOURCE() calls it.
  static std::string MEDIA_PLAYBACK_SUSPENSION_JS_INSTALLER() {
    return R"JS((function (controllerName, initiallySuspended) {
  'use strict';
  if (Object.prototype.hasOwnProperty.call(window, controllerName)) return;

  var suspended = initiallySuspended === true;
  var isTop = true;
  try {
    isTop = window.top === window;
  } catch (e) {}

  function noop() {}

  function abortError() {
    try {
      return new DOMException('Media playback was suspended', 'AbortError');
    } catch (e) {
      return new Error('Media playback was suspended');
    }
  }

  function makeRef(target) {
    return typeof WeakRef === 'function'
      ? new WeakRef(target)
      : { deref: function () { return target; } };
  }

  // Weakly tracks objects; dead entries are dropped on every read and when the
  // list doubles, so it never grows with objects the page already dropped.
  function Tracker() {
    this.refs = [];
    this.seen = new WeakSet();
    this.limit = 64;
  }
  Tracker.prototype.add = function (target) {
    if (this.seen.has(target)) return;
    this.seen.add(target);
    this.refs.push(makeRef(target));
    if (this.refs.length > this.limit) {
      this.live();
      this.limit = Math.max(64, this.refs.length * 2);
    }
  };
  Tracker.prototype.live = function (keep) {
    var out = [];
    this.refs = this.refs.filter(function (ref) {
      var target = ref.deref();
      if (!target || (keep && !keep(target))) return false;
      out.push(target);
      return true;
    });
    return out;
  };

  function takeWaiters(map, target) {
    var waiters = map.get(target) || [];
    map.delete(target);
    return waiters;
  }

  function addWaiter(map, target) {
    return new Promise(function (resolve, reject) {
      var waiters = map.get(target);
      if (!waiters) map.set(target, (waiters = []));
      waiters.push({ resolve: resolve, reject: reject });
    });
  }

  function settle(promise, waiters) {
    Promise.resolve(promise).then(
      function (value) {
        waiters.forEach(function (w) { w.resolve(value); });
      },
      function (error) {
        waiters.forEach(function (w) { w.reject(error); });
      });
  }

  function rejectWaiters(map, target) {
    var error = abortError();
    takeWaiters(map, target).forEach(function (w) { w.reject(error); });
  }

  // Original methods, recorded before they are wrapped.
  var natives = [];
  function nativeMethod(target, name) {
    for (var i = 0; i < natives.length; i++) {
      var entry = natives[i];
      if (entry.name === name && entry.proto.isPrototypeOf(target)) return entry.fn;
    }
    return target[name];
  }
  function callNative(target, name) {
    try {
      return Promise.resolve(nativeMethod(target, name).call(target));
    } catch (e) {
      return Promise.reject(e);
    }
  }

  function wrapMethod(proto, name, makeWrapper) {
    var d = Object.getOwnPropertyDescriptor(proto, name);
    if (!d || typeof d.value !== 'function' || !d.configurable) return;
    natives.push({ proto: proto, name: name, fn: d.value });
    var wrapper = makeWrapper(d.value);
    try {
      Object.defineProperty(wrapper, 'name', { value: name });
    } catch (e) {}
    Object.defineProperty(proto, name, {
      value: wrapper,
      writable: d.writable,
      enumerable: d.enumerable,
      configurable: true,
    });
  }

  function wrapGetter(proto, name, onGet) {
    var d = Object.getOwnPropertyDescriptor(proto, name);
    if (!d || typeof d.get !== 'function' || !d.configurable) return;
    var get = d.get;
    Object.defineProperty(proto, name, {
      get: function () {
        onGet(this);
        return get.call(this);
      },
      set: d.set,
      enumerable: d.enumerable,
      configurable: true,
    });
  }

  // === Web Audio ===
  var contextTypes = [];
  ['AudioContext', 'webkitAudioContext'].forEach(function (name) {
    var type = window[name];
    if (typeof type === 'function' && contextTypes.indexOf(type) < 0) contextTypes.push(type);
  });
  var contexts = new Tracker();
  var heldContexts = new Set();
  var pendingResumes = new Map();

  function isRealtimeContext(value) {
    for (var i = 0; i < contextTypes.length; i++) {
      if (value instanceof contextTypes[i]) return true;
    }
    return false;
  }
  function isOpen(ctx) {
    return ctx.state !== 'closed';
  }
  function holdContext(ctx) {
    if (ctx.state !== 'running') return;
    heldContexts.add(ctx);
    callNative(ctx, 'suspend').catch(noop);
  }
  function trackContext(ctx) {
    if (!isRealtimeContext(ctx)) return false;
    contexts.add(ctx);
    if (suspended) holdContext(ctx);
    return true;
  }
  function releaseContext(ctx) {
    heldContexts.delete(ctx);
    rejectWaiters(pendingResumes, ctx);
  }

  var contextProtos = [];
  contextTypes.forEach(function (type) {
    if (contextProtos.indexOf(type.prototype) < 0) contextProtos.push(type.prototype);
  });
  if (typeof window.BaseAudioContext === 'function' &&
      contextProtos.indexOf(window.BaseAudioContext.prototype) < 0) {
    contextProtos.push(window.BaseAudioContext.prototype);
  }
  contextProtos.forEach(function (proto) {
    try {
      Object.getOwnPropertyNames(proto).forEach(function (name) {
        if (name === 'resume') {
          wrapMethod(proto, name, function (original) {
            return function () {
              if (!suspended || !trackContext(this)) return original.apply(this, arguments);
              heldContexts.add(this);
              return addWaiter(pendingResumes, this);
            };
          });
        } else if (name === 'suspend' || name === 'close') {
          wrapMethod(proto, name, function (original) {
            return function () {
              if (isRealtimeContext(this)) releaseContext(this);
              return original.apply(this, arguments);
            };
          });
        } else if (name.indexOf('create') === 0) {
          wrapMethod(proto, name, function (original) {
            return function () {
              trackContext(this);
              return original.apply(this, arguments);
            };
          });
        }
      });
      wrapGetter(proto, 'destination', trackContext);
    } catch (e) {}
  });

  // === Media elements ===
  var MediaElement = window.HTMLMediaElement;
  var media = new Tracker();
  var heldMedia = new Set();
  var pendingPlays = new Map();

  function holdMedia(el) {
    if (el.paused) return;
    heldMedia.add(el);
    try {
      nativeMethod(el, 'pause').call(el);
    } catch (e) {}
  }

  if (typeof MediaElement === 'function') {
    try {
      wrapMethod(MediaElement.prototype, 'play', function (original) {
        return function () {
          if (!(this instanceof MediaElement)) return original.apply(this, arguments);
          media.add(this);
          if (!suspended) return original.apply(this, arguments);
          heldMedia.add(this);
          return addWaiter(pendingPlays, this);
        };
      });
      wrapMethod(MediaElement.prototype, 'pause', function (original) {
        return function () {
          if (this instanceof MediaElement && heldMedia.delete(this)) {
            rejectWaiters(pendingPlays, this);
          }
          return original.apply(this, arguments);
        };
      });
    } catch (e) {}

    // Playback that does not go through play() (autoplay, native controls).
    document.addEventListener('play', function (event) {
      var el = event.target;
      if (!suspended || !(el instanceof MediaElement)) return;
      media.add(el);
      holdMedia(el);
    }, true);
  }

  function documentMedia() {
    try {
      return Array.prototype.slice.call(document.querySelectorAll('audio, video'));
    } catch (e) {
      return [];
    }
  }

  // === State ===
  function apply(value) {
    value = value === true;
    if (value === suspended) return;
    suspended = value;
    if (suspended) {
      contexts.live(isOpen).forEach(holdContext);
      media.live().concat(documentMedia()).forEach(holdMedia);
      return;
    }
    var heldCtx = Array.from(heldContexts);
    heldContexts.clear();
    heldCtx.forEach(function (ctx) {
      var waiters = takeWaiters(pendingResumes, ctx);
      var resumed = isOpen(ctx) ? callNative(ctx, 'resume') : Promise.reject(abortError());
      if (waiters.length) settle(resumed, waiters);
      else resumed.catch(noop);
    });
    var held = Array.from(heldMedia);
    heldMedia.clear();
    held.forEach(function (el) {
      var waiters = takeWaiters(pendingPlays, el);
      var played = callNative(el, 'play');
      if (waiters.length) settle(played, waiters);
      else played.catch(noop);
    });
  }

  function broadcast(win, value, depth) {
    if (depth > 32) return;
    var count = 0;
    try {
      count = win.frames.length;
    } catch (e) {
      return;
    }
    for (var i = 0; i < count; i++) {
      var child = null;
      try {
        child = win.frames[i];
      } catch (e) {}
      if (!child) continue;
      try {
        var message = {};
        message[controllerName] = value;
        child.postMessage(message, '*');
      } catch (e) {}
      broadcast(child, value, depth + 1);
    }
  }

  if (!isTop) {
    window.addEventListener('message', function (event) {
      var data = event.data;
      if (!data || typeof data !== 'object' ||
          !Object.prototype.hasOwnProperty.call(data, controllerName)) return;
      if (event.source !== window.top) return;
      event.stopImmediatePropagation();
      apply(data[controllerName] === true);
    }, true);
  }

  Object.defineProperty(window, controllerName, {
    value: Object.freeze({
      setSuspended: function (value) {
        apply(value === true);
        if (isTop) broadcast(window, value === true, 0);
      },
      hasMedia: function () {
        return contexts.live(isOpen).length > 0 || media.live().length > 0 ||
          documentMedia().length > 0;
      },
    }),
  });
}))JS";
  }

  static std::string MEDIA_PLAYBACK_SUSPENSION_JS_SOURCE(const std::string& controllerName,
                                                         bool initiallySuspended) {
    return MEDIA_PLAYBACK_SUSPENSION_JS_INSTALLER() + "('" + controllerName + "', " +
           (initiallySuspended ? "true" : "false") + ");";
  }

  // Applies the state to the current documents: called in the main frame,
  // which forwards it to its descendant frames.
  static std::string SET_SUSPENDED_JS_SOURCE(const std::string& controllerName, bool suspended) {
    return "(function(){var c=window['" + controllerName + "'];if(c)c.setSuspended(" +
           (suspended ? "true" : "false") + ");})();";
  }

  // 1 when the main frame has media (tracked contexts or media elements), else 0.
  static std::string HAS_MEDIA_JS_SOURCE(const std::string& controllerName) {
    return "(function(){var c=window['" + controllerName +
           "'];if(c&&c.hasMedia())return 1;"
           "return document.querySelectorAll('audio, video').length>0?1:0;})();";
  }

  // controllerName must be a JavaScript-safe identifier (letters, digits, '_').
  static std::unique_ptr<PluginScript> MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT(
      const std::string& controllerName, bool initiallySuspended) {
    return std::make_unique<PluginScript>(
        MEDIA_PLAYBACK_SUSPENSION_JS_PLUGIN_SCRIPT_GROUP_NAME,
        MEDIA_PLAYBACK_SUSPENSION_JS_SOURCE(controllerName, initiallySuspended),
        UserScriptInjectionTime::atDocumentStart,  // before any page script
        false,                                     // every frame
        std::nullopt,                              // every origin
        nullptr,                                   // contentWorld
        true,                                      // requiredInAllContentWorlds
        std::vector<std::string>{});
  }
};

}  // namespace flutter_inappwebview_plugin

#endif  // FLUTTER_INAPPWEBVIEW_PLUGIN_MEDIA_PLAYBACK_SUSPENSION_JS_H_
