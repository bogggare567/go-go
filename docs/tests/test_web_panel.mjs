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

if (failures) {
  console.error(`\nFAIL - ${failures} web panel JS check(s) failed`);
  process.exit(1);
}
console.log('\nOK - all web panel JS checks passed.');
