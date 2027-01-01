#!/usr/bin/env node
// Executes the real <script> from web_html.h in Node's vm with a small DOM stub
// and verifies that settings/OTA UI never lies to the operator on failures.
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const html = fs.readFileSync(path.join(repo, 'web_html.h'), 'utf8');
const m = html.match(/<script>([\s\S]*?)<\/script>/);
if (!m) {
  console.error('FAIL - <script> block not found in web_html.h');
  process.exit(1);
}

let failures = 0;
function check(name, cond, detail = '') {
  console.log(`${cond ? '  ok  ' : '  FAIL'}  ${name}${!cond && detail ? '  ' + detail : ''}`);
  if (!cond) failures++;
}

function makeEnv(fetchImpl) {
  const els = new Map();
  const mkEl = (id) => {
    const el = {
      id, _value: '', textContent: '', innerHTML: '', placeholder: '', disabled: false, files: [],
      style: {}, dataset: {},
      classList: { add() {}, remove() {} },
      querySelector: () => null,
      insertAdjacentHTML() {}, addEventListener() {},
      getContext: () => new Proxy({}, { get: () => () => {} }),
    };
    Object.defineProperty(el, 'value', {
      get() { return this._value; },
      set(v) { this._value = String(v); },
    });
    return el;
  };
  const getEl = (id) => {
    if (!els.has(id)) els.set(id, mkEl(id));
    return els.get(id);
  };
  const calls = [];
  class MockFormData {
    constructor() { this.fields = {}; }
    append(k, v) { this.fields[k] = String(v); }
  }
  const cfgPayload = {
    mode: 0, out: 0, region: 0, freqAuto: true, chan: 0,
    oscIp: '192.168.1.50', oscPort: 53000, go: '/go', panic: '/panic',
    goKey: 44, panicKey: 41, ssid: 'StudioNet',
    regions: ['EU868', 'RU864'], channels: [864.1, 864.3], keys: [{ c: 44, n: 'Space' }, { c: 41, n: 'Esc' }],
  };
  const statusPayload = {
    name: 'GO-GO-ABCDEF', ver: 'v16.20', modeName: 'OSC / WiFi', mode: 0, out: 1,
    osc: '192.168.1.50:53000', link: false, region: 'EU868', freq: 868.1, auto: true,
    peer: '', rssi: 0, snr: 0, batt: -1, ble: false, wifi: true, ip: '192.168.1.80',
    goKey: 'Space', panicKey: 'Esc', tx: 0, rx: 0, id: 'ABCDEF',
  };
  const defaultFetch = async (url, opts = {}) => {
    calls.push({ url: String(url), opts });
    if (String(url).startsWith('/api/config') && (!opts.method || opts.method === 'GET')) {
      return { ok: true, status: 200, json: async () => cfgPayload, text: async () => JSON.stringify(cfgPayload) };
    }
    if (String(url).startsWith('/api/status')) {
      return { ok: true, status: 200, json: async () => statusPayload, text: async () => JSON.stringify(statusPayload) };
    }
    if (String(url).startsWith('/api/rangetest')) {
      return { ok: true, status: 200, json: async () => ({ active: 0, done: 0, total: 0, ok: 0, lost: 0, lossPct: 0, rttMed: 0, rttMin: 0, rttMax: 0, hasMetrics: 0, rssi: 0, snr: 0, gwRssi: 0, gwSnr: 0, complete: 0, resultId: 0, reason: 'none', canStart: 1, paired: 1 }), text: async () => '' };
    }
    if (String(url).startsWith('/api/otacheck')) {
      return { ok: true, status: 200, json: async () => ({ cur: 'v16.20', latest: 'v16.20' }) };
    }
    return { ok: true, status: 200, json: async () => ({ reboot: false }), text: async () => 'OK' };
  };
  for (const [id, v] of Object.entries({
    mode: '0', out: '0', region: '0', chan: 'auto', gokey: '44', pankey: '41',
    oscIp: '192.168.1.50', oscPort: '53000', goAddr: '/go', panAddr: '/panic',
    ssid: 'StudioNet', wpass: '', fw: '',
  })) getEl(id).value = v;
  const ctx = {
    console,
    Promise,
    JSON,
    Math,
    parseInt,
    parseFloat,
    encodeURIComponent,
    decodeURIComponent,
    fetch: async (url, opts = {}) => {
      if (fetchImpl) return fetchImpl(url, opts, defaultFetch, calls);
      return defaultFetch(url, opts);
    },
    FormData: MockFormData,
    localStorage: { getItem: () => null, setItem() {} },
    document: {
      getElementById: getEl,
      querySelectorAll: () => [],
      documentElement: { lang: 'ru' },
      addEventListener() {},
    },
    window: { addEventListener() {}, removeEventListener() {} },
    setTimeout: () => 1,
    setInterval: () => 1,
    clearTimeout() {},
    clearInterval() {},
  };
  ctx.globalThis = ctx;
  vm.createContext(ctx);
  vm.runInContext(m[1], ctx);
  return { ctx, getEl, calls };
}

const flush = () => new Promise((r) => setImmediate(r));

// 1. Invalid client input never hits /api/config POST.
{
  const env = makeEnv();
  await flush();
  env.getEl('oscIp').value = '192.168.1.999';
  await env.ctx.saveCfg();
  const posts = env.calls.filter((c) => c.url === '/api/config' && c.opts.method === 'POST');
  check('bad IP blocked client-side without POST', posts.length === 0);
  check('bad IP shows visible cfgerr alert', env.getEl('cfgerr').style.display === 'block' && env.getEl('cfgerr').textContent.includes('IP'));

  env.getEl('oscIp').value = '192.168.1.50';
  env.getEl('oscPort').value = '70000';
  await env.ctx.saveCfg();
  const posts2 = env.calls.filter((c) => c.url === '/api/config' && c.opts.method === 'POST');
  check('bad port 70000 blocked client-side', posts2.length === 0);

  env.getEl('oscPort').value = '53000';
  env.getEl('goAddr').value = 'go_without_slash';
  await env.ctx.saveCfg();
  const posts3 = env.calls.filter((c) => c.url === '/api/config' && c.opts.method === 'POST');
  check('OSC address without slash blocked client-side', posts3.length === 0);

  env.getEl('goAddr').value = '/go';
  env.getEl('oscIp').value = '';
  await env.ctx.saveCfg();
  check('empty oscIp blocked client-side (never wipes saved IP)',
    env.calls.filter((c) => c.url === '/api/config' && c.opts.method === 'POST').length === 0);
  env.getEl('oscIp').value = '192.168.1.50';
  env.getEl('oscPort').value = '12abc';
  await env.ctx.saveCfg();
  check('port with trailing letters 12abc blocked client-side',
    env.calls.filter((c) => c.url === '/api/config' && c.opts.method === 'POST').length === 0);
  env.getEl('oscPort').value = '53000';
}

// 2. Server rejects (400) -> UI shows error, NEVER shows "Сохранено".
{
  let rejectCfg = true;
  const env = makeEnv(async (url, opts, def, calls) => {
    calls.push({ url: String(url), opts });
    if (String(url) === '/api/config' && opts.method === 'POST') {
      if (rejectCfg) return { ok: false, status: 400, json: async () => ({ err: 'oscPort' }), text: async () => '' };
      return { ok: true, status: 200, json: async () => ({ reboot: false }), text: async () => '' };
    }
    return def(url, opts);
  });
  await flush();
  env.getEl('msg').style.display = 'none';
  await env.ctx.saveCfg();
  check('server 400 keeps cfgerr visible', env.getEl('cfgerr').style.display === 'block');
  check('server 400 does NOT toast "Сохранено"', env.getEl('msg').textContent !== 'Сохранено');
  check('server 400 highlights port input outline', env.getEl('oscPort').style.outline.includes('e5484d'));

  rejectCfg = false;
  await env.ctx.saveCfg();
  check('server 200 clears cfgerr and shows Saved', env.getEl('cfgerr').style.display === 'none' && env.getEl('msg').textContent === 'Сохранено');
}

// 3. OTA online check & install.
{
  let manifestAvailable = true;
  const env = makeEnv(async (url, opts, def, calls) => {
    calls.push({ url: String(url), opts });
    if (String(url) === '/api/otacheck') {
      return { ok: true, status: 200, json: async () => manifestAvailable ? { err: 'manifest fetch failed' } : { cur: 'v16.19', latest: 'v16.20', size: 1710000 } };
    }
    if (String(url) === '/api/otainstall') {
      return { ok: true, status: 200, json: async () => ({ ok: true }) };
    }
    return def(url, opts);
  });
  await flush();
  await env.ctx.checkUpd();
  check('broken manifest shows check failure, not "up to date"',
    env.getEl('upline').textContent.includes('не удалась') && !env.getEl('upline').textContent.includes('последняя версия'));
  check('install button stays hidden when manifest check failed', env.getEl('instBtn').style.display === 'none');

  manifestAvailable = false;
  await env.ctx.checkUpd();
  check('genuine newer version shows update banner and button',
    env.getEl('upline').innerHTML.includes('v16.20') && env.getEl('instBtn').style.display === '');
  await env.ctx.installUpd();
  check('successful install shows reboot message', env.getEl('upline').textContent.includes('перезагрузка'));
}

// 4. Manual OTA upload: server 500 -> shows error, never claims reboot.
{
  const env = makeEnv(async (url, opts, def) => {
    if (String(url) === '/update') return { ok: false, status: 500, text: async () => 'Upload incomplete or invalid .bin (choose OTA app binary)' };
    return def(url, opts);
  });
  await flush();
  env.getEl('fw').files = [{ name: 'bad.bin' }];
  await env.ctx.ota();
  check('failed manual upload shows error reason and button re-enabled',
    env.getEl('otamsg').textContent.includes('ОШИБКА') && env.getEl('otaBtn').disabled === false);
}

// 5. Channel range error from new-region validation + factory reset confirm.
{
  const env = makeEnv(async (url, opts, def, calls) => {
    calls.push({ url: String(url), opts });
    if (String(url) === '/api/config' && opts?.method === 'POST') {
      return { ok: false, status: 400, json: async () => ({ err: 'chan' }), text: async () => '' };
    }
    if (String(url) === '/api/factory-reset') {
      return { ok: true, status: 200, json: async () => ({ ok: true }), text: async () => '{"ok":true}' };
    }
    return def(url, opts);
  });
  await flush();
  env.getEl('msg').style.display = 'none';
  await env.ctx.saveCfg();
  check('server 400 chan shows channel error and chan outline, never Saved',
    env.getEl('cfgerr').style.display === 'block' &&
    env.getEl('chan').style.outline.includes('e5484d') &&
    !env.getEl('msg').textContent.startsWith('Сохранено'));

  env.ctx.confirm = () => false;
  await env.ctx.factoryResetWeb();
  check('factory reset cancelled in confirm does NOT call /api/factory-reset',
    env.calls.filter((c) => c.url === '/api/factory-reset').length === 0);
  env.ctx.confirm = () => true;
  await env.ctx.factoryResetWeb();
  check('factory reset confirmed posts once and shows reboot message',
    env.calls.filter((c) => c.url === '/api/factory-reset' && c.opts?.method === 'POST').length === 1 &&
    env.getEl('otamsg').textContent.includes('перезагружается'));
}


// 6. Range tester UI: distance parsing, JSON/CSV/SVG builders, freshness & clear guards.
{
  const env = makeEnv();
  await flush();
  check('distance parser accepts dot and comma decimals',
    env.ctx.rtParseDistance('25.5') === 25.5 && env.ctx.rtParseDistance('30,5') === 30.5 && env.ctx.rtParseDistance('70') === 70);
  check('distance parser rejects NaN, empty, zero and negatives',
    env.ctx.rtParseDistance('abc') === null && env.ctx.rtParseDistance('') === null &&
    env.ctx.rtParseDistance('0') === null && env.ctx.rtParseDistance('-4') === null && env.ctx.rtParseDistance('NaN') === null);

  const sample = [
    { distanceM: 10, conditions: 'Прямая видимость', lossPct: 0, rttMedianMs: 110, rssiDbm: -60, snrDb: 9.5, time: '2026-12-31T01:00:00.000Z' },
    { distanceM: 35, conditions: 'Зрители; плотные', lossPct: 10, rttMedianMs: 118, rssiDbm: -75, snrDb: 5.25, time: '2026-12-31T01:01:00.000Z' },
    { distanceM: 80, conditions: 'Стены', lossPct: 100, rttMedianMs: null, rssiDbm: null, snrDb: null, time: '2026-12-31T01:02:00.000Z' },
  ];
  const jTxt = env.ctx.rtBuildJsonExport(sample, 'v16.21-rc1', 'тест');
  const parsed = JSON.parse(jTxt);
  check('JSON export round-trips firmwareVersion, note and 3 points',
    parsed.firmwareVersion === 'v16.21-rc1' && parsed.note === 'тест' && Array.isArray(parsed.points) && parsed.points.length === 3);
  const csv = env.ctx.rtBuildCsvExport(sample, 'v16.21-rc1', 'тест;владелец');
  const csvLines = csv.split('\r\n').filter((l) => l.length > 0);
  check('CSV export has UTF-8 BOM, header and 3 data rows', csv.charCodeAt(0) === 0xFEFF && csvLines.length === 4 && csvLines[0].includes('Расстояние (м)'));
  check('CSV quotes embedded semicolons and keeps 100%-loss metrics empty',
    csvLines[2].includes('"Зрители; плотные"') && csvLines[3].includes('100;;;'));
  const svgFull = env.ctx.rtChartSvg(sample, 'пусто');
  const svgEmpty = env.ctx.rtChartSvg([], 'Пока нет точек — сделайте первую пробу');
  check('SVG chart renders 3 point circles and empty-state label',
    (svgFull.match(/<circle /g) || []).length === 3 && svgEmpty.includes('Пока нет точек'));

  // Freshness gate flow with scripted /api/rangetest responses.
  let nextGetStatus = null;
  let resultSeq = 0;
  const env2 = makeEnv(async (url, opts, def, calls) => {
    const u = String(url);
    calls.push({ url: u, opts });
    if (u.startsWith('/api/rangetest') && opts?.method === 'POST') {
      return { ok: true, status: 200, json: async () => ({ ok: true }), text: async () => '{"ok":true}' };
    }
    if (u.startsWith('/api/rangetest')) {
      if (nextGetStatus) { const s = nextGetStatus; nextGetStatus = null; return { ok: true, status: 200, json: async () => s, text: async () => '' }; }
      return { ok: true, status: 200, json: async () => ({ active: 1, done: 3, total: 20, ok: 3, lost: 0, lossPct: 0, rttMed: 111, rttMin: 110, rttMax: 115, hasMetrics: 1, rssi: -60, snr: 9, gwRssi: -62, gwSnr: 8, complete: 0, resultId: resultSeq, reason: 'start', canStart: 1, paired: 1 }), text: async () => '' };
    }
    return def(url, opts, calls);
  });
  await flush();
  check('record point starts disabled on fresh panel entry', env2.getEl('rtSavePointBtn').disabled === true);
  env2.getEl('rtDist').value = '30';
  env2.ctx.rtOnDistInput();
  check('distance alone without a new run keeps record button disabled', env2.getEl('rtSavePointBtn').disabled === true);
  env2.ctx.rtSavePoint();
  check('direct save call without fresh result writes nothing', env2.ctx.rtPoints.length === 0);

  await env2.ctx.rtStart('series');
  check('starting series marks panel busy and keeps save disabled', env2.getEl('rtSavePointBtn').disabled === true);
  await env2.ctx.rtPollOnce();  // mid-series active=1
  check('mid-series status shows running and still blocks recording', env2.getEl('rtSavePointBtn').disabled === true);
  nextGetStatus = { active: 0, done: 20, total: 20, ok: 19, lost: 1, lossPct: 5, rttMed: 116, rttMin: 108, rttMax: 140, hasMetrics: 1, rssi: -61, snr: 8.5, gwRssi: -63, gwSnr: 8.25, complete: 1, resultId: 7, reason: 'done', canStart: 1, paired: 1 };
  await env2.ctx.rtPollOnce();
  check('fresh completed series enables record point for unchanged distance', env2.getEl('rtSavePointBtn').disabled === false);
  env2.ctx.rtSavePoint();
  check('recording saves exact series result and re-locks against duplicate save',
    env2.ctx.rtPoints.length === 1 && env2.ctx.rtPoints[0].distanceM === 30 && env2.ctx.rtPoints[0].lossPct === 5 && env2.getEl('rtSavePointBtn').disabled === true);

  env2.getEl('rtDist').value = '90';
  env2.ctx.rtOnDistInput();
  check('changing distance after measurement blocks saving old metrics for new meters',
    env2.getEl('rtSavePointBtn').disabled === true && env2.getEl('rtSaveHint').textContent.includes('Расстояние изменилось'));

  env2.ctx.confirm = () => false;
  env2.ctx.rtClearPoints();
  check('cancelled confirm does NOT clear recorded points', env2.ctx.rtPoints.length === 1);
  env2.ctx.confirm = () => true;
  env2.ctx.rtClearPoints();
  check('confirmed clear empties recorded points', env2.ctx.rtPoints.length === 0);
}

// 8. Range tester offline indicator (immediate honest net error + disabled Stop), auto-recovery on link back, stale reason cleared on new run, stopped hint.
{
  let phase = 'running';
  const runningObj = { active: 1, done: 12, total: 20, ok: 11, lost: 1, lossPct: 8.3, rttMed: 0, rttMin: 0, rttMax: 0, hasMetrics: 1, rssi: -62, snr: 9, gwRssi: -62, gwSnr: 9, complete: 0, resultId: 4, reason: 'start', canStart: 1, paired: 1 };
  const stoppedObj = { active: 0, done: 12, total: 20, ok: 9, lost: 3, lossPct: 25, rttMed: 95, rttMin: 80, rttMax: 120, hasMetrics: 1, rssi: -65, snr: 8.5, gwRssi: -66, gwSnr: 8, complete: 0, resultId: 4, reason: 'button', canStart: 1, paired: 1 };
  const newRunObj = { active: 1, done: 1, total: 20, ok: 1, lost: 0, lossPct: 0, rttMed: 0, rttMin: 0, rttMax: 0, hasMetrics: 1, rssi: -64, snr: 9, gwRssi: -64, gwSnr: 9, complete: 0, resultId: 4, reason: 'start', canStart: 1, paired: 1 };
  const env = makeEnv(async (url, opts, def, calls) => {
    const u = String(url);
    calls.push({ url: u, opts });
    if (u === '/api/rangetest') {
      if (phase === 'offline') throw new TypeError('Failed to fetch');
      const obj = phase === 'reconnected-stopped' ? stoppedObj : (phase === 'new-series-running' ? newRunObj : runningObj);
      return { ok: true, status: 200, json: async () => obj, text: async () => JSON.stringify(obj) };
    }
    if (u.startsWith('/api/rangetest?action=')) {
      return { ok: true, status: 200, json: async () => ({ ok: true }), text: async () => '{"ok":true}' };
    }
    if (u.startsWith('/api/config')) return { ok: true, status: 200, json: async () => ({ mode: 2, out: 1, region: 0, freqAuto: false, chan: 1, oscIp: '192.168.1.50', oscPort: 53000, go: '/go', panic: '/panic', goKey: 44, panicKey: 41, ssid: '', regions: ['EU868'], channels: [864.1], keys: [{ c: 44, n: 'Space' }] }), text: async () => '' };
    if (u.startsWith('/api/status')) return { ok: true, status: 200, json: async () => ({ name: 'GO-GO', ver: 'v16.21-rc3', modeName: 'LoRa TX', mode: 2, link: true, region: 'RU864', freq: 868.1, rssi: -60, snr: 9, batt: 80, id: '1' }), text: async () => '' };
    return { ok: true, status: 200, json: async () => ({}), text: async () => 'OK' };
  });
  await flush();
  check('online running series: Stop enabled and status shows running probe',
    env.getEl('rtStopBtn').disabled === false && env.getEl('rtStatusLine').textContent.includes('Идёт проба'));
  check('active series never shows phantom RTT 0 or 0-0 min-max before median computed',
    !env.getEl('rtMetrics').innerHTML.includes('0–0') && env.getEl('rtMetrics').innerHTML.includes('—'));

  phase = 'offline';
  for (let i = 0; i < 8; i++) await env.ctx.rtPollOnce();
  await flush();
  check('1st failed range poll immediately shows honest connection-lost status (no stale running progress)',
    env.getEl('rtStatusLine').textContent.includes('Связь с пультом прервалась') && !env.getEl('rtStatusLine').textContent.includes('Идёт проба'));
  check('during network outage Stop/Start/Save buttons are all disabled (no false active Stop button)',
    env.getEl('rtStopBtn').disabled === true && env.getEl('rtSeriesBtn').disabled === true &&
    env.getEl('rtSingleBtn').disabled === true && env.getEl('rtSavePointBtn').disabled === true);

  const stopPostsBefore = env.calls.filter((c) => String(c.url).includes('action=stop')).length;
  await env.ctx.rtStop();
  await flush();
  check('rtStop() while offline does not send POST stop request',
    env.calls.filter((c) => String(c.url).includes('action=stop')).length === stopPostsBefore);

  phase = 'reconnected-stopped';
  await env.ctx.poll();
  await flush();
  check('after link returns, normal poll() auto-resumes range polling without page reload',
    env.getEl('rtStatusLine').textContent.includes('Дошло 9 из 20') && !env.getEl('rtStatusLine').textContent.includes('Связь с пультом прервалась'));
  check('recovered board reason=button shows button-stop reason and enables Start new series, still blocks partial save',
    env.getEl('rtReasonLine').textContent.includes('Остановлено кнопкой пульта') &&
    env.getEl('rtSeriesBtn').disabled === false && env.getEl('rtSavePointBtn').disabled === true);

  phase = 'new-series-running';
  await env.ctx.rtStart('series');
  await flush();
  await env.ctx.rtPollOnce();
  await flush();
  check('starting a brand-new series clears previous stop reason line and re-enables Stop',
    env.getEl('rtStatusLine').textContent.includes('Идёт проба') && env.getEl('rtReasonLine').textContent === '' &&
    env.getEl('rtStopBtn').disabled === false);

  // Stopped series save hint explains stop, never falsely blames distance change
  const envS = makeEnv();
  await flush();
  envS.getEl('rtDist').value = '30';
  envS.ctx.rtApplyStatus({ active: 0, done: 5, total: 20, ok: 4, lost: 1, lossPct: 20, rttMed: 100, rttMin: 90, rttMax: 110, hasMetrics: 1, rssi: -64, snr: 9, gwRssi: -64, gwSnr: 9, complete: 0, resultId: 8, reason: 'stop', canStart: 1, paired: 1 });
  envS.ctx.rtRenderAll();
  check('user-stopped incomplete series shows stopped hint (not false "distance changed" hint) and disabled record',
    envS.getEl('rtSaveHint').textContent.includes('Тест остановлен') && !envS.getEl('rtSaveHint').textContent.includes('Расстояние изменилось') &&
    envS.getEl('rtSavePointBtn').disabled === true);

  env.ctx.rtStopPolling();
  envS.ctx.rtStopPolling();
}

if (failures) {
  console.error(`\nFAIL - ${failures} web panel JS check(s) failed`);
  process.exit(1);
}
console.log('\nOK - all web panel JS checks passed.');
