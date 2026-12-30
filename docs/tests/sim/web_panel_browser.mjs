import fs from 'fs';
import { createRequire } from 'module';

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
if (!chromium) {
  const req = createRequire(import.meta.url);
  chromium = req('playwright').chromium;
}
const chromePath = process.env.CHROME_BIN || '/usr/bin/google-chrome';

const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, '')] = process.argv[i + 1];
const baseUrl = args.url;
const tag = args.tag;
const outDir = args.outDir || "/tmp";

const domMetrics = (label) => {
  const visible = (el) => {
    const r = el.getBoundingClientRect();
    const cs = getComputedStyle(el);
    return r.width > 0 && r.height > 0 && cs.display !== 'none' && cs.visibility !== 'hidden';
  };
  const parseCol = (s) => {
    const m = s.match(/rgba?\(([^)]+)\)/);
    if (!m) return [0, 0, 0, 1];
    const p = m[1].split(',').map((x) => parseFloat(x));
    return [p[0] || 0, p[1] || 0, p[2] || 0, p.length > 3 ? p[3] : 1];
  };
  const compOver = (fg, bg) => {
    const a = fg[3] + bg[3] * (1 - fg[3]);
    if (a === 0) return [0, 0, 0];
    return [
      (fg[0] * fg[3] + bg[0] * bg[3] * (1 - fg[3])) / a,
      (fg[1] * fg[3] + bg[1] * bg[3] * (1 - fg[3])) / a,
      (fg[2] * fg[3] + bg[2] * bg[3] * (1 - fg[3])) / a,
    ];
  };
  const effBg = (el) => {
    let layers = [];
    let cur = el;
    while (cur && cur.nodeType === 1) {
      const c = parseCol(getComputedStyle(cur).backgroundColor);
      if (c[3] > 0) layers.push(c);
      cur = cur.parentElement;
    }
    layers.push([11, 14, 18]);
    let acc = layers[layers.length - 1];
    for (let i = layers.length - 2; i >= 0; i--) acc = compOver(layers[i], [...acc, 1]);
    return acc;
  };

  const docW = document.documentElement.clientWidth;
  const scrollW = Math.max(document.documentElement.scrollWidth, document.body.scrollWidth);
  const overflowX = scrollW > docW + 1;

  const buttons = Array.from(document.querySelectorAll('button')).filter(visible);
  const buttonsBelow = buttons.filter((b) => b.getBoundingClientRect().height < 43.5)
    .map((b) => ({ id: b.id || '', text: (b.textContent || '').trim().slice(0, 30), h: Math.round(b.getBoundingClientRect().height * 10) / 10 }));
  const inputs = Array.from(document.querySelectorAll('input, select'));
  const labelable = inputs.filter((el) => {
    const t = (el.getAttribute('type') || '').toLowerCase();
    return !['hidden', 'button', 'submit', 'reset'].includes(t);
  });
  const noLabel = labelable.filter((el) => !(el.labels && el.labels.length > 0) && !el.getAttribute('aria-label') && !el.getAttribute('aria-labelledby'))
    .map((el) => el.id || el.name || el.tagName);

  const labels = Array.from(document.querySelectorAll('label')).filter(visible);
  const uppercaseLabels = labels.filter((l) => getComputedStyle(l).textTransform === 'uppercase').length;
  const smallLabels = labels.filter((l) => parseFloat(getComputedStyle(l).fontSize) < 12).length;
  const labelsBelow13 = labels.filter((l) => parseFloat(getComputedStyle(l).fontSize) < 13).length;

  const tabsEl = document.querySelector('.tabs');
  const tabCols = tabsEl ? getComputedStyle(tabsEl).gridTemplateColumns.split(' ').filter(Boolean).length : 0;
  const tabLabels = Array.from(document.querySelectorAll('.tabs .lbl'));
  const tabLabelOverflowCount = tabLabels.filter((el) => el.scrollWidth > el.clientWidth + 1).length;

  const focusSamples = [];
  const saveBtn = document.getElementById('saveBtn');
  const focusEl = visible(saveBtn) ? saveBtn : buttons[0];
  let focusVisibleOutlineOk = null;
  if (focusEl) {
    focusEl.focus();
    const cs = getComputedStyle(focusEl);
    focusVisibleOutlineOk = (cs.outlineStyle !== 'none' && parseFloat(cs.outlineWidth) >= 1.5) || cs.boxShadow !== 'none';
    focusEl.blur();
  }

  const textSamples = [];
  const all = Array.from(document.querySelectorAll('body *'));
  for (const el of all) {
    if (!visible(el)) continue;
    let ownText = '';
    for (const n of el.childNodes) {
      if (n.nodeType === 3) ownText += n.textContent;
    }
    ownText = ownText.trim();
    if (!ownText) continue;
    const cs = getComputedStyle(el);
    if (parseFloat(cs.fontSize) < 10) continue;
    const tagName = el.tagName.toLowerCase();
    // Inputs/selects/buttons with own direct text (buttons) are included; skip option tags.
    if (tagName === 'option') continue;
    textSamples.push({
      tag: tagName, id: el.id || '', text: ownText.slice(0, 44),
      color: cs.color, bg: effBg(el), fontSize: parseFloat(cs.fontSize), fontWeight: cs.fontWeight,
    });
  }
  // Also placeholder contrast samples for inputs with placeholders
  const placeholderSamples = [];
  for (const el of document.querySelectorAll('input[placeholder]')) {
    if (!visible(el)) continue;
    const pcs = getComputedStyle(el, '::placeholder');
    placeholderSamples.push({ id: el.id || '', color: pcs.color, bg: effBg(el), fontSize: parseFloat(pcs.fontSize) });
  }

  const minBtnH = buttons.length ? Math.min(...buttons.map((b) => b.getBoundingClientRect().height)) : 0;
  const inputsMinH = inputs.filter(visible).length ? Math.min(...inputs.filter(visible).map((i) => i.getBoundingClientRect().height)) : 0;

  return {
    label,
    viewportWidth: window.innerWidth,
    docClientWidth: docW,
    docScrollWidth: scrollW,
    overflowX,
    buttonsTotalVisible: buttons.length,
    buttonsBelow44PxCount: buttonsBelow.length,
    buttonsBelowList: buttonsBelow.slice(0, 25),
    minButtonHeightPx: Math.round(minBtnH * 10) / 10,
    inputsWithoutLabelCount: noLabel.length,
    inputsWithoutLabelIds: noLabel,
    uppercaseLabelCount: uppercaseLabels,
    smallLabelCount: smallLabels,
    labelsBelow13Count: labelsBelow13,
    tabsColumnCount: tabCols,
    tabLabelOverflowCount,
    focusVisibleOutlineOk,
    minVisibleInputHeightPx: Math.round(inputsMinH * 10) / 10,
    textSamples,
    placeholderSamples,
  };
};

let browser;
const result = { tag, pageErrors: [], externalRequests: [], stages: {} };
try {
  browser = await chromium.launch({ executablePath: chromePath, headless: true, args: ['--no-sandbox'] });

  async function openPage(width, height) {
    const context = await browser.newContext({ viewport: { width, height }, deviceScaleFactor: 1, locale: 'ru-RU' });
    await context.route('**/*', (route) => {
      const u = route.request().url();
      if (u.startsWith(baseUrl) || u.startsWith('data:')) route.continue();
      else { result.externalRequests.push(u); route.abort(); }
    });
    const page = await context.newPage();
    page.on('pageerror', (e) => result.pageErrors.push(String(e && e.message ? e.message : e)));
    await page.goto(baseUrl + '/', { waitUntil: 'networkidle' });
    await page.waitForFunction(() => document.getElementById('oscIp').value === '192.168.1.50', { timeout: 10000 });
    await page.waitForTimeout(1750); // allow scheduled checkUpd() to finish against mock
    return { context, page };
  }

  // 1. mobile 390 fullPage + metrics + Save/error flows
  {
    const { context, page } = await openPage(390, 844);
    result.stages.mobile = await page.evaluate(domMetrics, 'mobile');
    await page.screenshot({ path: `${outDir}/webpanel-${tag}-mobile.png`, fullPage: true, animations: 'disabled' });

    // Switch to Settings and click Save (POST field set identity test).
    await page.locator('.tabs button').nth(1).click();
    await page.waitForSelector('#p1', { state: 'visible' });
    const postsBefore = JSON.parse(fs.readFileSync(args.postLog, 'utf8')).length;
    await page.click('#saveBtn');
    await page.waitForFunction((n) => {
      const m = document.getElementById('msg');
      return m.textContent.length > 0;
    }, postsBefore, { timeout: 8000 });
    await page.waitForTimeout(200);
    const posts = JSON.parse(fs.readFileSync(args.postLog, 'utf8'));
    const lastPost = posts[posts.length - 1] || { keysInOrder: [] };
    const msgText = await page.evaluate(() => document.getElementById('msg').textContent);

    // Invalid IP validation UX check.
    await page.fill('#oscIp', '999.10.0.1');
    await page.click('#saveBtn');
    await page.waitForTimeout(150);
    const invalidInfo = await page.evaluate(() => {
      const c = document.getElementById('cfgerr');
      const ip = document.getElementById('oscIp');
      return {
        display: c.style.display, text: c.textContent, outline: ip.style.outline,
        activeElementId: document.activeElement ? document.activeElement.id : '',
      };
    });
    result.saveFlow = {
      postCountDelta: posts.length - postsBefore,
      saveMsgText: msgText,
      savePostKeysSorted: [...lastPost.keysInOrder].sort(),
      savePostFieldCount: lastPost.keysInOrder.length,
      savePostFieldsSample: lastPost.fields,
      invalidIpCheck: invalidInfo,
    };
    await context.close();
  }

  // 2. 360px narrow mobile
  {
    const { context, page } = await openPage(360, 800);
    result.stages.mobile360 = await page.evaluate(domMetrics, 'mobile360');
    await page.screenshot({ path: `${outDir}/webpanel-${tag}-mobile-360.png`, fullPage: true, animations: 'disabled' });
    await context.close();
  }

  // 3. desktop 1366
  {
    const { context, page } = await openPage(1366, 900);
    result.stages.desktop = await page.evaluate(domMetrics, 'desktop');
    await page.screenshot({ path: `${outDir}/webpanel-${tag}-desktop.png`, fullPage: true, animations: 'disabled' });
    await context.close();
  }

  // 4. RU -> EN toggle on Settings page, overflow & DOM text checks, then back to RU
  {
    const { context, page } = await openPage(390, 844);
    await page.click('#langBtn');
    await page.waitForFunction(() => document.documentElement.lang === 'en' && document.getElementById('langBtn').textContent === 'RU');
    await page.locator('.tabs button').nth(1).click();
    await page.waitForTimeout(250);
    const enCheck = await page.evaluate(() => ({
      htmlLang: document.documentElement.lang,
      tabSettings: document.querySelector('[data-t="tabSettings"]').textContent,
      lOpMode: document.querySelector('[data-t="lOpMode"]').textContent,
      bSave: document.getElementById('saveBtn').textContent,
      wReboot: document.querySelector('[data-t="wReboot"]').textContent,
      phNetName: document.getElementById('ssid').placeholder,
      statText: document.getElementById('stat').textContent,
    }));
    result.stages.altlangEn = await page.evaluate(domMetrics, 'mobileAltLangEn');
    await page.screenshot({ path: `${outDir}/webpanel-${tag}-mobile-altlang.png`, fullPage: true, animations: 'disabled' });
    await page.click('#langBtn');
    await page.waitForFunction(() => document.documentElement.lang === 'ru');
    const backRu = await page.evaluate(() => ({
      htmlLang: document.documentElement.lang,
      tabSettings: document.querySelector('[data-t="tabSettings"]').textContent,
    }));
    result.langCheck = {
      enCheck,
      backRu,
      clean: enCheck.htmlLang === 'en' && enCheck.tabSettings === 'Settings' && enCheck.lOpMode === 'Operating mode' && enCheck.bSave === 'Save' && backRu.htmlLang === 'ru' && backRu.tabSettings === 'Настройки',
    };
    await context.close();
  }

  // 5. Expanded all tabs and cards in one frame (DOM screenshot-only visibility override, same for before & after)
  {
    const { context, page } = await openPage(390, 844);
    for (let i = 0; i < 5; i++) await page.locator('.tabs button').nth(i).click();
    await page.evaluate(async () => {
      await qcues();
      await qtest();
      await qactive();
    });
    await page.waitForTimeout(300);
    await page.evaluate(() => {
      document.querySelectorAll('.page').forEach((p) => { p.style.display = 'block'; });
      document.querySelectorAll('.card').forEach((c) => { c.style.display = 'block'; });
      document.querySelectorAll('#b_out,#b_radio,#b_keys,#b_wifi,#b_osc').forEach((b) => { b.style.display = 'block'; });
    });
    await page.waitForTimeout(200);
    result.stages.expanded = await page.evaluate(domMetrics, 'expanded');
    await page.screenshot({ path: `${outDir}/webpanel-${tag}-mobile-expanded.png`, fullPage: true, animations: 'disabled' });
    await context.close();
  }

  fs.writeFileSync(`${outDir}/webpanel-${tag}-dom.json`, JSON.stringify(result, null, 2));
  console.log(`WEBRUN_OK tag=${tag} pageErrors=${result.pageErrors.length} external=${result.externalRequests.length} overflowMobile=${result.stages.mobile.overflowX} overflow360=${result.stages.mobile360.overflowX}`);
} catch (e) {
  console.error('WEBRUN_FAIL', e);
  try { fs.writeFileSync(`${outDir}/webpanel-${tag}-error.txt`, String(e && e.stack ? e.stack : e)); } catch (_) {}
  process.exitCode = 1;
} finally {
  if (browser) await browser.close();
}
