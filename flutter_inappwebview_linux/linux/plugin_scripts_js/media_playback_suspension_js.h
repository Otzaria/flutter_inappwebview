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
 * - It tracks realtime AudioContexts at construction using transparent
 *   constructor proxies, and observes asynchronous state changes. Media and
 *   contexts (including held objects) are owned only through WeakRefs.
 * - While suspended it suspends the running contexts and pauses the playing
 *   media elements, and defers play()/resume() requests of the page until
 *   playback is resumed; then it restarts only what it held itself.
 * - The top frame forwards the state to every descendant frame with
 *   postMessage (cross-origin frames included); a frame only accepts the state
 *   from window.top. Native navigation callbacks apply each view's own state;
 *   new child documents request the current state from their top frame. The
 *   bootstrap stays neutral because related views share a script manager.
 * - Autoplay and native controls are observed in open/closed shadow roots.
 *   Child frames answer bounded, asynchronous queries for media state.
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
  var isTop = window.top === window;
  function abortError() {
    return new DOMException('Media playback was suspended', 'AbortError');
  }

  // WPE WebKit 2.40+ supports WeakRef. Never fall back to retaining page objects.
  // Older engines still get the native mute fallback.
  if (typeof WeakRef !== 'function') return;
  function Tracker(keep) {
    this.refs = [];
    this.states = new WeakMap();
    this.limit = 64;
    this.keep = keep;
  }
  Tracker.prototype.add = function (target, state) {
    var existing = this.states.get(target);
    if (existing) return existing;
    this.states.set(target, state);
    this.refs.push(new WeakRef(target));
    if (this.refs.length > this.limit) {
      this.live();
      this.limit = Math.max(64, this.refs.length * 2);
    }
    return state;
  };
  Tracker.prototype.live = function (keep) {
    keep = keep || this.keep;
    var out = [];
    this.refs = this.refs.filter(function (ref) {
      var target = ref.deref();
      if (!target || (keep && !keep(target))) return false;
      out.push(target);
      return true;
    });
    return out;
  };

  // Waiters belong to the WeakMap value, not to a Map keyed by the page object.
  function takeWaiters(state) {
    var waiters = state.waiters;
    state.waiters = [];
    return waiters;
  }
  function addWaiter(state) {
    return new Promise(function (resolve, reject) {
      state.waiters.push({ resolve: resolve, reject: reject });
    });
  }
  function settle(promise, waiters) {
    Promise.resolve(promise).then(function (value) {
      waiters.forEach(function (w) { w.resolve(value); });
    }, function (error) {
      waiters.forEach(function (w) { w.reject(error); });
    });
  }
  function cancel(state) {
    if (!state) return;
    state.held = false;
    var waiters = takeWaiters(state);
    if (!waiters.length) return;
    var error = abortError();
    waiters.forEach(function (w) { w.reject(error); });
  }

  var natives = [];
  function nativeMethod(target, name) {
    for (var i = 0; i < natives.length; i++) {
      var entry = natives[i];
      if (entry.name === name && entry.proto.isPrototypeOf(target)) return entry.fn;
    }
    return target[name];
  }
  function callNative(target, name) {
    try { return Promise.resolve(nativeMethod(target, name).call(target)); }
    catch (e) { return Promise.reject(e); }
  }
  function wrapMethod(proto, name, makeWrapper) {
    var d = Object.getOwnPropertyDescriptor(proto, name);
    if (!d || typeof d.value !== 'function' || !d.configurable) return;
    natives.push({ proto: proto, name: name, fn: d.value });
    var wrapper = makeWrapper(d.value);
    Object.defineProperty(wrapper, 'name', { value: name, configurable: true });
    Object.defineProperty(wrapper, 'length', { value: d.value.length, configurable: true });
    Object.defineProperty(proto, name, Object.assign({}, d, { value: wrapper }));
  }

  // === Web Audio ===
  var contexts = new Tracker(isOpen);
  var contextTypes = [];
  ['AudioContext', 'webkitAudioContext'].forEach(function (name) {
    var type = window[name];
    if (typeof type === 'function' && contextTypes.indexOf(type) < 0) contextTypes.push(type);
  });
  function isRealtimeContext(ctx) {
    return contextTypes.some(function (type) { return ctx instanceof type; });
  }
  function isOpen(ctx) { return ctx.state !== 'closed'; }
  function holdContext(ctx, state) {
    if (!isOpen(ctx) || (ctx.state !== 'running' && !state.resuming)) return;
    if (!state.pageSuspended) state.held = true;
    if (state.suspending) return;
    state.suspending = true;
    // A native resume may still be in flight. State changes are observed too,
    // and only one native suspend is issued at a time, even for a large graph.
    var ref = new WeakRef(ctx);
    callNative(ctx, 'suspend').then(function () {
      state.suspending = false;
      var target = ref.deref();
      if (target && suspended && target.state === 'running') holdContext(target, state);
    }, function () { state.suspending = false; });
  }
  function contextStateChanged(event) {
    var ctx = event.target;
    var state = contexts.states.get(ctx);
    if (!state) return;
    if (!isOpen(ctx)) cancel(state);
    else if (suspended) holdContext(ctx, state);
  }
  function trackContext(ctx) {
    if (!isRealtimeContext(ctx)) return null;
    var state = contexts.states.get(ctx);
    if (!state) {
      state = contexts.add(ctx, {
        held: false, waiters: [], resuming: 0, suspending: false, pageSuspended: false,
      });
      ctx.addEventListener('statechange', contextStateChanged);
    }
    if (suspended) holdContext(ctx, state);
    return state;
  }
  function observeResume(ctx, state, promise) {
    state.resuming++;
    var ref = new WeakRef(ctx);
    // No callback closes over ctx: even an autoplay-blocked resume must not
    // make the controller a strong owner of an otherwise abandoned context.
    return Promise.resolve(promise).then(function (value) {
      state.resuming--;
      var target = ref.deref();
      if (target && suspended) holdContext(target, state);
      return value;
    }, function (error) { state.resuming--; throw error; });
  }
  contextTypes.forEach(function (type) {
    var proto = type.prototype;
    wrapMethod(proto, 'resume', function (original) {
      return function () {
        var state = trackContext(this);
        if (!state || !isOpen(this)) return original.apply(this, arguments);
        state.pageSuspended = false;
        if (suspended) {
          state.held = true;
          return addWaiter(state);
        }
        return observeResume(this, state, original.apply(this, arguments));
      };
    });
    ['suspend', 'close'].forEach(function (name) {
      wrapMethod(proto, name, function (original) {
        return function () {
          var state = trackContext(this);
          if (state) { state.pageSuspended = true; cancel(state); }
          return original.apply(this, arguments);
        };
      });
    });
  });

  // A Proxy preserves native construction, options, aliases, instanceof and
  // subclass new.target. Prototype hooks alone miss idle/running contexts and
  // graphs built using node constructors instead of create* methods.
  var constructors = new Map();
  ['AudioContext', 'webkitAudioContext'].forEach(function (name) {
    var original = window[name];
    if (typeof original !== 'function') return;
    var proxy = constructors.get(original);
    if (!proxy) {
      proxy = new Proxy(original, { construct: function (target, args, newTarget) {
        var ctx = Reflect.construct(target, args, newTarget);
        trackContext(ctx);
        return ctx;
      } });
      constructors.set(original, proxy);
      var d = Object.getOwnPropertyDescriptor(original.prototype, 'constructor');
      if (d && d.configurable) {
        Object.defineProperty(original.prototype, 'constructor', Object.assign({}, d, { value: proxy }));
      }
    }
    var descriptor = Object.getOwnPropertyDescriptor(window, name);
    if (descriptor && 'value' in descriptor) {
      Object.defineProperty(window, name, Object.assign({}, descriptor, { value: proxy }));
    }
  });

  // === Media elements, including autoplay/native controls in closed shadows ===
  var MediaElement = window.HTMLMediaElement;
  var media = new Tracker();
  var roots = new Tracker();
  function rememberSource(el, state) {
    state.source = el.getAttribute('src');
    state.sourceObject = el.srcObject;
    // Also observe held detached media. setAttribute('src', ...) bypasses the
    // WebIDL property setter, and must cancel the old deferred request too.
    if (observer) observer.observe(el, { attributes: true, attributeFilter: ['src'] });
  }
  function sourceChanged(el, state) {
    return state.source !== el.getAttribute('src') || state.sourceObject !== el.srcObject;
  }
  function holdMedia(el, state) {
    if (el.paused || el.ended) return;
    if (state.held && sourceChanged(el, state)) cancel(state);
    state.held = true;
    rememberSource(el, state);
    try { nativeMethod(el, 'pause').call(el); } catch (e) {}
  }
  function mediaStarted(event) {
    var el = event.target;
    if (!(el instanceof MediaElement)) return;
    var state = trackMedia(el);
    if (suspended) holdMedia(el, state);
  }
  function mediaEnded(event) {
    var state = media.states.get(event.target);
    if (event.target.ended && state && !state.waiters.length) cancel(state);
  }
  function trackMedia(el) {
    var state = media.states.get(el);
    if (!state) {
      state = media.add(el, { held: false, waiters: [] });
      el.addEventListener('play', mediaStarted);
      el.addEventListener('playing', mediaStarted);
      el.addEventListener('ended', mediaEnded);
    }
    return state;
  }
  function scan(node) {
    if (typeof MediaElement === 'function' && node instanceof MediaElement) {
      var state = trackMedia(node);
      if (suspended) holdMedia(node, state);
    }
    if (node.querySelectorAll) {
      Array.prototype.forEach.call(node.querySelectorAll('audio, video'), function (el) {
        var state = trackMedia(el);
        if (suspended) holdMedia(el, state);
      });
    }
  }
  function discover(root) {
    if (root.shadowRoot) observeRoot(root.shadowRoot);
    if (!root.querySelectorAll) return;
    Array.prototype.forEach.call(root.querySelectorAll('*'), function (el) {
      if (el.shadowRoot) observeRoot(el.shadowRoot);
    });
  }
  var observer = typeof MutationObserver === 'function' ? new MutationObserver(function (records) {
    records.forEach(function (record) {
      if (record.type === 'attributes') {
        var state = media.states.get(record.target);
        if (state && state.held && sourceChanged(record.target, state)) cancel(state);
        return;
      }
      Array.prototype.forEach.call(record.addedNodes, function (node) {
        discover(node);
        scan(node);
      });
    });
  }) : null;
  function observeRoot(root) {
    if (roots.states.has(root)) return;
    roots.add(root, {});
    root.addEventListener('play', mediaStarted, true);
    root.addEventListener('playing', mediaStarted, true);
    if (suspended && observer) observer.observe(root, { childList: true, subtree: true });
    scan(root);
    discover(root);
  }
  if (typeof MediaElement === 'function') {
    wrapMethod(MediaElement.prototype, 'play', function (original) {
      return function () {
        if (!(this instanceof MediaElement)) return original.apply(this, arguments);
        var state = trackMedia(this);
        if (!suspended) return original.apply(this, arguments);
        if (state.held && sourceChanged(this, state)) cancel(state);
        state.held = true;
        rememberSource(this, state);
        return addWaiter(state);
      };
    });
    ['pause', 'load'].forEach(function (name) {
      wrapMethod(MediaElement.prototype, name, function (original) {
        return function () {
          cancel(media.states.get(this));
          return original.apply(this, arguments);
        };
      });
    });
    ['src', 'srcObject'].forEach(function (name) {
      var d = Object.getOwnPropertyDescriptor(MediaElement.prototype, name);
      if (!d || !d.set || !d.configurable) return;
      var set = d.set;
      Object.defineProperty(MediaElement.prototype, name, Object.assign({}, d, {
        set: function (value) {
          // Validate/assign first: a throwing setter must not cancel playback.
          set.call(this, value);
          cancel(trackMedia(this));
        },
      }));
    });
    observeRoot(document);
    if (window.Element) {
      wrapMethod(window.Element.prototype, 'attachShadow', function (original) {
        return function () {
          var root = original.apply(this, arguments);
          observeRoot(root);
          return root;
        };
      });
    }
  }

  // === State transitions: no polling while the page is active or suspended ===
  function apply(value) {
    value = value === true;
    if (value === suspended) return;
    suspended = value;
    if (suspended) {
      contexts.live(isOpen).forEach(function (ctx) { holdContext(ctx, contexts.states.get(ctx)); });
      // Declarative open roots are made by the parser, not attachShadow().
      discover(document);
      roots.live().forEach(function (root) {
        if (observer) observer.observe(root, { childList: true, subtree: true });
        scan(root);
      });
      media.live().forEach(function (el) { holdMedia(el, media.states.get(el)); });
      return;
    }
    if (observer) observer.disconnect();
    contexts.live(isOpen).forEach(function (ctx) {
      var state = contexts.states.get(ctx);
      if (!state.held) return;
      state.held = false;
      var promise = observeResume(ctx, state, callNative(ctx, 'resume'));
      settle(promise, takeWaiters(state));
    });
    media.live().forEach(function (el) {
      var state = media.states.get(el);
      if (!state.held) return;
      if ((el.ended && !state.waiters.length) || sourceChanged(el, state)) {
        cancel(state);
        return;
      }
      state.held = false;
      settle(callNative(el, 'play'), takeWaiters(state));
    });
  }
  function hasMedia() {
    roots.live().forEach(scan);
    return contexts.live(isOpen).length > 0 || media.live().length > 0;
  }

  // Messages always originate at the top window, even for deep/cross-origin
  // frames. Queries are per request, with bounded lifetime and no cached frame
  // list: detached or navigated frames cannot leave stale media state behind.
  function descendants() {
    var out = [];
    var pending = [window];
    while (pending.length) {
      var parent = pending.pop();
      try {
        for (var i = 0; i < parent.frames.length; i++) {
          var child = parent.frames[i];
          out.push(child);
          pending.push(child);
        }
      } catch (e) {}
    }
    return out;
  }
  function send(target, payload) {
    try {
      var data = {};
      data[controllerName] = payload;
      target.postMessage(data, '*');
    } catch (e) {}
  }
  var sequence = 0;
  var queries = new Map();
  function hasMediaInFrames() {
    if (hasMedia()) return Promise.resolve(true);
    var frames = descendants();
    if (!frames.length) return Promise.resolve(false);
    return new Promise(function (resolve) {
      var id = ++sequence;
      var request = { pending: new Set(frames), finish: function (value) {
        clearTimeout(request.timer);
        queries.delete(id);
        request.pending.clear();
        resolve(value);
      } };
      queries.set(id, request);
      // A sandboxed/scriptless or navigating frame must not hang the Dart call.
      request.timer = setTimeout(function () { request.finish(false); }, 500);
      frames.forEach(function (frame) { send(frame, { type: 'query', id: id }); });
    });
  }
  window.addEventListener('message', function (event) {
    var data = event.data;
    if (!data || typeof data !== 'object' ||
        !Object.prototype.hasOwnProperty.call(data, controllerName)) return;
    var payload = data[controllerName];
    if (!payload || typeof payload !== 'object') return;
    if (!isTop) {
      if (event.source !== window.top) return;
      event.stopImmediatePropagation();
      if (payload.type === 'state') apply(payload.value === true);
      else if (payload.type === 'query') send(window.top, {
        type: 'report', id: payload.id, value: hasMedia(),
      });
      return;
    }
    var source = event.source;
    try { if (!source || source === window || source.top !== window) return; }
    catch (e) { return; }
    event.stopImmediatePropagation();
    if (payload.type === 'hello') send(source, { type: 'state', value: suspended });
    else if (payload.type === 'report') {
      var request = queries.get(payload.id);
      if (!request || !request.pending.delete(source)) return;
      if (payload.value === true) request.finish(true);
      else if (!request.pending.size) request.finish(false);
    }
  }, true);

  Object.defineProperty(window, controllerName, { value: Object.freeze({
    setSuspended: function (value) {
      apply(value === true);
      if (isTop) descendants().forEach(function (frame) {
        send(frame, { type: 'state', value: suspended });
      });
    },
    hasMedia: hasMedia,
    hasMediaInFrames: hasMediaInFrames,
  }) });
  // A COMMITTED native evaluation can precede document-start injection. Wake
  // that one-shot listener now, without polling or waiting for slow resources.
  window.dispatchEvent(new Event(controllerName + '_ready'));
  if (!isTop) send(window.top, { type: 'hello' });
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
    return "(function(){var apply=function(){var c=window['" + controllerName +
           "'];if(c)c.setSuspended(" + (suspended ? "true" : "false") +
           ");};if(window['" + controllerName + "'])apply();else window.addEventListener('" +
           controllerName + "_ready',apply,{once:true});})();";
  }

  // Async function body: WPE's call_async_javascript_function awaits the Promise
  // so this includes media in cross-origin descendant frames as well.
  static std::string HAS_MEDIA_JS_SOURCE(const std::string& controllerName) {
    return "var c=window['" + controllerName +
           "'];if(c)return (await c.hasMediaInFrames())?1:0;"
           "return document.querySelectorAll('audio, video').length>0?1:0;";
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
