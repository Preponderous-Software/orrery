// Smoke test for the browser build in headless Chromium (SwiftShader WebGL 2).
//
//   node web/smoke/smoke.cjs http://127.0.0.1:8080/ OUT_DIR [--phone]
//
// Loads the page, waits for the solar system, and checks that frames keep
// coming (it prints the frame rate), that the frame is drawn (bodies, orbits,
// asteroids and labels, and lit pixels on screen), that a drag orbits the
// camera, that zooming works (the wheel on the desktop, a two-finger pinch on
// the phone) and that the toolbar changes the focus. The first-run hint shows
// and a drag dismisses it; on the phone the ... button unfolds the date box. Then it boards the ship
// from the toolbar and flies it with the on-screen controls (the throttle lever,
// the stick, a drive button, Land and Stop) and leaves again. Last, the
// Missions sheet: it lists the missions with a best time (loaded as the page
// loads saved records), starts one in the ship, and Abandon ends it.
// Screenshots go to OUT_DIR.
// --phone uses Playwright's iPhone 13 profile (touch, 390x664, DPR 3).
//
// The harness (the command line, Chromium, page-error capture, opening the
// page and the status) is the Strata web kit's smoke/, vendored in
// web/strata-kit/smoke/ (web/strata-kit/SOURCES). The checks, their words and
// the loading shell's checks are orrery's own.
const fs = require('fs');
const path = require('path');
const { startSmoke } = require('../strata-kit/smoke/service.cjs');

function check(ok, what) {
  if (!ok) throw new Error('FAIL: ' + what);
  console.log('ok   ' + what);
}

// Fraction of pixels in a PNG brighter than the background, worked out in the
// page (a 2D canvas decodes the PNG; no image library needed here).
async function litFraction(page, png) {
  return page.evaluate(async (b64) => {
    const img = new Image();
    img.src = 'data:image/png;base64,' + b64;
    await img.decode();
    const c = document.createElement('canvas');
    c.width = img.width; c.height = img.height;
    const g = c.getContext('2d');
    g.drawImage(img, 0, 0);
    const d = g.getImageData(0, 0, c.width, c.height).data;
    let lit = 0;
    for (let i = 0; i < d.length; i += 4) if (d[i] + d[i + 1] + d[i + 2] > 60) lit++;
    return lit / (d.length / 4);
  }, png.toString('base64'));
}

async function shot(page, name) {
  const file = smoke.pathFor(name + '.png');
  // A clipped page screenshot: an element screenshot waits for the element to
  // be "stable" across animation frames, which a busy WebGL page may never be.
  const box = await page.locator('canvas#canvas').boundingBox();
  await page.evaluate(() => window.orrery.hold(1));
  await page.waitForTimeout(300);
  let png;
  for (let attempt = 1; ; attempt++) {
    try {
      png = await page.screenshot({ path: file, clip: box, timeout: 30000 });
      break;
    } catch (e) {
      if (attempt >= 3) throw e;
      console.log('(screenshot retry ' + attempt + ': ' + String(e).split('\n')[0] + ')');
    }
  }
  await page.evaluate(() => window.orrery.hold(0));
  return png;
}

let smoke;

(async () => {
  smoke = await startSmoke({
    playwright: require('playwright'),
    game: 'orrery',
    usage: 'usage: node web/smoke/smoke.cjs URL OUT_DIR [--phone]',
    chromiumArgs: ['--use-gl=angle', '--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'],
    userAgentTag: null,                                // Playwright's own user agent
    consoleErrorPrefix: '',                            // console errors as they are
    readyPredicate: () => window.orreryReady === true,
    readyTimeoutMs: 120000,
    statusParse: (s) => s,                             // window.orrery.status() is an object
  });
  const { page, context, phone, outDir: out, errors, status } = smoke;
  if (process.env.ORRERY_SMOKE_VERBOSE) page.on('console', (m) => console.log('page: ' + m.text()));
  try {
    // 'commit': the page's main loop keeps the load event from ever mattering.
    await smoke.open();
    await page.waitForFunction(() => { const r = document.querySelector('.sk-loader'); return r && r.hidden; }, null, { timeout: 10000 });
    check(await page.evaluate(() => StrataLoader.state === 'done'), 'the loading shell showed and is gone');
    await page.waitForFunction(() => window.orrery.status().frames > 5, null, { timeout: 60000 });

    // Frame rate: frames counted by the C++ loop over three seconds.
    const a = await status();
    const t0 = Date.now();
    await page.waitForTimeout(3000);
    const b = await status();
    const fps = ((b.frames - a.frames) * 1000) / (Date.now() - t0);
    console.log(`frame rate: ${fps.toFixed(1)} fps (${b.width}x${b.height} device pixels, ${phone ? 'phone' : 'desktop'})`);
    fs.writeFileSync(path.join(out, 'fps.txt'), fps.toFixed(1) + '\n');
    check(fps > 1, 'frames keep coming (' + fps.toFixed(1) + ' fps)');
    check(b.width > 100 && b.height > 100, `the canvas is drawn at its page size (${b.width}x${b.height})`);
    check(b.spheres >= 38 && b.points > 1000 && b.lineVertices > 1000 && b.labelCount >= 2,
      `the frame holds the solar system (${b.spheres} spheres, ${b.points} points, ${b.lineVertices} line vertices, ${b.labelCount} labels)`);
    check(b.firstDate <= '1980-01-01' && b.lastDate >= '2069-12-31', `date range ${b.firstDate} .. ${b.lastDate}`);

    check(await page.locator('#hint').isVisible(), 'the first-run hint shows');
    const first = await shot(page, 'overview');
    // The time display moves on every second, so the input checks below run
    // paused: then only the input itself can change the frame.
    await page.evaluate(() => window.orrery.key(44, 0));  // Space
    await page.waitForFunction(() => window.orrery.status().paused === true);
    await page.waitForTimeout(500);
    const still = await shot(page, 'paused');
    check((await shot(page, 'paused-again')).equals(still), 'paused, the frame holds still');
    const lit = await litFraction(page, first);
    check(lit > 0.002, 'the canvas is not blank (lit ' + lit.toFixed(4) + ')');

    // Orbit: drag across the canvas (mouse, or one finger on the phone).
    const box = await page.locator('canvas#canvas').boundingBox();
    const cx = box.x + box.width / 2, cy = box.y + box.height / 2;
    let cdp = null;
    const touch = async (type, points) => {
      await cdp.send('Input.dispatchTouchEvent', { type, touchPoints: points.map(([x, y], id) => ({ x, y, id })) });
    };
    if (phone) {
      cdp = await context.newCDPSession(page);
      await touch('touchStart', [[cx - 80, cy]]);
      for (let i = 1; i <= 10; i++) await touch('touchMove', [[cx - 80 + i * 16, cy + i * 4]]);
      await touch('touchEnd', []);
    } else {
      await page.mouse.move(cx - 150, cy);
      await page.mouse.down();
      for (let i = 1; i <= 10; i++) await page.mouse.move(cx - 150 + i * 30, cy + i * 6);
      await page.mouse.up();
    }
    await page.waitForTimeout(300);
    const turned = await shot(page, 'orbited');
    check(!turned.equals(still), 'a drag orbits the camera (the frame changed)');
    check(!(await page.locator('#hint').isVisible()) && await page.evaluate(() => localStorage.getItem('orrery.hint')) === '1',
      'the first drag dismisses the hint, and the browser remembers it');
    if (phone) {
      check(!(await page.locator('#date').isVisible()), 'on a phone the date box starts folded away');
      await page.locator('#more').click();
      check(await page.locator('#date').isVisible() && await page.locator('#orbits').isVisible() && await page.locator('#help').isVisible(),
        'the ... button brings the date box, Orbits and Help back');
      await page.locator('#help').click();
      check(await page.locator('#hint').isVisible(), 'on a touch screen Help shows the hint card');
      await page.locator('#help').click();
      await page.locator('#more').click();
    }

    // Zoom: the wheel, or a two-finger pinch outwards.
    const before = await shot(page, 'before-zoom');
    if (phone) {
      await touch('touchStart', [[cx - 20, cy], [cx + 20, cy]]);
      for (let i = 1; i <= 10; i++) await touch('touchMove', [[cx - 20 - i * 10, cy], [cx + 20 + i * 10, cy]]);
      await touch('touchEnd', []);
    } else {
      await page.mouse.move(cx, cy);
      for (let i = 0; i < 5; i++) await page.mouse.wheel(0, -100);
    }
    await page.waitForTimeout(300);
    const zoomed = await shot(page, 'zoomed');
    check(!zoomed.equals(before), (phone ? 'a pinch' : 'the wheel') + ' zooms (the frame changed)');

    // The toolbar: next body, then pick Saturn from the list.
    const focus0 = (await status()).focus;
    await page.locator('#next').click();
    check((await status()).focus !== focus0, 'the toolbar\'s next button changes the focus');
    const saturn = await page.evaluate(() => {
      for (let i = 0; i < window.orrery.count(); i++) if (window.orrery.name(i) === 'Saturn') return i;
      return -1;
    });
    await page.locator('#body').selectOption(String(saturn));
    await page.waitForTimeout(500);
    const s = await status();
    check(s.focusName === 'Saturn', 'the body list focuses Saturn');
    await shot(page, 'saturn');
    await page.evaluate(() => window.orrery.hold(1));
    await page.waitForTimeout(200);
    await page.screenshot({ path: path.join(out, 'page.png') });
    await page.evaluate(() => window.orrery.hold(0));

    // The ship: board from the toolbar. Its on-screen controls show at once on
    // a touch screen; on the desktop only after the Joystick toggle.
    await page.locator('#ship').click();
    await page.waitForFunction(() => window.orrery.status().ship === true, null, { timeout: 10000 });
    await page.waitForFunction(() => window.orrery.status().shipTriangles > 0, null, { timeout: 10000 });
    check(true, 'the Ship button boards the ship and it is drawn');
    await page.waitForTimeout(400);
    if (phone) {
      check(await page.locator('#flight').isVisible(), 'on a touch screen the stick and throttle show at once');
    } else {
      check(!(await page.locator('#flight').isVisible()), 'on the desktop the on-screen controls are off by default');
      await page.locator('#joystick').click();
      check(await page.locator('#flight').isVisible(), 'the Joystick toggle shows them');
    }
    await page.locator('#drive-up').click();
    await page.waitForFunction(() => window.orrery.status().drive === 'cruise', null, { timeout: 10000 });
    check(true, 'Drv + steps the drive to cruise');

    // Press, drag and let go at page coordinates: a finger on the phone, the mouse otherwise.
    const drag = async (from, to, holdMs) => {
      if (phone) {
        await touch('touchStart', [from]);
        for (let i = 1; i <= 8; i++) await touch('touchMove', [[from[0] + (to[0] - from[0]) * i / 8, from[1] + (to[1] - from[1]) * i / 8]]);
      } else {
        await page.mouse.move(from[0], from[1]);
        await page.mouse.down();
        await page.mouse.move(to[0], to[1], { steps: 8 });
      }
      await page.waitForTimeout(holdMs);
      const during = await status();
      if (phone) await touch('touchEnd', []);
      else await page.mouse.up();
      await page.waitForTimeout(300);
      return during;
    };
    // Throttle lever: drag the handle to the top; it stays there.
    const lever = await page.locator('#lever').boundingBox();
    const lx = lever.x + lever.width / 2;
    await drag([lx, lever.y + lever.height * 0.8], [lx, lever.y + 2], 100);
    const thrown = await status();
    check(thrown.throttle > 0.9, `the throttle lever pushed to the top opens the throttle (${thrown.throttle})`);
    await page.waitForTimeout(800);
    const moving = await status();
    check(moving.throttle === thrown.throttle && moving.speed > 0,
      `let go, the lever stays (${moving.throttle}) and the ship moves (${moving.speed} km/s)`);
    // The lever answers the keyboard too: Home stops, End is full.
    await page.locator('#lever').focus();
    await page.keyboard.press('Home');
    check((await status()).throttle === 0 && await page.locator('#lever').getAttribute('aria-valuetext') === '0%', 'Home on the focused lever closes the throttle');
    await page.keyboard.press('End');
    check((await status()).throttle === 1, 'End opens it fully');
    // Stick: held to the right it steers; let go it centres.
    const stick = await page.locator('#stick').boundingBox();
    const sx = stick.x + stick.width / 2, sy = stick.y + stick.height / 2;
    const steering = await drag([sx, sy], [sx + 60, sy], 400);
    check(steering.stickX > 0.5, `the stick held right steers (stick x ${steering.stickX})`);
    check((await status()).stickX === 0, 'let go, the stick centres');
    // Land: the landing autopilot takes the ship down to the target; Stop hands it back.
    // Saturn has no surface, so the autopilot would drop the landing on its next
    // frame (#17) and the check below could miss it. Target Titan first.
    const titan = await page.evaluate(() => {
      for (let i = 0; i < window.orrery.count(); i++) if (window.orrery.name(i) === 'Titan') return i;
      return -1;
    });
    await page.locator('#body').selectOption(String(titan));
    await page.waitForFunction(() => window.orrery.status().focusName === 'Titan', null, { timeout: 10000 });
    await page.locator('#land').click();
    await page.waitForFunction(() => window.orrery.status().landing === true, null, { timeout: 10000 });
    check(await page.locator('#land').getAttribute('aria-pressed') === 'true', 'Land starts the landing autopilot');
    await page.locator('#stop').click();
    await page.waitForFunction(() => window.orrery.status().landing === false, null, { timeout: 10000 });
    check(true, 'Stop ends it');
    const aloft = await status();
    check(aloft.heat === 0 && aloft.air === -1, `out of any air the ship is cold (heat ${aloft.heat}, air ${aloft.air})`);
    check(aloft.fuel > 0.9 && aloft.fuel < 1 && await page.locator('#tow').isHidden(),
      `the drive has burned a little fuel (${aloft.fuel}), and with fuel left Tow is hidden`);

    await page.evaluate(() => window.orrery.hold(1));
    await page.waitForTimeout(200);
    await page.screenshot({ path: path.join(out, 'ship-page.png') });
    await page.evaluate(() => window.orrery.hold(0));
    await page.locator('#leave').click();
    await page.waitForFunction(() => window.orrery.status().ship === false, null, { timeout: 10000 });
    check(!(await page.locator('#flight').isVisible()), 'Exit returns to the orbit view and hides the controls');

    // Missions: a best time as the page would load it from localStorage, then the sheet.
    await page.evaluate(() => window.orrery.loadRecords('moon-run 21.5\n'));
    await page.locator('#missions-button').click();
    check(await page.locator('#missions').isVisible(), 'the Missions button opens the mission list');
    check(await page.evaluate(() => document.getElementById('missions').contains(document.activeElement)), 'focus moves into the mission list');
    const items = await page.locator('#mission-list button').count();
    check(items === 11, `it lists the eleven missions (${items})`);
    const moonRun = page.locator('#mission-list button[data-id="moon-run"]');
    const moonText = await moonRun.innerText();
    check(moonText.includes('best 0:21.5') && moonText.includes('par 0:24.0'), 'Moon run shows its best time and par');
    await page.evaluate(() => window.orrery.hold(1));
    await page.waitForTimeout(200);
    await page.screenshot({ path: path.join(out, 'missions-page.png') });
    await page.evaluate(() => window.orrery.hold(0));
    await moonRun.click();
    await page.waitForFunction(() => window.orrery.status().mission === 'moon-run', null, { timeout: 10000 });
    const run = await status();
    check(run.ship && run.mode === 'true' && run.focusName === 'Moon' && run.missionGoals === 1 &&
      run.date.startsWith('2026-11-24'), 'picking Moon run starts it in the ship, at its date, aimed at the Moon');
    check(!(await page.locator('#missions').isVisible()), 'and closes the list');
    await shot(page, 'mission');
    await page.locator('#missions-button').click();
    await page.locator('#abandon').click();
    await page.waitForFunction(() => window.orrery.status().mission === '', null, { timeout: 10000 });
    check(true, 'Abandon ends the mission');
    await page.locator('#missions-close').click();
    check(!(await page.locator('#missions').isVisible()), 'the close button hides the list');

    // Without WebGL 2 the loading shell shows the trailer (or its still) and
    // says why, and the engine never downloads.
    {
      const bare = await smoke.browser.newContext(() => {
        const get = HTMLCanvasElement.prototype.getContext;
        HTMLCanvasElement.prototype.getContext = function (t, o) { return t === 'webgl2' ? null : get.call(this, t, o); };
      });
      const p2 = await bare.newPage();
      // Strata v0.10.0 starts the .wasm download before its WebGL 2 probe (so
      // the two overlap on a phone) and cancels it when the probe fails. So a
      // .wasm request may start, but it must be cancelled, never finish; the
      // glue and the data package must not be asked for at all.
      const engine = [];
      const wasmStarted = new Set();
      const wasmCancelled = new Set();
      p2.on('request', (r) => {
        if (/index\.(data|js)$/.test(r.url())) engine.push(r.url());
        if (/index\.wasm$/.test(r.url())) wasmStarted.add(r);
      });
      p2.on('requestfailed', (r) => { if (wasmStarted.has(r)) wasmCancelled.add(r); });
      const wasmFinished = new Set();
      p2.on('requestfinished', (r) => { if (wasmStarted.has(r)) { wasmFinished.add(r); engine.push(r.url() + ' (finished)'); } });
      await p2.goto(smoke.url, { waitUntil: 'commit' });
      await p2.waitForFunction(() => window.StrataLoader && StrataLoader.state === 'fallback', null, { timeout: 30000 });
      const fb = await p2.evaluate(() => {
        const r = document.querySelector('.sk-loader');
        return { text: r.innerText, media: !!r.querySelector('video, img'), wide: document.documentElement.scrollWidth > innerWidth };
      });
      check(/WebGL 2/.test(fb.text) && fb.media && !fb.wide, 'without WebGL 2 the shell shows the trailer and says why');
      // The cancellation is reported a moment after the fallback shows.
      for (let i = 0; i < 50 && wasmCancelled.size + wasmFinished.size < wasmStarted.size; i++) await p2.waitForTimeout(100);
      check(engine.length === 0 && wasmCancelled.size === wasmStarted.size,
        'and nothing of the engine downloads (a started .wasm request is cancelled)');
      await p2.screenshot({ path: path.join(out, 'no-webgl2.png') });
      await bare.close();
    }

    check(errors.length === 0, 'no page errors' + (errors.length ? ': ' + errors.join(' | ') : ''));
    console.log('smoke test passed (' + (phone ? 'phone' : 'desktop') + ')');
  } catch (e) {
    console.error(String(e && e.stack || e));
    if (errors.length) console.error('page errors: ' + errors.join(' | '));
    await page.screenshot({ path: path.join(out, 'failure.png') }).catch(() => {});
    process.exitCode = 1;
  } finally {
    await smoke.browser.close();
  }
})();
