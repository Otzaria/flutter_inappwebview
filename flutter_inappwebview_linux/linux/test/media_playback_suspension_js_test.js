// Behaviour of MediaPlaybackSuspensionJS (setAllMediaPlaybackSuspended on Linux)
// against a mocked DOM: a top frame with a child frame and a grandchild frame.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const header = fs.readFileSync(
  path.join(__dirname, '..', 'plugin_scripts_js', 'media_playback_suspension_js.h'),
  'utf8',
);
const rawStart = header.indexOf('return R"JS(');
const rawEnd = header.indexOf(')JS";', rawStart);
assert.notEqual(rawStart, -1, 'installer raw string should exist');
assert.notEqual(rawEnd, -1, 'installer raw string should be closed');
const installer = header.slice(rawStart + 'return R"JS('.length, rawEnd);
assert.match(installer, /^\(function \(controllerName, initiallySuspended\)/);
assert.match(installer, /\}\)$/);

const CONTROLLER = '_flutter_inappwebview_media_0123456789abcdef';
const flush = () => new Promise((resolve) => setImmediate(resolve));
let activeWindow;

// A WeakRef whose target can be "collected" by the test.
class TestWeakRef {
  constructor(target) {
    this.target = target;
  }
  deref() {
    return this.target && this.target.collected ? undefined : this.target;
  }
}

function makeFrame(name, parent) {
  const calls = [];
  const documentListeners = [];
  const messageListeners = [];
  const otherListeners = [];
  const documentMedia = [];

  class BaseAudioContext {
    constructor() {
      this.state = 'running';
      this.listeners = [];
    }
    addEventListener(type, listener) {
      if (type === 'statechange') this.listeners.push(listener);
    }
    changeState(state) {
      this.state = state;
      this.listeners.forEach((listener) => listener({ target: this }));
    }
    get destination() {
      return { context: this };
    }
    createGain() {
      return { gain: 1 };
    }
    createOscillator() {
      return { type: 'sine' };
    }
  }
  class AudioContext extends BaseAudioContext {
    resume() {
      calls.push(['resume', this.id]);
      if (this.state === 'closed') return Promise.reject(new Error('closed'));
      return new Promise((resolve) => setImmediate(() => {
        if (this.state !== 'closed') this.changeState('running');
        resolve();
      }));
    }
    suspend() {
      calls.push(['suspend', this.id]);
      return new Promise((resolve) => setImmediate(() => {
        if (this.state !== 'closed') this.changeState('suspended');
        resolve();
      }));
    }
    close() {
      this.changeState('closed');
      return Promise.resolve();
    }
  }
  class OfflineAudioContext extends BaseAudioContext {
    suspend(time) {
      calls.push(['offline-suspend', time]);
      return Promise.resolve();
    }
  }
  class HTMLMediaElement {
    constructor(id, inDocument) {
      this.id = id;
      this.paused = true;
      this.listeners = [];
      if (inDocument) documentMedia.push(this);
    }
    addEventListener(type, listener) {
      this.listeners.push({ type, listener });
    }
    getAttribute() { return null; }
    play() {
      calls.push(['play', this.id]);
      this.paused = false;
      this.firePlay();
      return Promise.resolve();
    }
    pause() {
      calls.push(['pause', this.id]);
      this.paused = true;
    }
    load() { this.paused = true; }
    firePlay() {
      const listeners = documentMedia.includes(this) ? documentListeners : [];
      [...listeners, ...this.listeners]
        .filter((l) => l.type === 'play')
        .forEach((l) => l.listener({ target: this }));
    }
  }

  const win = {
    name,
    BaseAudioContext,
    AudioContext,
    OfflineAudioContext,
    HTMLMediaElement,
    frames: [],
    addEventListener(type, listener, capture) {
      if (type === 'message') messageListeners.push({ listener, capture });
      else otherListeners.push({ type, listener });
    },
    dispatchEvent(event) {
      otherListeners.filter(l => l.type === event.type).forEach(l => l.listener(event));
    },
    postMessage(data) {
      pending.push({ target: win, data: structuredClone(data), source: activeWindow || win.top });
    },
  };
  win.window = win;
  win.top = parent ? parent.top : win;
  if (parent) parent.frames.push(win);

  const document = {
    addEventListener(type, listener, capture) {
      documentListeners.push({ type, listener, capture });
    },
    querySelectorAll(selector) {
      assert.ok(selector === 'audio, video' || selector === '*');
      return documentMedia.slice();
    },
  };

  const sandbox = { window: win, document, Event, DOMException, WeakRef: TestWeakRef, setTimeout, clearTimeout };
  vm.createContext(sandbox);
  const install = (suspended) => {
    activeWindow = win;
    try { vm.runInContext(`(${installer})('${CONTROLLER}', ${suspended});`, sandbox); }
    finally { activeWindow = undefined; }
  };

  return {
    win,
    calls,
    messageListeners,
    install,
    controller: () => win[CONTROLLER],
    deliver(event) {
      let stopped = false;
      const e = { ...event, stopImmediatePropagation: () => { stopped = true; } };
      activeWindow = win;
      try {
        for (const { listener } of messageListeners) {
          if (stopped) break;
          listener(e);
        }
      } finally { activeWindow = undefined; }
    },
  };
}

let pending = [];
async function deliverPending(frames) {
  while (pending.length) {
    const batch = pending;
    pending = [];
    for (const msg of batch) {
      frames.find((f) => f.win === msg.target).deliver(msg);
    }
  }
  await flush();
}

function newContext(frame, id) {
  const ctx = new frame.win.AudioContext();
  ctx.id = id;
  return ctx;
}

// A promise that never settles ends the process early: fail unless the end is reached.
process.exitCode = 1;

(async () => {
  const top = makeFrame('top', null);
  const child = makeFrame('child', top.win);
  const grandchild = makeFrame('grandchild', child.win);
  const frames = [top, child, grandchild];

  const NativeAudioContext = top.win.AudioContext;
  const nativeResume = top.win.AudioContext.prototype.resume;
  frames.forEach((f) => f.install(false));

  // Constructor proxies preserve native prototypes, aliases and subclassing.
  assert.notEqual(top.win.AudioContext, NativeAudioContext);
  assert.equal(top.win.AudioContext.prototype, NativeAudioContext.prototype);
  class DerivedContext extends top.win.AudioContext {}
  const derived = new DerivedContext();
  assert.ok(derived instanceof DerivedContext);
  assert.ok(derived instanceof top.win.AudioContext);
  assert.equal(derived.constructor, DerivedContext);
  await derived.close();
  assert.notEqual(top.win.AudioContext.prototype.resume, nativeResume);
  assert.equal(top.win.AudioContext.prototype.resume.name, 'resume');
  assert.deepEqual(Object.keys(top.win).filter((k) => k.startsWith('_flutter')), []);

  // Installing twice is a no-op.
  const wrappedResume = top.win.AudioContext.prototype.resume;
  top.install(true);
  assert.equal(top.win.AudioContext.prototype.resume, wrappedResume);

  // Page activity before suspension.
  const topCtx = newContext(top, 'top-ctx');
  topCtx.createGain();
  const childCtx = newContext(child, 'child-ctx');
  void childCtx.destination;
  const deepCtx = newContext(grandchild, 'deep-ctx');
  deepCtx.createOscillator();
  const pageSuspendedCtx = newContext(top, 'page-suspended');
  pageSuspendedCtx.createGain();
  await pageSuspendedCtx.suspend();
  const offline = new top.win.OfflineAudioContext();
  offline.createGain();

  const domVideo = new top.win.HTMLMediaElement('dom-video', true);
  await domVideo.play();
  const detachedAudio = new child.win.HTMLMediaElement('detached-audio', false);
  await detachedAudio.play();
  const pausedVideo = new top.win.HTMLMediaElement('paused-video', true);
  assert.equal(top.controller().hasMedia(), true);

  // === Suspend ===
  frames.forEach((f) => (f.calls.length = 0));
  top.controller().setSuspended(true);
  await deliverPending(frames);

  assert.equal(topCtx.state, 'suspended');
  assert.equal(childCtx.state, 'suspended', 'child frame is reached through postMessage');
  assert.equal(deepCtx.state, 'suspended', 'grandchild frame is reached too');
  assert.equal(offline.state, 'running', 'OfflineAudioContext is not touched');
  assert.equal(domVideo.paused, true);
  assert.equal(detachedAudio.paused, true, 'media outside the document is tracked through play()');
  assert.deepEqual(top.calls.filter((c) => c[1] === 'page-suspended'), []);
  assert.deepEqual(top.calls.filter((c) => c[0] === 'offline-suspend'), []);

  // The page cannot restart playback while suspended.
  let resumeSettled = false;
  const pendingResume = topCtx.resume().then(() => (resumeSettled = true));
  let playSettled = false;
  const pendingPlay = domVideo.play().then(() => (playSettled = true));
  await flush();
  assert.equal(topCtx.state, 'suspended');
  assert.equal(domVideo.paused, true);
  assert.equal(resumeSettled, false);
  assert.equal(playSettled, false);

  // New contexts and autoplay are caught too.
  const lateCtx = newContext(child, 'late-ctx');
  lateCtx.createGain();
  await flush();
  assert.equal(lateCtx.state, 'suspended');
  const autoplay = new top.win.HTMLMediaElement('autoplay', true);
  autoplay.paused = false;
  autoplay.firePlay();
  assert.equal(autoplay.paused, true);

  // What the page stops itself while suspended stays stopped.
  const stoppedAudio = new child.win.HTMLMediaElement('stopped-audio', false);
  const stoppedPlay = stoppedAudio.play();
  stoppedAudio.pause();
  await assert.rejects(stoppedPlay, { name: 'AbortError' });
  const closedCtx = newContext(top, 'closed-ctx');
  closedCtx.createGain();
  await closedCtx.close();
  const changedMind = newContext(top, 'changed-mind');
  changedMind.createGain();
  const abandonedResume = changedMind.resume();
  const abandonedCheck = assert.rejects(abandonedResume, { name: 'AbortError' });
  await changedMind.suspend();
  await abandonedCheck;

  // Only window.top may change the state, and the page never sees the message.
  let pageSawMessage = false;
  child.win.addEventListener('message', () => (pageSawMessage = true));
  child.deliver({ data: { [CONTROLLER]: { type: 'state', value: false } }, source: grandchild.win });
  assert.equal(childCtx.state, 'suspended', 'a message from another frame is ignored');
  assert.equal(pageSawMessage, true, 'non-controller messages reach the page');
  pageSawMessage = false;
  child.deliver({ data: { [CONTROLLER]: { type: 'state', value: true } }, source: top.win });
  assert.equal(pageSawMessage, false, 'controller messages are hidden from the page');

  // === Resume ===
  frames.forEach((f) => (f.calls.length = 0));
  top.controller().setSuspended(false);
  await deliverPending(frames);
  await pendingResume;
  await pendingPlay;

  assert.equal(resumeSettled, true, "the page's deferred resume() settles");
  assert.equal(playSettled, true, "the page's deferred play() settles");
  assert.equal(topCtx.state, 'running');
  assert.equal(childCtx.state, 'running');
  assert.equal(deepCtx.state, 'running');
  assert.equal(lateCtx.state, 'running');
  assert.equal(pageSuspendedCtx.state, 'suspended', 'a context the page suspended stays suspended');
  assert.equal(closedCtx.state, 'closed');
  assert.equal(changedMind.state, 'suspended', 'suspend() after a deferred resume() wins');
  assert.equal(domVideo.paused, false);
  assert.equal(detachedAudio.paused, false);
  assert.equal(autoplay.paused, false);
  assert.equal(pausedVideo.paused, true, 'media that was not playing is not started');
  assert.equal(stoppedAudio.paused, true);

  // Not suspended: the page's own calls go straight through.
  await topCtx.suspend();
  await topCtx.resume();
  assert.equal(topCtx.state, 'running');

  // Documents created while suspended start suspended.
  const late = makeFrame('late', null);
  late.install(true);
  const ctx = newContext(late, 'new-doc-ctx');
  void ctx.destination;
  await flush();
  assert.equal(ctx.state, 'suspended');
  const el = new late.win.HTMLMediaElement('new-doc-media', true);
  let started = false;
  const deferred = el.play().then(() => (started = true));
  await flush();
  assert.equal(el.paused, true);
  late.controller().setSuspended(false);
  await deferred;
  await flush();
  assert.equal(started, true);
  assert.equal(ctx.state, 'running');

  // A resume already in flight cannot escape a subsequent suspension.
  const racing = makeFrame('racing', null);
  racing.install(false);
  const racingCtx = newContext(racing, 'racing');
  await racingCtx.suspend();
  const originalResume = racingCtx.resume();
  racing.controller().setSuspended(true);
  await originalResume;
  await flush();
  assert.equal(racingCtx.state, 'suspended');
  racing.controller().setSuspended(false);
  await flush();
  assert.equal(racingCtx.state, 'running');

  // Constructor-only contexts are held too, and repeated accesses do not
  // enqueue duplicate native suspends while the first suspend is in flight.
  const constructorOnly = newContext(racing, 'constructor-only');
  racing.calls.length = 0;
  racing.controller().setSuspended(true);
  constructorOnly.createGain();
  constructorOnly.createOscillator();
  void constructorOnly.destination;
  await flush();
  assert.equal(constructorOnly.state, 'suspended');
  assert.equal(racing.calls.filter(c => c[0] === 'suspend' && c[1] === 'constructor-only').length, 1);

  // load(), like pause(), cancels a deferred play instead of restarting it
  // with a different resource when the app resumes.
  const resetMedia = new racing.win.HTMLMediaElement('reset', false);
  const resetPlay = resetMedia.play();
  resetMedia.load();
  await assert.rejects(resetPlay, { name: 'AbortError' });
  racing.controller().setSuspended(false);
  await flush();
  assert.equal(resetMedia.paused, true);

  // A child-only context must be visible to the top's asynchronous query.
  const emptyTop = makeFrame('empty-top', null);
  const mediaChild = makeFrame('media-child', emptyTop.win);
  const queryFrames = [emptyTop, mediaChild];
  queryFrames.forEach(f => f.install(false));
  const onlyChildCtx = newContext(mediaChild, 'only-child');
  assert.equal(emptyTop.controller().hasMedia(), false);
  const query = emptyTop.controller().hasMediaInFrames();
  await deliverPending(queryFrames);
  assert.equal(await query, true);
  await onlyChildCtx.close();
  const emptyQuery = emptyTop.controller().hasMediaInFrames();
  await deliverPending(queryFrames);
  assert.equal(await emptyQuery, false);
  emptyTop.win.frames.length = 0;
  assert.equal(await emptyTop.controller().hasMediaInFrames(), false);

  // Objects abandoned while held are weakly owned as well.
  const weakHeld = makeFrame('weak-held', null);
  weakHeld.install(true);
  const abandonedContext = newContext(weakHeld, 'abandoned');
  const abandonedMedia = new weakHeld.win.HTMLMediaElement('abandoned', false);
  abandonedMedia.play().catch(() => {});
  await flush();
  abandonedContext.collected = true;
  abandonedMedia.collected = true;
  assert.equal(weakHeld.controller().hasMedia(), false);
  weakHeld.calls.length = 0;
  weakHeld.controller().setSuspended(false);
  assert.deepEqual(weakHeld.calls, []);

  // Collected and closed objects are dropped: nothing is kept alive or reported.
  const gc = makeFrame('gc', null);
  gc.install(false);
  const many = [];
  for (let i = 0; i < 200; i++) {
    const c = newContext(gc, `gc-${i}`);
    c.createGain();
    many.push(c);
  }
  assert.equal(gc.controller().hasMedia(), true);
  many.forEach((c, i) => (i % 2 ? (c.collected = true) : c.close()));
  assert.equal(gc.controller().hasMedia(), false);

  console.log('media_playback_suspension_js_test: ok');
  process.exitCode = 0;
})().catch((error) => {
  console.error(error);
  process.exit(1);
});
