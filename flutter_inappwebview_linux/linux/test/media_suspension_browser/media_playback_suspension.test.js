// Real browser regressions for the exact installer shipped to WPE WebKit.
// npm ci && npx playwright install --with-deps chromium webkit
// BROWSER=webkit npm test (default: chromium). Chromium also checks actual GC.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { before, after, beforeEach, afterEach, test } = require('node:test');
const playwright = require('playwright');

const header = fs.readFileSync(path.join(__dirname, '../../plugin_scripts_js/media_playback_suspension_js.h'), 'utf8');
const installer = header.split('return R"JS(')[1].split(')JS";')[0];
const controllerName = '_flutter_inappwebview_media_browser_test';
const engine = process.env.BROWSER || 'chromium';
const deadline = { timeout: 15000 };
let browser, context, page, origin, otherOrigin;
const servers = [];

// Two seconds of silence: native media loading/decoding/autoplay, no sound or
// external fixture/network dependency. Looping prevents end-of-file races.
const wav = Buffer.alloc(44 + 16000 * 2);
wav.write('RIFF', 0); wav.writeUInt32LE(wav.length - 8, 4); wav.write('WAVEfmt ', 8);
wav.writeUInt32LE(16, 16); wav.writeUInt16LE(1, 20); wav.writeUInt16LE(1, 22);
wav.writeUInt32LE(8000, 24); wav.writeUInt32LE(16000, 28);
wav.writeUInt16LE(2, 32); wav.writeUInt16LE(16, 34);
wav.write('data', 36); wav.writeUInt32LE(wav.length - 44, 40);

async function startServer() {
  const server = http.createServer((req, res) => {
    if (req.url.startsWith('/silence.wav')) {
      res.setHeader('Content-Type', 'audio/wav'); res.end(wav);
    } else {
      res.setHeader('Content-Type', 'text/html');
      res.end('<!doctype html><body>Media suspension regression fixture</body>');
    }
  });
  servers.push(server);
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  return `http://127.0.0.1:${server.address().port}`;
}
before(async () => {
  [origin, otherOrigin] = await Promise.all([startServer(), startServer()]);
  browser = await playwright[engine].launch({
    headless: true,
    ...(process.env.BROWSER_EXECUTABLE_PATH ? { executablePath: process.env.BROWSER_EXECUTABLE_PATH } : {}),
    ...(engine === 'chromium' ? { args: ['--autoplay-policy=no-user-gesture-required', '--js-flags=--expose-gc'] } : {}),
  });
});
after(async () => {
  await browser?.close();
  await Promise.all(servers.map(server => new Promise(resolve => {
    server.closeAllConnections(); server.close(resolve);
  })));
});
beforeEach(async () => {
  context = await browser.newContext();
  await context.addInitScript({ content: `
    window.controllerName = ${JSON.stringify(controllerName)};
    window.nativeAudioContext = window.AudioContext;
    window.suspendCalls = 0;
    const nativeSuspend = AudioContext.prototype.suspend;
    AudioContext.prototype.suspend = function() {
      window.suspendCalls++;
      return nativeSuspend.apply(this, arguments);
    };
    // One intentionally uninstrumented frame tests the bounded query timeout.
    if (location.pathname !== '/scriptless') (${installer})('${controllerName}', false);
  ` });
  page = await context.newPage();
  await page.goto(origin);
});
afterEach(async () => { await context?.close(); });

async function suspended() {
  await page.evaluate(() => window[controllerName].setSuspended(true));
}
async function resumed() {
  await page.evaluate(() => window[controllerName].setSuspended(false));
}
async function playingAudio() {
  await page.evaluate(async () => {
    window.audio = new Audio('/silence.wav'); audio.loop = true;
    await audio.play();
  });
}

test('constructor proxies preserve options, aliases, instanceof, subclassing and OfflineAudioContext', deadline, async () => {
  const result = await page.evaluate(async () => {
    class Derived extends AudioContext {}
    const derived = new Derived({ sampleRate: 22050 });
    const ctx = new AudioContext();
    const offline = new OfflineAudioContext(1, 128, 22050);
    const output = {
      derived: derived instanceof Derived && derived instanceof AudioContext,
      native: derived instanceof nativeAudioContext,
      constructor: derived.constructor === Derived && ctx.constructor === AudioContext,
      sampleRate: derived.sampleRate,
      prototype: AudioContext.prototype === nativeAudioContext.prototype,
      name: AudioContext.name === nativeAudioContext.name,
      length: AudioContext.length === nativeAudioContext.length,
      alias: !window.webkitAudioContext || webkitAudioContext === AudioContext,
    };
    window[controllerName].setSuspended(true);
    offline.createGain();
    output.offlineFrames = (await offline.startRendering()).length;
    await derived.close(); await ctx.close();
    return output;
  });
  assert.deepEqual(result, {
    derived: true, native: true, constructor: true, sampleRate: 22050,
    prototype: true, name: true, length: true, alias: true, offlineFrames: 128,
  });
});

test('constructor-only running contexts are suspended and resumed', deadline, async () => {
  await page.evaluate(async () => { window.ctx = new AudioContext(); await ctx.resume(); });
  await suspended();
  await page.waitForFunction(() => ctx.state === 'suspended');
  assert.equal(await page.evaluate(() => window[controllerName].hasMedia()), true);
  await resumed();
  await page.waitForFunction(() => ctx.state === 'running');
});

test('a silent audio graph stops advancing time while held and advances again on resume', deadline, async () => {
  await page.evaluate(async () => {
    window.ctx = new AudioContext();
    const gain = ctx.createGain(); gain.gain.value = 0; gain.connect(ctx.destination);
    const oscillator = ctx.createOscillator(); oscillator.connect(gain); oscillator.start();
    await ctx.resume();
  });
  await page.waitForFunction(() => ctx.currentTime > 0.02);
  await suspended();
  await page.waitForFunction(() => ctx.state === 'suspended');
  const stoppedAt = await page.evaluate(() => ctx.currentTime);
  await page.waitForTimeout(100);
  assert.equal(await page.evaluate(() => ctx.currentTime), stoppedAt);
  await resumed();
  await page.waitForFunction(stoppedAt => ctx.currentTime > stoppedAt + 0.02, stoppedAt);
});

test('an in-flight native resume and rapid hide/show/hide cannot escape suspension', deadline, async () => {
  await page.evaluate(async () => {
    window.ctx = new AudioContext(); await ctx.suspend();
    window.resumePromise = ctx.resume();
    window[controllerName].setSuspended(true);
  });
  await page.waitForFunction(() => ctx.state === 'suspended');
  // Let a delayed native transition happen, rather than inspecting only the
  // synchronous state immediately after calling suspend().
  await page.waitForTimeout(100);
  assert.equal(await page.evaluate(() => ctx.state), 'suspended');
  await resumed();
  await page.evaluate(() => resumePromise);
  await page.waitForFunction(() => ctx.state === 'running');
  await suspended();
  await page.waitForFunction(() => ctx.state === 'suspended');
  await page.evaluate(() => {
    window[controllerName].setSuspended(false);
    window[controllerName].setSuspended(true);
  });
  await page.waitForTimeout(100);
  await page.waitForFunction(() => ctx.state === 'suspended');
});

test('large graphs coalesce native suspend requests', deadline, async () => {
  const count = await page.evaluate(async () => {
    window[controllerName].setSuspended(true);
    window.ctx = new AudioContext();
    for (let i = 0; i < 1000; i++) { ctx.createGain(); void ctx.destination; }
    return suspendCalls;
  });
  assert.ok(count <= 1, `one pending suspend is enough, got ${count}`);
  await page.waitForFunction(() => ctx.state === 'suspended');
});

test('page suspend/close wins over deferred resume; closed resume rejects immediately', deadline, async () => {
  const result = await page.evaluate(async () => {
    window.ctx = new AudioContext(); await ctx.resume();
    window[controllerName].setSuspended(true);
    const waiting = ctx.resume().then(() => 'resolved', e => e.name);
    await ctx.suspend();
    const cancelled = await waiting;
    window[controllerName].setSuspended(false);
    const state = ctx.state;
    await ctx.close();
    window[controllerName].setSuspended(true);
    const closed = await ctx.resume().then(() => 'resolved', e => e.name);
    return { cancelled, state, closed };
  });
  assert.deepEqual(result, { cancelled: 'AbortError', state: 'suspended', closed: 'InvalidStateError' });
});

for (const operation of ['pause', 'load', 'src', 'srcObject', 'setAttribute']) {
  test(`${operation} cancels a deferred play and prevents a later restart`, deadline, async () => {
    await playingAudio();
    await suspended();
    assert.equal(await page.evaluate(() => audio.paused), true);
    const rejection = await page.evaluate(async operation => {
      const waiting = audio.play().then(() => 'resolved', e => e.name);
      if (operation === 'src') audio.src = '/silence.wav?new';
      else if (operation === 'srcObject') audio.srcObject = null;
      else if (operation === 'setAttribute') audio.setAttribute('src', '/silence.wav?attribute');
      else audio[operation]();
      return await waiting;
    }, operation);
    assert.equal(rejection, 'AbortError');
    await resumed();
    await page.waitForTimeout(50);
    assert.equal(await page.evaluate(() => audio.paused), true);
  });
}

test('load then play is not cancelled by an old queued emptied event', deadline, async () => {
  await playingAudio();
  await suspended();
  await page.evaluate(() => {
    audio.load();
    window.playPromise = audio.play();
  });
  await page.waitForTimeout(50);
  await resumed();
  await page.evaluate(() => playPromise);
  assert.equal(await page.evaluate(() => audio.paused), false);
});

test('a source attribute change followed by play in the same job cancels only the old request', deadline, async () => {
  await playingAudio();
  await suspended();
  await page.evaluate(() => {
    window.oldPlay = audio.play().then(() => 'resolved', e => e.name);
    audio.setAttribute('src', '/silence.wav?replacement');
    window.newPlay = audio.play();
  });
  assert.equal(await page.evaluate(() => oldPlay), 'AbortError');
  await resumed();
  await page.evaluate(() => newPlay);
  assert.equal(await page.evaluate(() => audio.paused), false);
});

test('an explicit deferred play can replay an ended media element', deadline, async () => {
  await playingAudio();
  await page.evaluate(() => { audio.loop = false; audio.currentTime = audio.duration; });
  await page.waitForFunction(() => audio.ended);
  await suspended();
  await page.evaluate(() => { window.playPromise = audio.play(); });
  await resumed();
  await page.evaluate(() => playPromise);
  assert.equal(await page.evaluate(() => audio.paused), false);
});

for (const mode of ['open', 'closed']) {
  for (const initiallySuspended of [false, true]) {
    test(`${mode} shadow autoplay is held (${initiallySuspended ? 'created while held' : 'already playing'})`, deadline, async () => {
      if (initiallySuspended) await suspended();
      await page.evaluate(mode => {
        const host = document.createElement('div'); document.body.append(host);
        const root = host.attachShadow({ mode });
        window.audio = document.createElement('audio');
        audio.autoplay = true; audio.loop = true; audio.src = '/silence.wav';
        root.append(audio);
      }, mode);
      if (!initiallySuspended) {
        await page.waitForFunction(() => audio.readyState >= 2 && !audio.paused);
        await suspended();
      }
      await page.waitForFunction(() => audio.readyState >= 2 && audio.paused);
      assert.equal(await page.evaluate(() => window[controllerName].hasMedia()), true);
      await resumed();
      await page.waitForFunction(() => !audio.paused);
    });
  }
}

test('declarative open shadows are discovered at suspension', deadline, async () => {
  await page.evaluate(() => {
    const host = document.createElement('div'); document.body.append(host);
    host.setHTMLUnsafe('<div><template shadowrootmode="open"><audio autoplay loop src="/silence.wav"></audio></template></div>');
    window.audio = host.firstElementChild.shadowRoot.querySelector('audio');
  });
  await page.waitForFunction(() => audio.readyState >= 2 && !audio.paused);
  await suspended();
  await page.waitForFunction(() => audio.paused);
  await resumed();
  await page.waitForFunction(() => !audio.paused);
});

test('child-only media is queried through nested cross-origin frames and removed frames do not stick', deadline, async () => {
  const childLoaded = page.waitForEvent('framenavigated', { predicate: frame => frame.url() === otherOrigin + '/' });
  await page.evaluate(url => {
    const frame = document.createElement('iframe'); frame.src = url; document.body.append(frame);
  }, otherOrigin);
  const childFrame = await childLoaded;
  const deepLoaded = page.waitForEvent('framenavigated', { predicate: frame => frame.url() === origin + '/deep' });
  await childFrame.evaluate(url => {
    const frame = document.createElement('iframe'); frame.src = url; document.body.append(frame);
  }, origin + '/deep');
  const deep = await deepLoaded;
  await deep.evaluate(async () => { window.ctx = new AudioContext(); await ctx.resume(); });
  await suspended();
  await deep.waitForFunction(() => ctx.state === 'suspended');
  assert.equal(await page.evaluate(() => window[controllerName].hasMedia()), false);
  assert.equal(await page.evaluate(() => window[controllerName].hasMediaInFrames()), true);
  await deep.goto(origin + '/replacement');
  assert.equal(await page.evaluate(() => window[controllerName].hasMediaInFrames()), false);
  await deep.evaluate(() => { window.ctx = new AudioContext(); ctx.resume().catch(() => {}); });
  assert.equal(await page.evaluate(() => window[controllerName].hasMediaInFrames()), true);
  await page.evaluate(() => document.querySelector('iframe').remove());
  assert.equal(await page.evaluate(() => window[controllerName].hasMediaInFrames()), false);
});

test('new frames synchronize with a suspended top even with a stale initial script', deadline, async () => {
  await suspended();
  const loaded = page.waitForEvent('framenavigated', { predicate: frame => frame.url() === otherOrigin + '/late' });
  await page.evaluate(url => {
    const frame = document.createElement('iframe'); frame.src = url; document.body.append(frame);
  }, otherOrigin + '/late');
  const child = await loaded;
  await child.evaluate(() => { window.ctx = new AudioContext(); ctx.resume().catch(() => {}); });
  await child.waitForFunction(() => ctx.state === 'suspended');
  await resumed();
  await child.waitForFunction(() => ctx.state === 'running');
});

test('duplicate shared bootstraps are idempotent and popup state is independent', deadline, async () => {
  await page.evaluate(async () => { window.ctx = new AudioContext(); await ctx.resume(); });
  await suspended();
  const unchanged = await page.evaluate(installer => {
    const constructor = AudioContext;
    const controller = window[controllerName];
    // Both parent and popup registrations can live in one user-content manager.
    eval(`(${installer})('${controllerName}', false);`);
    return constructor === AudioContext && controller === window[controllerName];
  }, installer);
  assert.equal(unchanged, true);
  const opened = context.waitForEvent('page');
  await page.evaluate(url => window.open(url), otherOrigin + '/popup');
  const popup = await opened;
  await popup.waitForLoadState();
  await popup.evaluate(async () => { window.ctx = new AudioContext(); await ctx.resume(); });
  assert.equal(await popup.evaluate(() => ctx.state), 'running');
  assert.equal(await page.evaluate(() => ctx.state), 'suspended');
  await resumed();
  await page.waitForFunction(() => ctx.state === 'running');
  await popup.close();
});

test('a commit update queued before bootstrap wakes at document start without waiting for load completion', deadline, async () => {
  await page.goto(origin + '/scriptless');
  await page.evaluate(() => {
    window.addEventListener(controllerName + '_ready', () => {
      window[controllerName].setSuspended(true);
    }, { once: true });
  });
  await page.evaluate(installer => {
    eval(`(${installer})('${controllerName}', false);`);
    window.ctx = new AudioContext();
  }, installer);
  await page.waitForFunction(() => ctx.state === 'suspended');
  await resumed();
  await page.waitForFunction(() => ctx.state === 'running');
});

test('missing frame controllers time out, and concurrent queries settle independently', deadline, async () => {
  const loaded = page.waitForEvent('framenavigated', { predicate: frame => frame.url() === otherOrigin + '/scriptless' });
  await page.evaluate(url => {
    const frame = document.createElement('iframe'); frame.src = url; document.body.append(frame);
  }, otherOrigin + '/scriptless');
  await loaded;
  const values = await page.evaluate(() => Promise.all([
    window[controllerName].hasMediaInFrames(), window[controllerName].hasMediaInFrames(),
  ]));
  assert.deepEqual(values, [false, false]);
});

test('abandoned held media can actually be garbage collected', { ...deadline, skip: engine !== 'chromium' }, async () => {
  await suspended();
  await page.evaluate(() => {
    window.refs = [];
    for (let i = 0; i < 100; i++) {
      const el = new Audio(); el.play().catch(() => {}); refs.push(new WeakRef(el));
    }
  });
  // Dereferencing itself keeps objects alive until the next JS job. GC and
  // inspection therefore use separate evaluations, not one synchronous loop.
  let retained;
  for (let i = 0; i < 10; i++) {
    await page.evaluate(() => gc());
    retained = await page.evaluate(() => refs.filter(ref => ref.deref()).length);
    if (retained === 0) break;
  }
  assert.equal(retained, 0, 'controller state must not own abandoned media');
  assert.equal(await page.evaluate(() => window[controllerName].hasMedia()), false);
});
