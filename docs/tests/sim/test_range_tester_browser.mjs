import fs from 'fs';
import http from 'http';
import path from 'path';
import { execFileSync } from 'child_process';
import { createRequire } from 'module';

const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, '')] = process.argv[i + 1];

const repoRoot = args.repo || process.cwd();
const workDir = args.work || '/tmp/gogo-rangefinder-test-out';
const shotDir = args.shots || '/tmp';
fs.mkdirSync(workDir, { recursive: true });

const pwCandidates = [
  process.env.PLAYWRIGHT_PACKAGE_JSON,
  '/root/plusvibe-test/bogdan-checkout/package.json',
  process.cwd() + '/package.json',
].filter(Boolean);
let chromium = null;
for (const c of pwCandidates) {
  if (!fs.existsSync(c)) continue;
  try {
    const req = createRequire(c);
    chromium = req('playwright').chromium || req('playwright-core').chromium;
    if (chromium) break;
  } catch (_) {}
}
if (!chromium) throw new Error('playwright chromium not found');

const htmlPath = path.join(workDir, 'panel.html');
const cssPath = path.join(workDir, 'font.css');
execFileSync('python3', [path.join(repoRoot, 'docs/tests/sim/extract_web_html.py'), path.join(repoRoot, 'web_html.h'), htmlPath], { stdio: 'pipe' });
execFileSync('python3', [path.join(repoRoot, 'docs/tests/sim/extract_web_html.py'), '--font', path.join(repoRoot, 'web_font.h'), cssPath], { stdio: 'pipe' });
const htmlBytes = fs.readFileSync(htmlPath);
const cssBytes = fs.readFileSync(cssPath);

const REGIONS = [
  ['EU868', 863.0, 870.0], ['RU864', 864.0, 870.0], ['US915', 902.0, 928.0], ['AU915', 915.0, 928.0],
  ['AS923', 920.0, 925.0], ['IN865', 865.0, 867.0], ['KR920', 920.9, 923.3], ['CN470', 470.0, 490.0],
];
const f32 = (x) => Math.fround(x);
const gridCount = (a, b) => Math.max(1, Math.min(255, Math.trunc(f32(f32(b - a) - 0.2) / f32(0.2)) + 1));
const GRIDS = REGIONS.map(([, a, b]) => Array.from({ length: gridCount(a, b) }, (_, i) => Math.round((a + 0.1 + 0.2 * i) * 10000) / 10000));
const KEYS = [
  { c: 44, n: 'Space' }, { c: 40, n: 'Enter' }, { c: 41, n: 'Esc' }, { c: 79, n: 'Right' },
  { c: 80, n: 'Left' }, { c: 82, n: 'Up' }, { c: 81, n: 'Down' }, { c: 75, n: 'PgUp' },
  { c: 78, n: 'PgDn' }, { c: 62, n: 'F5' }, { c: 5, n: 'B' },
];

const rtMock = {
  queue: [],
  currentPlan: null,
  active: 0, done: 0, total: 0, ok: 0, lost: 0, lossPct: 0,
  rttMed: 0, rttMin: 0, rttMax: 0, hasMetrics: 0,
  rssi: 0, snr: 0, gwRssi: 0, gwSnr: 0,
  complete: 0, resultId: 0, reason: 'none',
  holdMode: false,
  posts: [],
};

function rtSnapshot() {
  return {
    active: rtMock.active, done: rtMock.done, total: rtMock.total, ok: rtMock.ok, lost: rtMock.lost,
    lossPct: rtMock.lossPct, rttMed: rtMock.rttMed, rttMin: rtMock.rttMin, rttMax: rtMock.rttMax,
    hasMetrics: rtMock.hasMetrics, rssi: rtMock.rssi, snr: rtMock.snr, gwRssi: rtMock.gwRssi, gwSnr: rtMock.gwSnr,
    complete: rtMock.complete, resultId: rtMock.resultId, reason: rtMock.reason,
    canStart: 1, paired: 1,
  };
}

function rtStepProgress() {
  if (!rtMock.active || rtMock.holdMode || !rtMock.currentPlan) return;
  const plan = rtMock.currentPlan;
  const nextDone = Math.min(rtMock.total, rtMock.done + 7);
  rtMock.done = nextDone;
  if (nextDone >= rtMock.total) {
    rtMock.ok = plan.ok;
    rtMock.lost = rtMock.total - plan.ok;
    rtMock.lossPct = Math.round((1000 * rtMock.lost) / rtMock.total) / 10;
    rtMock.active = 0;
    rtMock.complete = 1;
    rtMock.reason = 'done';
    rtMock.resultId += 1;
  } else {
    rtMock.ok = Math.min(plan.ok, Math.round((plan.ok * nextDone) / rtMock.total));
    rtMock.lost = Math.max(0, nextDone - rtMock.ok);
    rtMock.lossPct = nextDone > 0 ? Math.round((1000 * rtMock.lost) / nextDone) / 10 : 0;
  }
  if (plan.ok > 0) {
    rtMock.hasMetrics = 1;
    rtMock.rttMed = plan.rttMed;
    rtMock.rttMin = plan.rttMin;
    rtMock.rttMax = nextDone >= rtMock.total ? plan.rttMax : Math.max(plan.rttMed, plan.rttMax - 10);
    rtMock.rssi = plan.rssi; rtMock.snr = plan.snr;
    rtMock.gwRssi = plan.gwRssi; rtMock.gwSnr = plan.gwSnr;
  } else {
    rtMock.hasMetrics = 0;
  }
}

let serverPort = 0;
let forbiddenApiCalls = [];
const postUrls = [];

const server = http.createServer((req, res) => {
  const u = new URL(req.url, 'http://127.0.0.1');
  const p = u.pathname;
  const sendJson = (obj, code = 200) => {
    const body = Buffer.from(JSON.stringify(obj), 'utf-8');
    res.writeHead(code, { 'Content-Type': 'application/json; charset=utf-8', 'Content-Length': body.length, 'Cache-Control': 'no-store' });
    res.end(body);
  };
  const chunks = [];
  req.on('data', (c) => chunks.push(c));
  req.on('end', () => {
    if (p === '/' || p.startsWith('/?')) {
      res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' });
      res.end(htmlBytes);
      return;
    }
    if (p === '/font.css') {
      res.writeHead(200, { 'Content-Type': 'text/css', 'Content-Length': cssBytes.length });
      res.end(cssBytes);
      return;
    }
    if (p === '/api/status' && req.method === 'GET') {
      return sendJson({
        name: 'GO-GO-RANGE', ver: 'v16.21-rc1', modeName: 'LoRa TX (пульт)', mode: 2, out: 1,
        osc: '192.168.1.50:53000', link: true, region: 'RU864', freq: 864.3, auto: false, peer: 'GO-GO RX',
        rssi: -64, snr: 8.5, batt: 86, ble: false, wifi: false, ip: '192.168.4.1', goKey: 'Space', panicKey: 'Esc',
        tx: 120, rx: 118, id: 'A1B2C3',
      });
    }
    if (p === '/api/config' && req.method === 'GET') {
      return sendJson({
        mode: 2, out: 1, region: 1, freqAuto: false, chan: 1,
        oscIp: '192.168.1.50', oscPort: 53000, go: '/go', panic: '/panic',
        goKey: 44, panicKey: 41, ssid: 'VenueSimNet',
        regions: REGIONS.map((r) => r[0]), channels: GRIDS[1], grids: GRIDS, keys: KEYS,
      });
    }
    if (p === '/api/spectrum') return sendJson({ levels: Array(64).fill(12), freq: 864.3, from: 864.0, to: 870.0 });
    if (p === '/api/otacheck') return sendJson({ cur: 'v16.21-rc1', latest: 'v16.21-rc1' });
    if (p === '/api/qlab/query') return sendJson({ data: [] });
    if (p === '/api/qlab/cmd') return sendJson({ ok: true });

    if (p === '/api/rangetest' && req.method === 'GET') {
      rtStepProgress();
      return sendJson(rtSnapshot());
    }
    if (p === '/api/rangetest' && req.method === 'POST') {
      const action = u.searchParams.get('action') || '';
      rtMock.posts.push(action);
      postUrls.push(req.url);
      if (action === 'series' || action === 'single') {
        if (rtMock.active) return sendJson({ ok: false, err: 'busy' }, 409);
        const plan = rtMock.queue.length ? rtMock.queue.shift() : { ok: 20, rttMed: 108, rttMin: 101, rttMax: 119, rssi: -58, snr: 10.0, gwRssi: -61, gwSnr: 9.5 };
        rtMock.currentPlan = plan;
        rtMock.total = action === 'single' ? 1 : 20;
        rtMock.done = 0; rtMock.ok = 0; rtMock.lost = 0; rtMock.lossPct = 0;
        rtMock.active = 1; rtMock.complete = 0; rtMock.reason = 'start'; rtMock.hasMetrics = 0;
        return sendJson({ ok: true });
      }
      if (action === 'stop') {
        if (rtMock.active) {
          rtMock.active = 0; rtMock.complete = 0; rtMock.reason = 'stop';
          rtMock.lost = Math.max(0, rtMock.done - rtMock.ok);
        }
        return sendJson({ ok: true });
      }
      return sendJson({ ok: false, err: 'badaction' }, 400);
    }

    if (p.startsWith('/api/')) {
      if (req.method !== 'GET') forbiddenApiCalls.push({ method: req.method, url: req.url });
      return sendJson({ ok: false, err: 'forbidden-endpoint' }, 403);
    }
    res.writeHead(404); res.end('not found');
  });
});

let browser = null;
const checks = [];
let failed = 0;
function check(name, cond, detail) {
  checks.push({ name, ok: !!cond, ...(detail !== undefined ? { detail } : {}) });
  if (cond) console.log('  ok   ' + name);
  else { failed++; console.log('  FAIL ' + name + (detail !== undefined ? ' -> ' + JSON.stringify(detail) : '')); }
}

try {
  await new Promise((resolve, reject) => {
    server.once('error', reject);
    server.listen(0, '127.0.0.1', resolve);
  });
  serverPort = server.address().port;
  const origin = `http://127.0.0.1:${serverPort}`;

  browser = await chromium.launch({ executablePath: process.env.CHROME_BIN || '/usr/bin/google-chrome', headless: true, args: ['--no-sandbox'] });
  const context = await browser.newContext({ viewport: { width: 390, height: 844 }, locale: 'ru-RU', acceptDownloads: true });
  const page = await context.newPage();

  const pageErrors = [];
  const consoleErrors = [];
  const externalRequests = [];
  let nonGetSeen = 0, nonGetHandledInRoute = 0, nonGetLeaked = 0;

  page.on('pageerror', (e) => pageErrors.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error') consoleErrors.push(m.text()); });
  page.on('request', (r) => {
    const m = r.method();
    if (m !== 'GET') nonGetSeen++;
    if (!r.url().startsWith(origin) && !r.url().startsWith('data:') && !r.url().startsWith('blob:')) {
      externalRequests.push(r.url());
      if (m !== 'GET') nonGetLeaked++;
    }
  });
  await page.route('**/*', async (route) => {
    const r = route.request();
    const url = r.url();
    if (r.method() !== 'GET') {
      nonGetHandledInRoute++;
      if (!url.startsWith(origin)) {
        return route.fulfill({ status: 200, contentType: 'application/json', body: '{}' });
      }
    }
    return route.continue();
  });

  await page.goto(origin + '/', { waitUntil: 'domcontentloaded' });
  await page.waitForFunction(() => (document.getElementById('devline')?.textContent || '').includes('v16.21-rc1'), null, { timeout: 10000 });

  // Open range tester via the button on Status tab.
  await page.click('button[data-t="bOpenRange"]');
  await page.waitForSelector('#rangeCard', { state: 'visible' });
  check('openRangeTab from Status tab opens Spectrum tab with range tester cards',
    await page.evaluate(() => document.getElementById('p2').style.display !== 'none' && document.querySelectorAll('.tabs button')[2].classList.contains('on')));

  // Labels and touch target sizes.
  check('rtDist and rtCond have matching label[for]',
    await page.evaluate(() => {
      const l1 = document.querySelector('label[for="rtDist"]'), l2 = document.querySelector('label[for="rtCond"]');
      return !!(l1 && l2 && l1.textContent.trim() && l2.textContent.trim());
    }));

  // Fresh entry: save disabled, distance alone does not unlock.
  check('save point starts disabled on panel entry', await page.evaluate(() => document.getElementById('rtSavePointBtn').disabled));
  await page.fill('#rtDist', '10,5');
  await page.dispatchEvent('#rtDist', 'input');
  check('entering distance alone does not unlock record button', await page.evaluate(() => document.getElementById('rtSavePointBtn').disabled));

  // UI metric & layout helpers inside page.
  const layoutCheck = async (label) => {
    const r = await page.evaluate(() => {
      function parseC(s) {
        const m = String(s).match(/rgba?\(([^)]+)\)/);
        if (!m) return [0, 0, 0, 1];
        const parts = m[1].split(',').map((x) => parseFloat(x));
        return [parts[0] || 0, parts[1] || 0, parts[2] || 0, parts.length > 3 ? parts[3] : 1];
      }
      function comp(fg, bg) {
        const a = fg[3] + bg[3] * (1 - fg[3]);
        if (a === 0) return [0, 0, 0, 0];
        return [
          (fg[0] * fg[3] + bg[0] * bg[3] * (1 - fg[3])) / a,
          (fg[1] * fg[3] + bg[1] * bg[3] * (1 - fg[3])) / a,
          (fg[2] * fg[3] + bg[2] * bg[3] * (1 - fg[3])) / a,
          a,
        ];
      }
      function lum(c) {
        const f = (v) => { const x = v / 255; return x <= 0.03928 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4); };
        return 0.2126 * f(c[0]) + 0.7152 * f(c[1]) + 0.0722 * f(c[2]);
      }
      function ratio(fgC, bgC) {
        const l1 = lum(fgC), l2 = lum(bgC);
        return (Math.max(l1, l2) + 0.05) / (Math.min(l1, l2) + 0.05);
      }
      function effBg(el) {
        let cur = el, c = [0, 0, 0, 0];
        const layers = [];
        while (cur && cur !== document.documentElement) {
          const bc = parseC(getComputedStyle(cur).backgroundColor);
          if (bc[3] > 0) layers.push(bc);
          if (bc[3] >= 1) break;
          cur = cur.parentElement;
        }
        layers.push(parseC(getComputedStyle(document.documentElement).backgroundColor));
        c = layers[layers.length - 1];
        for (let i = layers.length - 2; i >= 0; i--) c = comp(layers[i], c);
        return c;
      }
      const ids = ['rangeCard', 'rangeLogCard'];
      let minContrast = 999, worstEl = '', checked = 0;
      const smallBtns = [];
      for (const id of ids) {
        const root = document.getElementById(id);
        root.querySelectorAll('button').forEach((b) => {
          const r = b.getBoundingClientRect();
          if (r.width > 0 && r.height > 0 && r.height < 44) smallBtns.push(b.id + ':' + r.height);
        });
        root.querySelectorAll('*').forEach((el) => {
          if (el.closest('button:disabled')) return;
          if (el.tagName === 'OPTION' || el.tagName === 'INPUT' || el.tagName === 'SELECT' || el.tagName === 'svg' || el.tagName === 'SVG') return;
          const cs = getComputedStyle(el);
          const rect = el.getBoundingClientRect();
          if (cs.display === 'none' || cs.visibility === 'hidden' || rect.width === 0 || rect.height === 0) return;
          let txt = '';
          for (const n of el.childNodes) if (n.nodeType === 3) txt += n.textContent;
          txt = txt.trim();
          if (!txt) return;
          const fg = comp(parseC(cs.color), effBg(el));
          const cr = ratio(fg, effBg(el));
          checked++;
          if (cr < minContrast) { minContrast = cr; worstEl = el.tagName + '#' + (el.id || '') + ' "' + txt.slice(0, 24) + '"'; }
        });
      }
      return {
        overflowX: document.documentElement.scrollWidth - window.innerWidth,
        rangeScrollW: document.getElementById('main').scrollWidth,
        winW: window.innerWidth,
        minContrast: Math.round(minContrast * 100) / 100,
        worstEl,
        checkedTexts: checked,
        buttonsBelow44: smallBtns,
      };
    });
    check(`layout ${label}: overflowX=0, buttons>=44px, enabled text contrast>=4.5`,
      r.overflowX <= 0 && r.rangeScrollW <= r.winW && r.buttonsBelow44.length === 0 && r.minContrast >= 4.5, r);
  };
  await layoutCheck('initial 390px');
  await page.setViewportSize({ width: 360, height: 800 });
  await layoutCheck('initial 360px');
  await page.setViewportSize({ width: 390, height: 844 });

  // Point 1: 10,5 m comma input -> 0% loss (20/20 ok).
  rtMock.queue.push({ ok: 20, rttMed: 108, rttMin: 101, rttMax: 119, rssi: -58, snr: 10.0, gwRssi: -61, gwSnr: 9.5 });
  await page.fill('#rtDist', '10,5');
  await page.selectOption('#rtCond', 'los');
  await page.click('#rtSeriesBtn');
  await page.waitForFunction(() => !document.getElementById('rtSavePointBtn').disabled, null, { timeout: 12000 });
  const s1 = await page.evaluate(() => ({
    status: document.getElementById('rtStatusLine').textContent,
    metrics: document.getElementById('rtMetrics').textContent,
    hint: document.getElementById('rtSaveHint').textContent,
  }));
  check('point1 series finished 20/20 loss 0% with RTT and RSSI shown',
    s1.status.includes('Дошло 20') && s1.status.includes('0%') && s1.metrics.includes('108') && s1.metrics.includes('-58') && s1.metrics.includes('-61'), s1);
  await page.click('#rtSavePointBtn');
  check('point1 saved to list and localStorage with distanceM=10.5',
    await page.evaluate(() => {
      const ls = JSON.parse(localStorage.getItem('gogoRangePointsV1') || '[]');
      return rtPoints.length === 1 && ls.length === 1 && ls[0].distanceM === 10.5 && ls[0].lossPct === 0 && ls[0].rttMedianMs === 108 && ls[0].rssiDbm === -58;
    }));
  check('after saving hint says point recorded (not distance changed)',
    await page.evaluate(() => document.getElementById('rtSaveHint').textContent.includes('Точка записана')));

  await page.fill('#rtDist', '99');
  await page.dispatchEvent('#rtDist', 'input');
  check('changing distance after measurement blocks record and shows changed-distance hint',
    await page.evaluate(() => document.getElementById('rtSavePointBtn').disabled && document.getElementById('rtSaveHint').textContent.includes('Расстояние изменилось')));

  // Point 2: 35 m, crowd -> 10% loss (18/20 ok).
  rtMock.queue.push({ ok: 18, rttMed: 124, rttMin: 115, rttMax: 149, rssi: -74, snr: 5.5, gwRssi: -77, gwSnr: 5.0 });
  await page.fill('#rtDist', '35');
  await page.selectOption('#rtCond', 'crowd');
  await page.click('#rtSeriesBtn');
  await page.waitForFunction(() => !document.getElementById('rtSavePointBtn').disabled, null, { timeout: 12000 });
  check('point2 series loss 10% shown before save',
    await page.evaluate(() => document.getElementById('rtStatusLine').textContent.includes('Дошло 18') && document.getElementById('rtStatusLine').textContent.includes('10%')));
  await page.click('#rtSavePointBtn');

  // Point 3: 70 m, walls -> 30% loss (14/20 ok).
  rtMock.queue.push({ ok: 14, rttMed: 141, rttMin: 130, rttMax: 176, rssi: -89, snr: 2.5, gwRssi: -91, gwSnr: 2.0 });
  await page.fill('#rtDist', '70');
  await page.selectOption('#rtCond', 'walls');
  await page.click('#rtSeriesBtn');
  await page.waitForFunction(() => !document.getElementById('rtSavePointBtn').disabled, null, { timeout: 12000 });
  check('point3 series loss 30% shown before save',
    await page.evaluate(() => document.getElementById('rtStatusLine').textContent.includes('Дошло 14') && document.getElementById('rtStatusLine').textContent.includes('30%')));
  await page.click('#rtSavePointBtn');

  check('3 points in list, 3 SVG circles, 3 in localStorage',
    await page.evaluate(() => document.querySelectorAll('#rtPointList .rt-point').length === 3 &&
      document.querySelectorAll('#rtChartWrap svg circle').length === 3 &&
      JSON.parse(localStorage.getItem('gogoRangePointsV1') || '[]').length === 3));

  // Screenshots with 3 recorded points and SVG chart.
  await page.evaluate(() => document.getElementById('rangeCard').scrollIntoView({ block: 'start' }));
  await page.locator('#rangeCard').screenshot({ path: path.join(shotDir, 'gogo-rangefinder-panel-controls-390.png') });
  await page.locator('#rangeLogCard').screenshot({ path: path.join(shotDir, 'gogo-rangefinder-panel-3points-390.png') });
  await page.screenshot({ path: path.join(shotDir, 'gogo-rangefinder-panel-fullpage-390.png'), fullPage: false });

  // Real downloads via UI buttons.
  const jsonOut = path.join(workDir, 'gogo-range-sample.json');
  const csvOut = path.join(workDir, 'gogo-range-sample.csv');
  const [dlJson] = await Promise.all([page.waitForEvent('download'), page.click('#rtDlJsonBtn')]);
  await dlJson.saveAs(jsonOut);
  const [dlCsv] = await Promise.all([page.waitForEvent('download'), page.click('#rtDlCsvBtn')]);
  await dlCsv.saveAs(csvOut);
  check('real UI download events produced JSON and CSV files', fs.existsSync(jsonOut) && fs.existsSync(csvOut), { jsonOut, csvOut });

  // Persistence after reload.
  await page.reload({ waitUntil: 'domcontentloaded' });
  await page.waitForFunction(() => (document.getElementById('devline')?.textContent || '').includes('v16.21-rc1'), null, { timeout: 10000 });
  await page.click('button[data-t="bOpenRange"]');
  await page.waitForSelector('#rangeLogCard', { state: 'visible' });
  check('3 points survive page reload via localStorage and redraw SVG',
    await page.evaluate(() => rtPoints.length === 3 && document.querySelectorAll('#rtChartWrap svg circle').length === 3));

  // Offline localStorage and pure export generation without network.
  const reqsBeforeOffline = await page.evaluate(() => performance.getEntriesByType('resource').length);
  await context.setOffline(true);
  const offlineRes = await page.evaluate(() => {
    rtRenderAll();
    const j = JSON.parse(rtBuildJsonExport(rtPoints, rtFwVer, t('noteRtExport')));
    const csv = rtBuildCsvExport(rtPoints, rtFwVer, t('noteRtExport'));
    return { ok: j.points.length === 3 && j.firmwareVersion === 'v16.21-rc1' && csv.split('\r\n').length === 5, ls: JSON.parse(localStorage.getItem('gogoRangePointsV1') || '[]').length };
  });
  await context.setOffline(false);
  const reqsAfterOffline = await page.evaluate(() => performance.getEntriesByType('resource').length);
  check('offline localStorage render + JSON/CSV export works without network',
    offlineRes.ok && offlineRes.ls === 3 && reqsBeforeOffline === reqsAfterOffline, offlineRes);

  // EN toggle and back to RU, overflow check in EN too.
  await page.click('#langBtn');
  const enCheck = await page.evaluate(() => ({
    head: document.querySelector('#rangeCard h3').textContent,
    expected: T.hRangeTest[1],
    overflow: document.documentElement.scrollWidth - window.innerWidth,
  }));
  check('EN language renders tester headings and keeps overflowX=0', enCheck.head === enCheck.expected && enCheck.overflow <= 0, enCheck);
  await page.click('#langBtn');

  // Manual Stop test (holdMode) + running screenshot.
  rtMock.holdMode = true;
  await page.click('#rtSeriesBtn');
  await page.waitForFunction(() => !document.getElementById('rtStopBtn').disabled, null, { timeout: 5000 });
  await page.waitForTimeout(650);
  check('running series enables Stop and disables record',
    await page.evaluate(() => !document.getElementById('rtStopBtn').disabled && document.getElementById('rtSavePointBtn').disabled && document.getElementById('rtStatusLine').textContent.includes('Идёт проба')));
  await page.locator('#rangeCard').screenshot({ path: path.join(shotDir, 'gogo-rangefinder-panel-running-390.png') });
  const stopPostsBefore = rtMock.posts.filter((x) => x === 'stop').length;
  await page.click('#rtStopBtn');
  await page.waitForFunction(() => document.getElementById('rtStopBtn').disabled, null, { timeout: 5000 });
  const stopReasonTxt = await page.evaluate(() => document.getElementById('rtReasonLine').textContent);
  check('Stop button POSTs action=stop and returns UI to stopped mode with record locked',
    rtMock.posts.filter((x) => x === 'stop').length === stopPostsBefore + 1 && stopReasonTxt.includes('Тест остановлен'), stopReasonTxt);

  // Physical remote button stop reported by board (reason="button").
  await page.click('#rtSeriesBtn');
  await page.waitForFunction(() => !document.getElementById('rtStopBtn').disabled, null, { timeout: 5000 });
  rtMock.active = 0; rtMock.complete = 0; rtMock.reason = 'button'; rtMock.done = 6; rtMock.ok = 6; rtMock.lost = 0; rtMock.lossPct = 0;
  await page.waitForFunction(() => (document.getElementById('rtReasonLine').textContent || '').includes('Остановлено кнопкой пульта'), null, { timeout: 5000 });
  check('board button stop (reason=button) displays normal-mode message and keeps record disabled',
    await page.evaluate(() => !document.getElementById('rtSavePointBtn').disabled === false && document.getElementById('rtSavePointBtn').disabled === true));
  rtMock.holdMode = false;

  // Clear confirmation dialog: cancel keeps 3 points, accept clears.
  page.once('dialog', (d) => d.dismiss());
  await page.click('#rtClearBtn');
  check('cancelled Clear keeps 3 points', await page.evaluate(() => rtPoints.length === 3));
  page.once('dialog', (d) => d.accept());
  await page.click('#rtClearBtn');
  check('confirmed Clear empties points and localStorage',
    await page.evaluate(() => rtPoints.length === 0 && (localStorage.getItem('gogoRangePointsV1') === '[]')));

  // Final 360/390 overflow checks after all interactions.
  await page.setViewportSize({ width: 360, height: 800 });
  check('final overflowX=0 at 360px', await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth));
  await page.setViewportSize({ width: 390, height: 844 });
  check('final overflowX=0 at 390px', await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth));

  check('zero /api/go or /api/panic (or other non-tester POST) leaked to board endpoints', forbiddenApiCalls.length === 0, forbiddenApiCalls);
  check('non-GET handled via route (0 leaked external non-GET, nonGetLeaked=0)', nonGetSeen === nonGetHandledInRoute && nonGetLeaked === 0, { nonGetSeen, nonGetHandledInRoute, nonGetLeaked });
  check('zero pageerror events', pageErrors.length === 0, pageErrors);
  check('zero console.error events', consoleErrors.length === 0, consoleErrors);
  check('zero external network requests (localhost only)', externalRequests.length === 0, externalRequests);

  const summary = {
    pass: failed === 0,
    failed,
    checksTotal: checks.length,
    checks,
    rtPosts: rtMock.posts,
    downloads: { json: jsonOut, csv: csvOut },
    nonGetLeaked,
    pageErrors: pageErrors.length,
    consoleErrors: consoleErrors.length,
  };
  fs.writeFileSync(path.join(workDir, 'browser-test-summary.json'), JSON.stringify(summary, null, 2));
  if (failed > 0) throw new Error(`${failed} browser checks failed`);
  console.log(`OK - range tester browser checks passed (${checks.length}/${checks.length}, nonGetLeaked=0, pageErrors=0, consoleErrors=0, 3 points persisted, JSON+CSV downloaded via UI).`);
} finally {
  if (browser) await browser.close().catch(() => {});
  await new Promise((resolve) => server.close(resolve));
}
