#!/usr/bin/env node
// Verifies the OTA version guard in web_html.h (executing the verbatim <script> in Node vm)
// and the C++ server-side guard in web_ui.cpp (source-order check + shared semver matrix).
// Run with GOGO_TEST_ROOT=<repoRoot> to point at an alternate source tree (e.g. mutation check).
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const defaultRepo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const repo = process.env.GOGO_TEST_ROOT ? path.resolve(process.env.GOGO_TEST_ROOT) : defaultRepo;
const html = fs.readFileSync(path.join(repo, 'web_html.h'), 'utf8');
const scriptMatch = html.match(/<script>([\s\S]*?)<\/script>/);
if (!scriptMatch) {
  console.error('FAIL - <script> block not found in web_html.h');
  process.exit(1);
}

let failures = 0;
let totalChecks = 0;
function check(name, cond, detail = '') {
  totalChecks++;
  console.log(`${cond ? '  ok  ' : '  FAIL'}  ${name}${!cond && detail ? '  ' + detail : ''}`);
  if (!cond) failures++;
}

function makeOtaEnv({ cur, latest, serverErr = '', lang = 'ru', installStatus = 200 }) {
  const els = new Map();
  const mkEl = (id) => {
    const el = {
      id, _value: '', _text: '', _html: '', placeholder: '', disabled: false, files: [],
      style: {}, dataset: {}, parentNode: null,
      classList: { add() {}, remove() {} },
      querySelector: () => null,
      insertAdjacentHTML() {}, addEventListener() {},
      removeChild() {},
      getContext: () => new Proxy({}, { get: () => () => {} }),
    };
    Object.defineProperty(el, 'value', {
      get() { return this._value; },
      set(v) { this._value = String(v); },
    });
    Object.defineProperty(el, 'textContent', {
      get() { return this._text; },
      set(v) { this._text = String(v); this._html = String(v); },
    });
    Object.defineProperty(el, 'innerHTML', {
      get() { return this._html; },
      set(v) { this._html = String(v); this._text = String(v).replace(/<[^>]*>/g, ''); },
    });
    return el;
  };
  const getEl = (id) => {
    if (!els.has(id)) els.set(id, mkEl(id));
    return els.get(id);
  };
  getEl('instBtn').style.display = 'none';

  const calls = [];
  const timers = [];
  const store = { gogoLang: lang };
  class MockFormData { constructor() { this.fields = {}; } append(k, v) { this.fields[k] = String(v); } }

  const cfgPayload = {
    mode: 0, out: 0, region: 0, freqAuto: true, chan: 0,
    oscIp: '192.168.1.50', oscPort: 53000, go: '/go', panic: '/panic',
    goKey: 44, panicKey: 41, ssid: '',
    regions: ['RU864'], channels: [864.1], keys: [{ c: 44, n: 'Space' }, { c: 41, n: 'Esc' }],
  };
  const statusPayload = {
    name: 'GO-GO-ABCDEF', ver: cur, modeName: 'LoRa TX', mode: 2, out: 1,
    osc: '192.168.1.50:53000', link: true, region: 'RU864', freq: 868.1, auto: true,
    peer: '', rssi: -50, snr: 8, batt: 80, ble: false, wifi: true, ip: '192.168.4.1',
    goKey: 'Space', panicKey: 'Esc', tx: 0, rx: 0, id: 'ABCDEF',
  };

  const ctx = {
    console, Promise, JSON, Math, parseInt, parseFloat, Number, String, Object, Array,
    encodeURIComponent, decodeURIComponent,
    fetch: async (url, opts = {}) => {
      const u = String(url);
      const method = (opts && opts.method) || 'GET';
      calls.push({ url: u, method });
      if (u === '/api/otacheck') {
        const body = serverErr ? { err: serverErr } : { cur, latest, size: 1751696 };
        return { ok: true, status: 200, json: async () => body, text: async () => JSON.stringify(body) };
      }
      if (u === '/api/otainstall') {
        const body = installStatus === 200 ? { ok: true } : { err: 'remote_version_not_newer', error: 'remote_version_not_newer' };
        return { ok: installStatus === 200, status: installStatus, json: async () => body, text: async () => JSON.stringify(body) };
      }
      if (u.startsWith('/api/config')) return { ok: true, status: 200, json: async () => cfgPayload, text: async () => JSON.stringify(cfgPayload) };
      if (u.startsWith('/api/status')) return { ok: true, status: 200, json: async () => statusPayload, text: async () => JSON.stringify(statusPayload) };
      if (u.startsWith('/api/rangetest')) {
        const rt = { active: 0, done: 0, total: 0, ok: 0, lost: 0, lossPct: 0, rttMed: 0, rttMin: 0, rttMax: 0, hasMetrics: 0, rssi: 0, snr: 0, gwRssi: 0, gwSnr: 0, complete: 0, resultId: 0, reason: 'none', canStart: 1, paired: 1 };
        return { ok: true, status: 200, json: async () => rt, text: async () => JSON.stringify(rt) };
      }
      return { ok: true, status: 200, json: async () => ({}), text: async () => 'OK' };
    },
    FormData: MockFormData,
    localStorage: { getItem: (k) => (k in store ? store[k] : null), setItem: (k, v) => { store[k] = String(v); } },
    document: {
      getElementById: getEl,
      querySelectorAll: () => [],
      querySelector: () => null,
      createElement: () => mkEl('tmp-' + Math.random()),
      documentElement: { lang },
      body: { appendChild() {} },
      addEventListener() {},
    },
    window: { addEventListener() {}, removeEventListener() {} },
    URL: { createObjectURL: () => 'blob:mock', revokeObjectURL() {} },
    Blob: function () {},
    confirm: () => false,
    setTimeout: (fn, ms) => { timers.push({ fn, ms }); return timers.length; },
    setInterval: () => 1,
    clearTimeout() {},
    clearInterval() {},
  };
  ctx.globalThis = ctx;
  vm.createContext(ctx);
  vm.runInContext(scriptMatch[1], ctx);
  return { ctx, getEl, calls, timers };
}

const flush = async () => {
  for (let i = 0; i < 4; i++) await new Promise((r) => setImmediate(r));
};

async function runAutoTimer(env) {
  const checkTimers = env.timers.filter((t) => typeof t.fn === 'function' && t.fn.name === 'checkUpd');
  for (const t of checkTimers) await t.fn();
  await flush();
  return checkTimers.length;
}

function otaInstallPosts(env) {
  return env.calls.filter((c) => c.url === '/api/otainstall' && c.method === 'POST');
}

console.log('OTA online check semver guard (verbatim web_html.h <script> in Node vm)');

// 1. Candidate newer than server stable v16.20 -> no update offer, no button, no install even on direct call.
for (const lang of ['ru', 'en']) {
  const env = makeOtaEnv({ cur: 'v16.21-rc2', latest: 'v16.20', lang });
  await flush();
  // Direct installUpd() before any check must never post.
  await env.ctx.installUpd();
  check(`pre-check installUpd() sends 0 POST /api/otainstall (${lang})`, otaInstallPosts(env).length === 0);

  const fired = await runAutoTimer(env);
  const upline = env.getEl('upline').textContent;
  const expectedText = lang === 'ru'
    ? 'У вас установлена тестовая версия v16.21-rc2 — новее стабильной на сайте (v16.20). Обновление не требуется.'
    : 'You have test version v16.21-rc2 installed — newer than the stable release on the site (v16.20). No update needed.';
  check(`scheduled 1500ms checkUpd timer exists and runs once (${lang})`, fired === 1, `fired=${fired}`);
  check(`rc2 newer than server v16.20: updReady=false and instBtn hidden (${lang})`,
    vm.runInContext('updReady', env.ctx) === false && env.getEl('instBtn').style.display === 'none');
  check(`rc2 newer than server v16.20: honest calm text shown, NO update-offer wording (${lang})`,
    upline === expectedText && !upline.includes('Доступно обновление') && !upline.toLowerCase().includes('update available'), upline);
  await env.ctx.installUpd();
  await flush();
  check(`direct installUpd() after rc2>v16.20 still sends 0 POST /api/otainstall (${lang})`, otaInstallPosts(env).length === 0);
}

// 2. Strictly newer remote -> normal update offer and button, install posts once.
{
  const env = makeOtaEnv({ cur: 'v16.20', latest: 'v16.22' });
  await env.ctx.checkUpd();
  await flush();
  check('stable v16.20 -> v16.22: genuine update offered with visible button and updReady=true',
    vm.runInContext('updReady', env.ctx) === true && env.getEl('instBtn').style.display === '' &&
    env.getEl('upline').textContent.includes('Доступно обновление') && env.getEl('upline').textContent.includes('v16.22'),
    env.getEl('upline').textContent);
  await env.ctx.installUpd();
  await flush();
  check('stable v16.20 -> v16.22: clicking install posts 1 POST /api/otainstall and shows reboot message',
    otaInstallPosts(env).length === 1 && env.getEl('upline').textContent.includes('перезагрузка'),
    `posts=${otaInstallPosts(env).length}`);
}

// 3. Equal versions -> up to date, button hidden, no install.
{
  const env = makeOtaEnv({ cur: 'v16.20', latest: 'v16.20' });
  await env.ctx.checkUpd();
  await flush();
  check('equal v16.20 vs v16.20: up-to-date message, button hidden, updReady=false',
    env.getEl('upline').textContent === 'У вас последняя версия (v16.20)' &&
    env.getEl('instBtn').style.display === 'none' && vm.runInContext('updReady', env.ctx) === false);
  await env.ctx.installUpd();
  check('equal versions: installUpd() never posts', otaInstallPosts(env).length === 0);
}

// 4. Semver ordering cases required for prereleases and release upgrade.
for (const [cur, latest, allow] of [
  ['v16.21-rc1', 'v16.21-rc2', true],
  ['v16.21-rc2', 'v16.21', true],
  ['v16.21-rc2', 'v16.21-rc1', false],
  ['v16.21', 'v16.21-rc2', false],
  ['v16.20', 'v16.21-rc2', true],
]) {
  const env = makeOtaEnv({ cur, latest });
  await env.ctx.checkUpd();
  await flush();
  const btnShown = env.getEl('instBtn').style.display === '';
  const readyBeforeInstall = vm.runInContext('updReady', env.ctx);
  await env.ctx.installUpd();
  await flush();
  check(`${cur} -> ${latest}: ${allow ? 'allowed' : 'not offered'} (button=${btnShown}, posts=${otaInstallPosts(env).length})`,
    btnShown === allow && readyBeforeInstall === allow &&
    otaInstallPosts(env).length === (allow ? 1 : 0));
}

// 5. Server errors / malformed latest never enable install.
{
  const envErr = makeOtaEnv({ cur: 'v16.21-rc2', latest: '', serverErr: 'manifest fetch failed' });
  await envErr.ctx.checkUpd();
  await flush();
  check('manifest fetch error keeps button hidden and installUpd() sends 0 posts',
    envErr.getEl('instBtn').style.display === 'none' && otaInstallPosts(envErr).length === 0);
  const envBad = makeOtaEnv({ cur: 'v16.21-rc2', latest: 'not-a-version' });
  await envBad.ctx.checkUpd();
  await flush();
  check('malformed latest version keeps button hidden and installUpd() sends 0 posts',
    envBad.getEl('instBtn').style.display === 'none' && otaInstallPosts(envBad).length === 0);
}

// 6. Pure JS compareFwVer matrix (same expectations as C++ gogo::compareFwVersion).
const matrix = [
  ['v16.20', 'v16.21-rc2', -1], ['v16.22', 'v16.20', 1], ['v16.20', 'v16.20', 0],
  ['v16.21-rc2', 'v16.21-rc1', 1], ['v16.21', 'v16.21-rc2', 1], ['v16.21-rc2', 'v16.21', -1],
  ['v16.21.0', 'v16.21.0-rc2', 1], ['v16.10', 'v16.9', 1], ['16.20.1', '16.20', 1],
  ['', 'v16.20', 0], ['v16.20', null, 0], ['01.20', '1.20', 0], ['v16.21-rc', 'v16.21', 0],
];
const fnCompare = vm.runInContext('compareFwVer', makeOtaEnv({ cur: 'v16.20', latest: 'v16.20' }).ctx);
const fnParse = vm.runInContext('parseFwVer', makeOtaEnv({ cur: 'v16.20', latest: 'v16.20' }).ctx);
const matOk = matrix.every(([a, b, exp]) => Math.sign(fnCompare(a, b)) === exp);
check(`JS compareFwVer matrix matches C++ semver expectations (${matrix.length} cases)`, matOk);
const pRc2 = fnParse('v16.21-rc2');
check('parseFwVer("v16.21-rc2") parses numeric fields (maj=16,min=21,patch=0,rc=2)',
  pRc2 && pRc2.maj === 16 && pRc2.min === 21 && pRc2.patch === 0 && pRc2.rc === 2);

// 7. Dictionary keys and wRangeSafe honesty (RU + EN + static HTML parity).
const T = vm.runInContext('T', makeOtaEnv({ cur: 'v16.20', latest: 'v16.20' }).ctx);
check('T.mNewerThanStable and T.wRangeSafe have non-empty RU and EN strings',
  T.mNewerThanStable && T.mNewerThanStable.length === 2 && T.mNewerThanStable.every((s) => s && s.length > 20) &&
  T.wRangeSafe && T.wRangeSafe.length === 2 && T.wRangeSafe.every((s) => s && s.length > 40));
check('wRangeSafe RU explains emergency button exits Web Setup and disables WiFi, points to Stop test button',
  T.wRangeSafe[0].includes('выходит из Web Setup') && T.wRangeSafe[0].includes('WiFi платы выключается') &&
  T.wRangeSafe[0].includes('«Стоп теста»') && !html.includes('Любое нажатие кнопки пульта сразу останавливает'));
check('wRangeSafe EN explains emergency button exits Web Setup and turns off WiFi',
  T.wRangeSafe[1].includes('Web Setup') && T.wRangeSafe[1].includes('WiFi') && T.wRangeSafe[1].includes('Stop test'));
const staticNote = html.match(/<div class="note" data-t="wRangeSafe">([^<]+)<\/div>/);
check('static HTML wRangeSafe note equals T.wRangeSafe RU verbatim (no divergence on first paint)',
  !!staticNote && staticNote[1] === T.wRangeSafe[0]);

// 8. Version macro and no hardcoded rc1 in panel; C++ server guard placement before Update.begin.
const cfg = fs.readFileSync(path.join(repo, 'config.h'), 'utf8');
check('config.h defines GOGO_VERSION "v16.21-rc2"', cfg.includes('#define GOGO_VERSION "v16.21-rc2"'));
check('web_html.h has NO hardcoded rc1 version strings', !html.includes('16.21-rc1'));

const webCpp = fs.readFileSync(path.join(repo, 'web_ui.cpp'), 'utf8');
function extractFunction(src, signature) {
  const start = src.indexOf(signature);
  if (start < 0) return '';
  const open = src.indexOf('{', start);
  let depth = 0;
  for (let i = open; i < src.length; i++) {
    if (src[i] === '{') depth++;
    else if (src[i] === '}') {
      depth--;
      if (depth === 0) return src.slice(start, i + 1);
    }
  }
  return '';
}
const installFn = extractFunction(webCpp, 'static void handleOtaInstall()');
const checkFn = extractFunction(webCpp, 'static void handleOtaCheck()');
const guardIdx = installFn.indexOf('isRemoteFwNewer(s_manifestLatestVer, GOGO_VERSION)');
const beginIdx = installFn.indexOf('Update.begin');
check('handleOtaInstall guards with isRemoteFwNewer BEFORE first Update.begin and returns HTTP 409 + remote_version_not_newer',
  guardIdx > 0 && beginIdx > 0 && guardIdx < beginIdx && installFn.includes('409') && installFn.includes('remote_version_not_newer'),
  `guardIdx=${guardIdx} beginIdx=${beginIdx}`);
check('handleOtaCheck reports cur from GOGO_VERSION and includes computed newer flag',
  checkFn.includes('+ GOGO_VERSION +') && checkFn.includes('isRemoteFwNewer'));

console.log(`\n${failures ? 'FAIL' : 'OK'} - ${totalChecks - failures} of ${totalChecks} check(s) passed (${failures} failed).`);
process.exit(failures ? 1 : 0);
