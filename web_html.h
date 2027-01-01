// GO-GO web UI: single embedded page (dark soundkorb style).
// Served from PROGMEM; talks to the JSON API in web_ui.cpp.
#pragma once

const char WEB_PAGE[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="ru"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#0b0e12">
<title>GO-GO</title>
<link rel="stylesheet" href="/font.css">
<style>
:root{color-scheme:dark;--bg:#0b0e12;--card:#161c24;--card2:#10151c;--line:rgba(255,255,255,.12);--tx:#f4f2ef;--mut:#bcc4cc;--acc:#5cb2a2;--ok:#8ec9a8;--sel:#d4b896;--red:#a52d26;--err:#ff8a80}
*{box-sizing:border-box;margin:0;padding:0}
html{background:var(--bg)}
body{background:var(--bg);color:var(--tx);font:15px/1.5 -apple-system,'Segoe UI',Roboto,sans-serif;padding:12px 12px calc(20px + env(safe-area-inset-bottom));max-width:760px;margin:0 auto;-webkit-tap-highlight-color:rgba(92,178,162,.16)}
button,input,select{touch-action:manipulation;font-family:inherit}
button,input,select,a{outline:none}
:focus-visible{outline:2px solid var(--acc);outline-offset:2px}
h1{font-family:'Unbounded',system-ui,sans-serif;font-weight:500;font-size:21px;letter-spacing:.04em;line-height:1.2}
h1 b{color:var(--acc);font-weight:500}
.topline{display:flex;align-items:center;justify-content:space-between;gap:12px}
#langBtn{font-weight:500;background:var(--card);border:1px solid var(--line);color:var(--tx);min-width:48px;min-height:44px;padding:8px 12px;border-radius:8px;cursor:pointer;font-size:13px;transition:background-color .15s}
#langBtn:hover{border-color:var(--acc)}
.sub{color:var(--mut);font-size:13px;margin:3px 0 12px;font-variant-numeric:tabular-nums}
.tabs{display:grid;grid-template-columns:repeat(5,1fr);gap:5px;margin:0 0 14px}
.tabs button{display:flex;flex-direction:column;align-items:center;justify-content:center;gap:5px;background:var(--card);border:1px solid var(--line);border-radius:10px;color:var(--mut);cursor:pointer;padding:8px 1px 7px;min-height:64px;transition:background-color .15s}
.tabs button:hover{border-color:rgba(92,178,162,.5);color:var(--tx)}
.tabs .ic{height:24px;width:24px;display:flex;align-items:center;justify-content:center}
.tabs .ic svg{width:22px;height:22px;stroke:currentColor;fill:none;stroke-width:1.8;stroke-linecap:round;stroke-linejoin:round}
.tabs .ic b{font-size:17px;font-weight:600;color:inherit;line-height:1}
.tabs .lbl{font-size:12px;font-weight:500;line-height:1.2;letter-spacing:0;max-width:100%;white-space:nowrap}
.tabs button.on{color:var(--acc);border-color:var(--acc);background:rgba(92,178,162,.10)}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px;margin-bottom:12px}
.kv{display:grid;grid-template-columns:1fr 1fr;gap:8px 14px;font-variant-numeric:tabular-nums}
.kv div{padding:5px 0;border-bottom:1px solid rgba(255,255,255,.07);font-size:14px;overflow-wrap:anywhere}
.kv span{color:var(--mut);display:block;font-size:12px;letter-spacing:0;text-transform:none;margin-bottom:1px}
label{display:block;color:var(--mut);font-size:13px;font-weight:500;letter-spacing:0;text-transform:none;margin:10px 0 5px}
h3+label,.row>div>label{margin-top:2px}
input,select{width:100%;min-height:44px;background:var(--card2);border:1px solid var(--line);color:var(--tx);padding:9px 11px;border-radius:8px;font-size:16px}
input:focus,select:focus{border-color:var(--acc)}
input[type="file"]{padding:9px;font-size:13px}
.row{display:grid;grid-template-columns:1fr 1fr;gap:12px;min-width:0}
.row>div{min-width:0}
.align-end{align-items:end}
.btn{display:inline-flex;align-items:center;justify-content:center;background:var(--acc);color:#0b0e12;border:1px solid transparent;padding:11px 16px;min-height:44px;border-radius:8px;font-weight:500;font-size:14px;letter-spacing:0;cursor:pointer;margin-top:12px;transition:background-color .15s;max-width:100%}
.btn:hover{background-color:#6ac0af}
.btn:disabled{opacity:.6;cursor:default}
.btn.red{background:var(--red);color:#fff}
.btn.red:hover{background-color:#bb352d}
.btn.ghost{background:var(--card2);border:1px solid var(--line);color:var(--tx)}
.btn.ghost:hover{background-color:#1c2531;border-color:rgba(255,255,255,.24)}
.wide{width:100%}
.bigbtns{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.bigbtns .btn{flex:1;min-height:64px;padding:14px;font-size:24px;font-weight:600;margin-top:0}
#rangeCard .bigbtns .btn,#rangeLogCard .bigbtns .btn{min-height:48px;padding:12px 10px;font-size:16px;font-weight:500}
#rangeCard .btn:disabled,#rangeLogCard .btn:disabled{opacity:.38;cursor:default}
canvas{width:100%;height:auto;background:#0a0f17;border-radius:8px;border:1px solid var(--line)}
.warn{color:var(--mut);font-size:14px;margin:8px 0;line-height:1.45;overflow-wrap:anywhere}
.note{background:rgba(92,178,162,.08);border:1px solid rgba(92,178,162,.24);color:var(--tx);border-radius:8px;padding:10px 12px;font-size:13px;line-height:1.45;margin:10px 0 4px}
h3{font-weight:600;font-size:15px;letter-spacing:0;text-transform:none;color:var(--tx);margin:0 0 6px}
.tgrid{display:grid;grid-template-columns:repeat(2,1fr);gap:8px;margin-top:12px}
.tgrid .btn{margin:0;padding:11px 6px;font-size:14px;min-height:48px;width:100%}
@media(min-width:600px){.tgrid{grid-template-columns:repeat(4,1fr)}body{padding:18px 20px}}
.cue{display:flex;align-items:center;gap:8px;padding:6px 4px;border-bottom:1px solid rgba(255,255,255,.07);font-size:14px}
.cue .num{color:var(--sel);min-width:30px;font-family:monospace;font-variant-numeric:tabular-nums}
.cue .nm{flex:1;min-width:0;overflow-wrap:anywhere}
.cue-btn{background:var(--card2);border:1px solid var(--line);color:var(--tx);border-radius:8px;min-width:44px;min-height:44px;padding:8px 10px;font-size:15px;cursor:pointer}
.gobig{width:100%;min-height:64px;padding:16px;font-size:28px;font-weight:600;letter-spacing:2px;margin-top:0}
.ok{color:var(--ok)} .bad{color:var(--err)}
#msg{position:fixed;top:10px;right:10px;z-index:10;max-width:calc(100vw - 20px);background:var(--acc);color:#0b0e12;padding:10px 14px;border-radius:10px;display:none;font-weight:500;font-size:14px;box-shadow:0 6px 24px rgba(0,0,0,.35)}
#cfgerr{color:var(--err);font-weight:500}
#otamsg,#upline,#qtestout{font-variant-numeric:tabular-nums}
#rtChartWrap{margin-top:12px}
#rtChartWrap svg{width:100%;height:auto;display:block;background:var(--card2);border:1px solid var(--line);border-radius:8px}
.rt-point{padding:8px 4px;border-bottom:1px solid rgba(255,255,255,.07);font-size:13px;line-height:1.45;font-variant-numeric:tabular-nums}
.rt-point b{color:var(--tx);font-weight:500}
#rtStatusLine{font-variant-numeric:tabular-nums;font-size:15px;color:var(--tx)}
#rtSaveHint{color:var(--mut)}
@media(prefers-reduced-motion:reduce){*{transition:none!important}}
</style></head><body>
<div class="topline"><h1 translate="no">GO<b>-</b>GO</h1><button id="langBtn" aria-label="Язык / Language" onclick="toggleLang()">EN</button></div>
<div class="sub" id="devline">&nbsp;</div>
<div id="msg" role="status" aria-live="polite"></div>
<div class="tabs">
<button class="on" onclick="tab(0,this)"><span class="ic" aria-hidden="true"><svg viewBox="0 0 24 24"><path d="M2 13h4l2-7 4 15 3-11 2 3h5"/></svg></span><span class="lbl" data-t="tabStatus">Статус</span></button>
<button onclick="tab(1,this)"><span class="ic" aria-hidden="true"><svg viewBox="0 0 24 24"><line x1="4" y1="7" x2="20" y2="7"/><circle cx="14" cy="7" r="2.2" fill="var(--bg)"/><line x1="4" y1="12" x2="20" y2="12"/><circle cx="9" cy="12" r="2.2" fill="var(--bg)"/><line x1="4" y1="17" x2="20" y2="17"/><circle cx="16" cy="17" r="2.2" fill="var(--bg)"/></svg></span><span class="lbl" data-t="tabSettings">Настройки</span></button>
<button onclick="tab(2,this)"><span class="ic" aria-hidden="true"><svg viewBox="0 0 24 24"><line x1="5" y1="19" x2="5" y2="11"/><line x1="10.3" y1="19" x2="10.3" y2="5"/><line x1="15.6" y1="19" x2="15.6" y2="13"/><line x1="20" y1="19" x2="20" y2="8"/></svg></span><span class="lbl" data-t="tabSpectrum">Спектр</span></button>
<button onclick="tab(4,this)"><span class="ic" aria-hidden="true"><b>Q</b></span><span class="lbl">QLab</span></button>
<button onclick="tab(3,this)"><span class="ic" aria-hidden="true"><svg viewBox="0 0 24 24"><rect x="7" y="7" width="10" height="10" rx="1.5"/><line x1="9" y1="2" x2="9" y2="7"/><line x1="15" y1="2" x2="15" y2="7"/><line x1="9" y1="17" x2="9" y2="22"/><line x1="15" y1="17" x2="15" y2="22"/><line x1="2" y1="9" x2="7" y2="9"/><line x1="2" y1="15" x2="7" y2="15"/><line x1="17" y1="9" x2="22" y2="9"/><line x1="17" y1="15" x2="22" y2="15"/></svg></span><span class="lbl" data-t="tabFirmware">Прошивка</span></button>
</div>

<main id="main">
<div class="page" id="p0">
<div class="card bigbtns">
<button class="btn" onclick="act('go')">GO</button>
<button class="btn red" onclick="act('panic')">PANIC</button>
</div>
<div class="card"><div class="kv" id="stat"></div></div>
<button class="btn ghost wide" onclick="openRangeTab()" data-t="bOpenRange">Тест дальности и отклика</button>
</div>

<div class="page" id="p1" style="display:none">
<div class="card">
<h3 data-t="hMode">Режим</h3>
<label for="mode" data-t="lOpMode">Режим работы</label><select id="mode" name="mode" onchange="vis()">
<option value="0">OSC / WiFi</option><option value="1" data-t="oBle">BLE-клавиатура</option>
<option value="2" data-t="oLoraTx">LoRa TX (пульт)</option><option value="3" data-t="oLoraRx">LoRa RX (гейтвей)</option></select>
<div id="b_out"><label for="out" data-t="lGwOut">Выход гейтвея</label><select id="out" name="out" onchange="vis()">
<option value="0" data-t="oBle">BLE-клавиатура</option><option value="1">OSC / WiFi</option></select></div>
</div>
<div class="card" id="b_radio">
<h3 data-t="hRadio">Радио LoRa</h3>
<div class="row"><div><label for="region" data-t="lRegion">Регион</label><select id="region" name="region"></select></div>
<div><label for="chan" data-t="lFreq">Частота</label><select id="chan" name="chan"></select></div></div>
</div>
<div class="card" id="b_keys">
<h3 data-t="hKeys">Клавиши BLE</h3>
<div class="row">
<div><label for="gokey" data-t="lGoKey">Клавиша GO</label><select id="gokey" name="gokey"></select><button class="btn ghost wide" onclick="captureKey('gokey',this)" data-t="bPressKey">Нажать клавишу&hellip;</button></div>
<div><label for="pankey" data-t="lPanKey">Клавиша PANIC</label><select id="pankey" name="pankey"></select><button class="btn ghost wide" onclick="captureKey('pankey',this)" data-t="bPressKey">Нажать клавишу&hellip;</button></div>
</div>
<div class="warn" data-t="wPressKey">Считывает следующую нажатую клавишу.</div>
</div>
<div class="card" id="b_wifi">
<h3 data-t="hWifi">Сеть WiFi</h3>
<label for="ssid" data-t="lNetName">Имя сети</label><input id="ssid" name="ssid" autocomplete="off" autocapitalize="none" spellcheck="false" placeholder="сеть площадки" data-tph="phNetName">
<label for="wpass" data-t="lPass">Пароль</label><input id="wpass" name="wpass" type="password" autocomplete="new-password" placeholder="оставить пустым, чтобы сохранить текущий" data-tph="phPass">
<div class="note" data-t="wWifiHint">IP цели — адрес Mac с QLab в сети площадки, порт OSC по умолчанию 53000.</div>
</div>
<div class="card" id="b_osc">
<h3 data-t="hOsc">Цель OSC</h3>
<div class="row"><div><label for="oscIp" data-t="lTargetIp">IP цели</label><input id="oscIp" name="oscIp" type="text" inputmode="decimal" autocomplete="off" spellcheck="false"></div>
<div><label for="oscPort" data-t="lPort">Порт</label><input id="oscPort" name="oscPort" type="number" inputmode="numeric" min="1" max="65535" autocomplete="off"></div></div>
<div class="row"><div><label for="goAddr" data-t="lGoAddr">Адрес GO</label><input id="goAddr" name="goAddr" type="text" autocomplete="off" autocapitalize="off" spellcheck="false"></div>
<div><label for="panAddr" data-t="lPanAddr">Адрес PANIC</label><input id="panAddr" name="panAddr" type="text" autocomplete="off" autocapitalize="off" spellcheck="false"></div></div>
</div>
<div id="cfgerr" class="warn" style="display:none;color:#ff8a80" role="alert"></div>
<button class="btn wide" id="saveBtn" onclick="saveCfg()" data-t="bSave">Сохранить</button>
<div class="note" data-t="wReboot">Смена режима или WiFi перезагружает пульт.</div>
</div>

<div class="page" id="p2" style="display:none">
<div class="card" id="rangeCard">
<h3 data-t="hRangeTest">Тест дальности и отклика</h3>
<div class="note" data-t="wRangeSafe">В тесте команды GO/PANIC не отправляются. Кнопка на пульте аварийно останавливает тест и выходит из Web Setup (WiFi платы выключается) — пульт сразу готов к обычной работе. Для обычной остановки жмите «Стоп теста» на этой странице.</div>
<div class="warn" id="rtReadyHint"></div>
<div class="bigbtns" style="margin-top:8px">
<button class="btn" id="rtSingleBtn" onclick="rtStart('single')" data-t="bRtSingle">Послать пробу</button>
<button class="btn" id="rtSeriesBtn" onclick="rtStart('series')" data-t="bRtSeries">Серия 20 проб</button>
</div>
<button class="btn red wide" id="rtStopBtn" onclick="rtStop()" disabled data-t="bRtStop">Стоп теста</button>
<div id="rtStatusLine" class="warn" aria-live="polite"></div>
<div class="kv" id="rtMetrics"></div>
<div class="warn" id="rtReasonLine" style="margin-bottom:0"></div>
</div>
<div class="card" id="rangeLogCard">
<h3 data-t="hRangeLog">Точки замера</h3>
<div class="row">
<div><label for="rtDist" data-t="lRtDist">Расстояние в метрах</label><input id="rtDist" type="text" inputmode="decimal" autocomplete="off" placeholder="25" data-tph="phRtDist"></div>
<div><label for="rtCond" data-t="lRtCond">Условия</label><select id="rtCond">
<option value="los" data-t="cLos">Прямая видимость</option>
<option value="walls" data-t="cWalls">Стены</option>
<option value="crowd" data-t="cCrowd">Зрители</option>
</select></div>
</div>
<button class="btn wide" id="rtSavePointBtn" onclick="rtSavePoint()" disabled data-t="bRtSavePoint">Записать точку замера</button>
<div class="warn" id="rtSaveHint" aria-live="polite"></div>
<div id="rtChartWrap"></div>
<div class="warn" style="font-size:12px" id="rtLegend"></div>
<div id="rtPointList"></div>
<div class="bigbtns">
<button class="btn ghost" id="rtDlJsonBtn" onclick="rtDownload('json')" data-t="bRtJson">Скачать JSON</button>
<button class="btn ghost" id="rtDlCsvBtn" onclick="rtDownload('csv')" data-t="bRtCsv">Скачать CSV</button>
</div>
<button class="btn ghost wide" id="rtClearBtn" onclick="rtClearPoints()" data-t="bRtClear">Очистить точки</button>
</div>
<div class="card">
<canvas id="spec" width="640" height="220" role="img" aria-label="Спектр радиоканала / LoRa spectrum"></canvas>
<div class="warn" data-t="wSweep">Свип ставит радиосвязь на паузу. Восстанавливается в течение секунды после остановки.</div>
<button class="btn wide" id="sw" onclick="spec()" data-t="bStartSweep">Начать свип</button>
</div>
</div>

<div class="page" id="p4" style="display:none">
<div class="card">
<h3 data-t="hConn">Подключение</h3>
<div class="warn"><span data-t="wQlab">Нужен режим OSC — цель:</span> <b id="qtarget">&mdash;</b>. <span data-t="wQlabPass">Если у воркспейса QLab есть код доступа, сначала подключитесь ниже.</span></div>
<div class="row align-end"><div><label for="qpass" data-t="lQPass">Код QLab</label><input id="qpass" name="qpass" type="text" autocomplete="off" placeholder="необязательно" data-tph="phPasscode"></div>
<div><button class="btn ghost wide" style="margin-top:0" onclick="qconnect()" data-t="bConnect">Подключить</button></div></div>
<button class="btn ghost wide" onclick="qtest()" data-t="bTestConn">Проверить связь</button>
<div id="qtestout" class="warn" aria-live="polite"></div>
</div>
<div class="card">
<button class="btn gobig" onclick="qcmd('/go')">GO</button>
<div class="tgrid">
<button class="btn red" onclick="qcmd('/panic')">Panic</button>
<button class="btn ghost" onclick="qcmd('/pause')" data-t="bPause">Пауза</button>
<button class="btn ghost" onclick="qcmd('/resume')" data-t="bResume">Продолжить</button>
<button class="btn ghost" onclick="qcmd('/stop')" data-t="bStop">Стоп</button>
<button class="btn ghost" onclick="qcmd('/playhead/previous')">&#9650; <span data-t="bPrev">Пред.</span></button>
<button class="btn ghost" onclick="qcmd('/playhead/next')">&#9660; <span data-t="bNext">След.</span></button>
<button class="btn ghost" onclick="qcmd('/load')" data-t="bLoad">Загрузить</button>
<button class="btn ghost" onclick="qcmd('/reset')" data-t="bReset">Сброс</button>
</div>
</div>
<div class="card">
<h3 data-t="hCueList">Список кью</h3>
<div id="qcues" class="warn" data-t="tPressRefresh">Нажмите «Обновить», чтобы загрузить воркспейс.</div>
<button class="btn ghost wide" onclick="qcues()" data-t="bRefresh">Обновить</button>
</div>
<div class="card">
<h3 data-t="hActiveCues">Активные кью</h3>
<div id="qactive">&mdash;</div>
</div>
</div>

<div class="page" id="p3" style="display:none">
<div class="card">
<h3 data-t="lOnlineUpd">Обновление онлайн</h3>
<div id="upline" class="warn" aria-live="polite" data-t="wInternet">Нужен интернет через сеть площадки.</div>
<button class="btn ghost wide" onclick="checkUpd()" data-t="bCheckUpd">Проверить обновления</button>
<button class="btn wide" id="instBtn" style="display:none" onclick="installUpd()" data-t="bInstallUpd">Установить обновление</button>
</div>
<div class="card">
<label for="fw" data-t="lManualFw">Файл прошивки вручную (.bin)</label><input type="file" id="fw">
<button class="btn wide" id="otaBtn" onclick="ota()" data-t="bUploadFlash">Загрузить и прошить</button>
<div class="warn" id="otamsg" aria-live="polite"></div>
<button class="btn ghost wide" onclick="act('reboot')" data-t="bRebootDev">Перезагрузить устройство</button>
<button class="btn red wide" onclick="factoryResetWeb()" data-t="bFactoryReset">Сброс к заводским</button>
</div>
</div>
</main>

<script>
let specOn=false,cfg=null;
// Two-language dictionary: [ru, en] pairs, keyed by the data-t attribute
// name used on static elements (applyLang() walks those) and referenced
// directly as T.key[lang] from JS for dynamically-built strings. Owner
// v16.19+ OLED statuses are localized too, and everything people type into
// on a computer is readable in either language via one toggle.
const T={
tabStatus:['Статус','Status'],tabSettings:['Настройки','Settings'],tabSpectrum:['Спектр','Spectrum'],tabFirmware:['Прошивка','Firmware'],
hMode:['Режим','Mode'],lOpMode:['Режим работы','Operating mode'],oBle:['BLE-клавиатура','BLE keyboard'],
oLoraTx:['LoRa TX (пульт)','LoRa TX (remote)'],oLoraRx:['LoRa RX (гейтвей)','LoRa RX (gateway)'],lGwOut:['Выход гейтвея','Gateway output'],
hRadio:['Радио LoRa','LoRa radio'],lRegion:['Регион','Region'],lFreq:['Частота','Frequency'],
hKeys:['Клавиши BLE','Keyboard output'],lGoKey:['Клавиша GO','GO key'],lPanKey:['Клавиша PANIC','PANIC key'],
bPressKey:['Нажать клавишу…','Press a key…'],
wPressKey:['«Нажать клавишу» считывает следующую клавишу с клавиатуры этого компьютера — быстрее, чем выбирать из списка, и не ограничено пресетами.',
'"Press a key" reads the next key you press on this computer\'s own keyboard - quicker than picking from the list, and not limited to the presets.'],
hWifi:['Сеть WiFi','WiFi network'],lNetName:['Имя сети','Network name'],phNetName:['сеть площадки','venue WiFi'],
lPass:['Пароль','Password'],phPass:['пусто = текущий','empty = keep current'],
hOsc:['Цель OSC','OSC target'],lTargetIp:['IP Mac с QLab','Mac IP (QLab)'],lPort:['Порт OSC','OSC port'],lGoAddr:['Адрес GO','GO address'],lPanAddr:['Адрес PANIC','PANIC address'],
bSave:['Сохранить','Save'],wReboot:['Смена режима, выхода, региона или частоты перезагружает пульт. При смене WiFi эта страница отключится — откройте панель заново по IP на экране пульта (или gogo.local).','Mode, output, region or frequency changes reboot the remote. Changing WiFi disconnects this page — reopen the panel at the IP on the OLED (or gogo.local).'],
wSweep:['Свип ставит радиосвязь на паузу. Восстанавливается в течение секунды после остановки.','Sweeping pauses the radio link. It reconnects within a second after stop.'],
bStartSweep:['Начать свип','Start sweep'],bStopSweep:['Остановить свип','Stop sweep'],
hConn:['Подключение','Connection'],
wQlab:['Нужен режим OSC с целью, заданной в Настройках — цель:','Needs OSC mode with the target set in Settings — target:'],
wQlabPass:['Если у воркспейса QLab есть код доступа, сначала подключитесь ниже.','If the QLab workspace has a passcode, connect below first.'],
phPasscode:['необязательно','optional'],
bConnect:['Подключить','Connect'],bTestConn:['Проверить связь','Test connection'],
bPause:['Пауза','Pause'],bResume:['Продолжить','Resume'],bStop:['Стоп','Stop'],bPrev:['Пред.','Prev'],bNext:['След.','Next'],
bLoad:['Загрузить','Load'],bReset:['Сброс','Reset'],
hCueList:['Список кью','Cue list'],tPressRefresh:['Нажмите «Обновить», чтобы загрузить воркспейс.','Press Refresh to load the workspace.'],
bRefresh:['Обновить','Refresh'],hActiveCues:['Активные кью','Active cues'],
lOnlineUpd:['Обновление онлайн','Online update'],wInternet:['Нужен интернет через сеть площадки.','Needs internet through the venue WiFi.'],
bCheckUpd:['Проверить обновления','Check for updates'],bInstallUpd:['Установить обновление','Install update'],
lManualFw:['Файл прошивки вручную (.bin)','Manual firmware file (.bin)'],bUploadFlash:['Загрузить и прошить','Upload & flash'],
bRebootDev:['Перезагрузить устройство','Reboot device'],
bFactoryReset:['Сброс к заводским','Factory reset'],
mFactoryConfirm:['Стереть все настройки, WiFi и привязки BLE и перезагрузить устройство?','Erase all settings, WiFi and BLE pairings and reboot the device?'],
mResetting:['Сброс настроек…','Resetting settings…'],
mSent:['отправлено','sent'],
lModeK:['Режим','Mode'],lLink:['Связь','Link'],lNoLink:['нет связи','no link'],
lRegionFreq:['Регион / частота','Region / freq'],lAuto:[' (авто)',' (auto)'],
lPeer:['Партнёр','Peer'],lRssiSnr:['RSSI / SNR','RSSI / SNR'],lPackets:['Пакетов TX / RX','TX / RX packets'],
lConnected:['подключено','connected'],lWaiting:['ожидание','waiting'],lKeysGP:['Клавиши GO / PANIC','GO / PANIC keys'],
lNoNet:['нет сети','no network'],lOscTarget:['Цель OSC','OSC target'],lBattery:['Батарея','Battery'],lDeviceId:['ID устройства','Device ID'],
mChecking:['Проверка…','Checking…'],mUpdAvail:['Доступно обновление: ','Update available: '],mInstalled:[' (установлено ',' (installed '],
mUpToDate:['У вас последняя версия (','You have the latest version ('],mCheckFail:['Проверка не удалась','Check failed'],
mNewerThanStable:['У вас установлена тестовая версия {cur} — новее стабильной на сайте ({latest}). Обновление не требуется.','You have test version {cur} installed — newer than the stable release on the site ({latest}). No update needed.'],
mFlashing:['Загрузка и прошивка… не выключайте питание','Downloading & flashing… do not power off'],
mDoneReboot:['Готово — перезагрузка','Done — rebooting'],mError:['ОШИБКА: ','FAILED: '],mRebootingDev:['Устройство перезагружается…','Device rebooting…'],
oAuto:['Авто (RX выбирает, TX следует)','Auto (RX picks, TX follows)'],
mSaved:['Сохранено — перезагрузка…','Saved — rebooting…'],mSavedOnly:['Сохранено','Saved'],
mKeyUnsupported:['Клавиша не поддерживается: ','Key not supported: '],mKeySet:[': клавиша задана — не забудьте Сохранить',' key set - remember to Save'],
mPressAnyKey:['Нажмите любую клавишу…','Press any key…'],
mTesting:['Проверка…','Testing…'],mNoReply:['Нет ответа: ','No reply: '],mCheckOsc:[' — проверьте IP/порт цели OSC (Настройки) и QLab → Settings → Network → OSC access.',
' - check OSC target IP/port (Settings) and QLab → Settings → Network → OSC access.'],
mQlabReplied:['QLab ответил','QLab replied'],mVersion:[' — версия ',' - version '],mReqFailed:['Запрос не удался','Request failed'],
mConnectSent:['connect отправлен','connect sent'],
mLoadingCues:['Загрузка…','Loading…'],mEmpty:['пусто','empty'],mFail:['ошибка','failed'],
mChooseBin:['выберите файл .bin','choose a .bin'],mUploading:['Загрузка… не выключайте питание','Uploading… do not power off'],
mDoneRebootShort:['Готово — перезагрузка','Done — rebooting'],mErrorShort:['ОШИБКА','FAILED'],
mLostConnCheck:['Связь с устройством потеряна. Проверьте питание и экран: при успехе версия обновится после перезагрузки.','Connection to the device was lost. Check power and the screen: on success the version updates after reboot.'],
err_oscIp:['Проверьте IP цели: четыре числа 0–255 через точку, например 192.168.1.50.','Check target IP: four numbers 0-255 separated by dots, e.g. 192.168.1.50.'],
err_oscPort:['Проверьте порт OSC: целое число от 1 до 65535 (по умолчанию 53000).','Check OSC port: integer from 1 to 65535 (default 53000).'],
err_oscAddr:['Адрес OSC должен начинаться с «/», без пробелов, длиной от 2 до 31 символа (например /go и /panic).','OSC address must start with "/" without spaces, 2 to 31 characters long (e.g. /go and /panic).'],
err_key:['Выберите клавишу из списка или через «Нажать клавишу…».','Choose a key from the list or via "Press a key…".'],
err_mode:['Проверьте выбранный режим и выход гейтвея.','Check the selected mode and gateway output.'],
err_region:['Проверьте регион и канал LoRa.','Check LoRa region and channel.'],
err_chan:['Выберите «Авто» или канал из сетки выбранного региона.','Choose Auto or a channel from the selected region grid.'],
err_wifi:['Имя сети — до 32 символов, пароль WiFi — до 64.','SSID up to 32 characters, WiFi password up to 64.'],
err_net:['Устройство не ответило. Настройки не сохранены — проверьте WiFi и повторите.','Device did not respond. Settings were not saved - check WiFi and try again.'],
err_default:['Настройки отклонены устройством. Проверьте значения полей.','Settings rejected by the device. Check field values.'],
lQPass:['Код QLab','QLab pass'],wWifiHint:['IP цели — адрес Mac с QLab в сети площадки, порт OSC по умолчанию 53000.','Target IP is the Mac with QLab on the venue network, default OSC port 53000.'],
bOpenRange:['Тест дальности и отклика','Range & response test'],
hRangeTest:['Тест дальности и отклика','Range & response test'],
wRangeSafe:['В тесте команды GO/PANIC не отправляются. Кнопка на пульте аварийно останавливает тест и выходит из Web Setup (WiFi платы выключается) — пульт сразу готов к обычной работе. Для обычной остановки жмите «Стоп теста» на этой странице.','Test probes never trigger GO/PANIC. The remote button emergency-stops the test and exits Web Setup (board WiFi turns off) — the remote is immediately ready for normal use. For a normal stop, use the Stop test button on this page.'],
bRtSingle:['Послать пробу','Send single probe'],bRtSeries:['Серия 20 проб','20-probe series'],bRtStop:['Стоп теста','Stop test'],
hRangeLog:['Точки замера','Measurement points'],lRtDist:['Расстояние в метрах','Distance in meters'],phRtDist:['например 25','e.g. 25'],
lRtCond:['Условия','Conditions'],cLos:['Прямая видимость','Line of sight'],cWalls:['Стены','Walls'],cCrowd:['Зрители','Audience'],
bRtSavePoint:['Записать точку замера','Record point'],bRtJson:['Скачать JSON','Download JSON'],bRtCsv:['Скачать CSV','Download CSV'],
bRtClear:['Очистить точки','Clear points'],
mRtNeedMode:['Тест запускается на пульте в режиме LoRa TX с привязанным гейтвеем (Pair RX). На гейтвее ответы идут автоматически.','Run the test on the remote in LoRa TX mode paired with a gateway (Pair RX). The gateway answers automatically.'],
mRtBusy:['Сначала дождитесь завершения боевой команды или выберите режим LoRa TX и привязку.','Wait for the combat command or select LoRa TX mode with a paired gateway.'],
mRtFirst:['Сначала сделайте пробу или серию','Run a probe or series first'],
mRtBadDist:['Укажите расстояние в метрах числом (например 25 или 25,5)','Enter distance in meters (e.g. 25 or 25.5)'],
mRtChangedDist:['Расстояние изменилось — сделайте новую пробу или серию для этого расстояния','Distance changed — run a probe or series for this distance'],
mRtRunSingle:['Идёт проба…','Sending probe…'],mRtRunSeries:['Идёт проба','Probe'],mRtOf:[' из ',' of '],
mRtDoneOk:['Дошло','Received'],mRtLost:['Потери','Loss'],mRtReadyToSave:['Результат готов — нажмите «Записать точку замера».','Result ready — tap Record point to save.'],mRtJustSaved:['Точка записана. Для следующей укажите расстояние и сделайте новую серию.','Point recorded. For the next one set distance and run a new series.'],
mRtStopBtn:['Остановлено кнопкой пульта — обычный режим','Stopped by remote button — normal mode'],
mRtStopManual:['Тест остановлен — обычный режим','Test stopped — normal mode'],
mRtStopTmo:['Тест остановлен по таймауту — обычный режим','Test stopped on timeout — normal mode'],
mRtNetErr:['Связь с пультом прервалась. Тест на плате сам завершится или остановится по таймауту.','Connection to remote lost. The test on the board finishes or stops by timeout automatically.'],
mRtOfflineHint:['Связь потеряна — дождитесь возврата связи с пультом.','Connection lost — wait for link to the remote to return.'],mRtStoppedNoSave:['Тест остановлен — для записи сделайте новую полную серию.','Test stopped — run a new full series to record a point.'],
mRtEmpty:['Пока нет точек — сделайте первую пробу','No points yet — run the first probe'],
mRtClearConfirm:['Удалить все записанные точки замера? Это действие нельзя отменить.','Delete all recorded measurement points? This cannot be undone.'],
lRtLoss:['Потери, %','Loss, %'],lRtRtt:['RTT медиана, мс','RTT median, ms'],lRtRssi:['RSSI своего приёма, dBm','Own RX RSSI, dBm'],
lRtSnr:['SNR своего приёма, dB','Own RX SNR, dB'],lRtGwRssi:['RSSI на гейтвее, dBm','Gateway RX RSSI, dBm'],
lRtGwSnr:['SNR на гейтвее, dB','Gateway RX SNR, dB'],
noteRtExport:['измерено на плате, тестер дальности','measured on board, range tester'],
mRtLegend:['Цвет точек — % потерь: зелёный 0–5%, песочный 5–20%, красный выше 20%. Ось X — метры, ось Y — % потерь.','Point color is loss %: green 0-5%, sand 5-20%, red over 20%. X axis is meters, Y axis is loss %.'],
};
let lang=localStorage.getItem('gogoLang')||'ru';
function li(){return lang=='ru'?0:1;}
function t(k){return T[k]?T[k][li()]:k;}
function applyLang(){document.querySelectorAll('[data-t]').forEach(el=>el.textContent=t(el.dataset.t));
document.querySelectorAll('[data-tph]').forEach(el=>el.placeholder=t(el.dataset.tph));
document.getElementById('langBtn').textContent=lang=='ru'?'EN':'RU';
document.documentElement.lang=lang;
document.getElementById('sw').textContent=specOn?t('bStopSweep'):t('bStartSweep');}
function toggleLang(){lang=lang=='ru'?'en':'ru';localStorage.setItem('gogoLang',lang);applyLang();if(typeof rtRenderAll==='function')rtRenderAll();poll();}
applyLang();
// Browser KeyboardEvent.code -> USB HID usage code (same table the boards
// speak over BLE HID). Covers letters, digits, function keys and the usual
// navigation/editing keys - standard USB HID Usage Page 0x07 values.
const HID_CODE={Space:0x2C,Enter:0x28,Escape:0x29,Backspace:0x2A,Tab:0x2B,
CapsLock:0x39,PrintScreen:0x46,ScrollLock:0x47,Pause:0x48,Insert:0x49,
Home:0x4A,PageUp:0x4B,Delete:0x4C,End:0x4D,PageDown:0x4E,
ArrowRight:0x4F,ArrowLeft:0x50,ArrowDown:0x51,ArrowUp:0x52,
Minus:0x2D,Equal:0x2E,BracketLeft:0x2F,BracketRight:0x30,Backslash:0x31,
Semicolon:0x33,Quote:0x34,Backquote:0x35,Comma:0x36,Period:0x37,Slash:0x38};
for(let i=0;i<26;i++)HID_CODE['Key'+String.fromCharCode(65+i)]=0x04+i;
for(let i=1;i<=9;i++)HID_CODE['Digit'+i]=0x1E+(i-1);
HID_CODE.Digit0=0x27;
for(let i=1;i<=12;i++)HID_CODE['F'+i]=0x3A+(i-1);
function captureKey(selectId,btn){
let sel=document.getElementById(selectId);
let old=btn.textContent;btn.textContent=t('mPressAnyKey');btn.disabled=true;
function onKey(e){
e.preventDefault();e.stopPropagation();
window.removeEventListener('keydown',onKey,true);
btn.textContent=old;btn.disabled=false;
let code=HID_CODE[e.code];
if(code===undefined){toast(t('mKeyUnsupported')+e.code);return;}
if(!sel.querySelector('option[value="'+code+'"]'))
sel.insertAdjacentHTML('beforeend','<option value="'+code+'">'+(e.key.length==1?e.key.toUpperCase():e.code)+'</option>');
sel.value=code;
toast((selectId=='gokey'?'GO':'PANIC')+t('mKeySet'));
}
window.addEventListener('keydown',onKey,true);
}
function tab(i,b){document.querySelectorAll('.page').forEach(p=>p.style.display=(p.id=='p'+i)?'':'none');
document.querySelectorAll('.tabs button').forEach(x=>x.classList.remove('on'));b.classList.add('on');}
function toast(txt){let m=document.getElementById('msg');m.textContent=txt;m.style.display='block';setTimeout(()=>m.style.display='none',2500);}
async function act(a){await fetch('/api/'+a,{method:'POST'});toast(a.toUpperCase()+' '+t('mSent'));}
function kv(k,v){return '<div><span>'+k+'</span>'+v+'</div>';}
function show(id,on){document.getElementById(id).style.display=on?'':'none';}
function vis(){let m=+document.getElementById('mode').value,o=+document.getElementById('out').value;
show('b_out',m==3);
show('b_radio',m==2||m==3);
show('b_keys',m==1||(m==3&&o==0));
show('b_wifi',m==0||(m==3&&o==1));
show('b_osc',m==0||(m==3&&o==1));}
async function poll(){try{
let s=await(await fetch('/api/status')).json();if(s&&s.ver)rtFwVer=s.ver;
document.getElementById('devline').textContent=s.name+' · '+s.ver;
let lora=s.mode==2||s.mode==3, bleOut=s.mode==1||(s.mode==3&&s.out==0), oscOut=s.mode==0||(s.mode==3&&s.out==1);
let h=kv(t('lModeK'),s.modeName);
if(lora)h+=kv(t('lLink'),s.link?'<b class="ok">OK</b>':'<b class="bad">'+t('lNoLink')+'</b>')
+kv(t('lRegionFreq'),s.region+' '+s.freq.toFixed(2)+' MHz'+(s.auto?t('lAuto'):''))
+kv(t('lPeer'),s.peer||'—')+kv(t('lRssiSnr'),s.rssi+' dBm / '+s.snr.toFixed(1))
+kv(t('lPackets'),s.tx+' / '+s.rx);
if(bleOut)h+=kv('BLE',s.ble?'<b class="ok">'+t('lConnected')+'</b>':'<b class="bad">'+t('lWaiting')+'</b>')
+kv(t('lKeysGP'),s.goKey+' / '+s.panicKey);
if(oscOut)h+=kv('WiFi',s.wifi?('<b class="ok">'+s.ip+'</b>'):'<b class="bad">'+t('lNoNet')+'</b>')
+kv(t('lOscTarget'),s.osc);
h+=kv(t('lBattery'),s.batt>=0?s.batt+'%':'USB')+kv(t('lDeviceId'),s.id);
document.getElementById('stat').innerHTML=h;
let qt=document.getElementById('qtarget');if(qt)qt.textContent=s.osc;if(typeof rtOffline!=='undefined'&&rtOffline){rtKickPoll();}}catch(e){}}
async function loadCfg(){cfg=await(await fetch('/api/config')).json();
let r=document.getElementById('region');r.innerHTML=cfg.regions.map((n,i)=>'<option value="'+i+'">'+n+'</option>').join('');
r.value=cfg.region;fillChan();
document.getElementById('chan').value=cfg.freqAuto?'auto':String(cfg.chan);
let ks=cfg.keys.map(k=>'<option value="'+k.c+'">'+k.n+'</option>').join('');
document.getElementById('gokey').innerHTML=ks;document.getElementById('pankey').innerHTML=ks;
for(let[i,v]of[['mode',cfg.mode],['out',cfg.out],['gokey',cfg.goKey],['pankey',cfg.panicKey],
['oscIp',cfg.oscIp],['oscPort',cfg.oscPort],['goAddr',cfg.go],['panAddr',cfg.panic],['ssid',cfg.ssid]])
document.getElementById(i).value=v;
vis();}
function parseFwVer(s){
if(typeof s!='string')return null;
let m=s.match(/^v?(\d{1,6})\.(\d{1,6})(?:\.(\d{1,6}))?(?:-rc(\d{1,6}))?$/);
if(!m)return null;
for(let g of [m[1],m[2],m[3],m[4]]){if(g&&g.length>1&&g[0]=='0')return null;}
return {maj:Number(m[1]),min:Number(m[2]),patch:m[3]?Number(m[3]):0,rc:m[4]!==undefined?Number(m[4]):null};}
function compareFwVer(a,b){
let x=parseFwVer(a),y=parseFwVer(b);if(!x||!y)return 0;
if(x.maj!==y.maj)return x.maj>y.maj?1:-1;
if(x.min!==y.min)return x.min>y.min?1:-1;
if(x.patch!==y.patch)return x.patch>y.patch?1:-1;
if((x.rc===null)!==(y.rc===null))return x.rc===null?1:-1;
if(x.rc!==null&&x.rc!==y.rc)return x.rc>y.rc?1:-1;
return 0;}
let updReady=false,updLatest='',updCur='';
async function checkUpd(){updReady=false;updLatest='';updCur='';
document.getElementById('instBtn').style.display='none';
document.getElementById('upline').textContent=t('mChecking');
try{let r=await(await fetch('/api/otacheck')).json();
if(r.err){document.getElementById('upline').textContent=t('mCheckFail')+': '+r.err;return;}
updCur=r.cur||'';
let cmp=r.latest?compareFwVer(r.latest,r.cur):0;
if(r.latest&&cmp>0){updReady=true;updLatest=r.latest;
document.getElementById('upline').innerHTML='<b class="ok">'+t('mUpdAvail')+r.latest+'</b>'+t('mInstalled')+r.cur+')';
document.getElementById('instBtn').style.display='';
toast(t('mUpdAvail')+r.latest);}
else if(r.latest&&cmp<0){document.getElementById('upline').innerHTML='';
document.getElementById('upline').textContent=t('mNewerThanStable').replace('{cur}',updCur).replace('{latest}',r.latest);}
else if(r.latest){document.getElementById('upline').innerHTML='';
document.getElementById('upline').textContent=t('mUpToDate')+r.cur+')';}
else document.getElementById('upline').textContent=t('mCheckFail');}
catch(e){document.getElementById('upline').textContent=t('mCheckFail');}}
async function installUpd(){if(!updReady||!updLatest||!updCur||compareFwVer(updLatest,updCur)<=0)return;
let b=document.getElementById('instBtn');b.disabled=true;
document.getElementById('upline').textContent=t('mFlashing');
try{let resp=await fetch('/api/otainstall',{method:'POST',body:new FormData()});
let r=await resp.json();
if(resp.ok&&r.ok){updReady=false;b.style.display='none';document.getElementById('upline').textContent=t('mDoneReboot');}
else{document.getElementById('upline').textContent=t('mError')+(r.err||resp.status);b.disabled=false;}}
catch(e){document.getElementById('upline').textContent=t('mLostConnCheck');b.disabled=false;}}
setTimeout(checkUpd,1500);
function fillChan(){let c=document.getElementById('chan');
let ri=parseInt(document.getElementById('region').value,10)||0;
let list=(cfg.grids&&cfg.grids[ri])?cfg.grids[ri]:cfg.channels;
let prev=c.value||'auto';
c.innerHTML='<option value="auto">'+t('oAuto')+'</option>'+
list.map((f,i)=>'<option value="'+i+'">'+f.toFixed(2)+' MHz</option>').join('');
let idx=parseInt(prev,10);
let ok=(prev=='auto')||(!isNaN(idx)&&idx>=0&&idx<list.length);
c.value=ok?prev:'auto';}
document.getElementById('region').addEventListener('change',fillChan);
function validIPv4Js(v){
if(!v||v.length>15)return false;
let parts=v.split('.');
if(parts.length!=4)return false;
for(let p of parts){if(!/^\d{1,3}$/.test(p))return false;if(p.length>1&&p[0]=='0')return false;if(parseInt(p,10)>255)return false;}
return true;}
function validOscAddrJs(v){
if(!v||v[0]!='/'||v.length<2||v.length>31)return false;
return /^[\x21-\x7e]+$/.test(v)&&!/[#*,?\[\]{}]/.test(v);}
function showCfgErr(code){
let box=document.getElementById('cfgerr');
let key=T['err_'+code]?'err_'+code:'err_default';
box.textContent=t(key);box.style.display='block';toast(t(key));
let map={oscIp:['oscIp'],oscPort:['oscPort'],oscAddr:['goAddr','panAddr'],key:['gokey','pankey'],mode:['mode','out'],region:['region','chan'],chan:['chan'],wifi:['ssid','wpass']};
let firstBad=null;for(let id of(map[code]||[])){let el=document.getElementById(id);if(el){el.style.outline='2px solid #e5484d';if(!firstBad)firstBad=el;}}if(firstBad&&firstBad.focus)try{firstBad.focus();}catch(e){}}
async function saveCfg(){
let box=document.getElementById('cfgerr');box.style.display='none';
for(let id of['oscIp','oscPort','goAddr','panAddr','gokey','pankey','mode','out','region','chan'])document.getElementById(id).style.outline='';
let ip=document.getElementById('oscIp').value.trim();
let port=document.getElementById('oscPort').value.trim();
let ga=document.getElementById('goAddr').value.trim(),pa=document.getElementById('panAddr').value.trim();
if(!validIPv4Js(ip)){showCfgErr('oscIp');return;}
if(!/^\d{1,5}$/.test(port)||parseInt(port,10)<1||parseInt(port,10)>65535){showCfgErr('oscPort');return;}
if(!validOscAddrJs(ga)||!validOscAddrJs(pa)){showCfgErr('oscAddr');return;}
document.getElementById('oscIp').value=ip;document.getElementById('oscPort').value=port;
document.getElementById('goAddr').value=ga;document.getElementById('panAddr').value=pa;
let f=new FormData();
for(let i of['mode','out','region','gokey','pankey','oscIp','oscPort','goAddr','panAddr'])
f.append(i,document.getElementById(i).value);
f.append('chan',document.getElementById('chan').value);
let ns=document.getElementById('ssid').value,np=document.getElementById('wpass').value;
if(ns!=cfg.ssid||np){f.append('ssid',ns);f.append('wpass',np);}
let sb=document.getElementById('saveBtn');sb.disabled=true;
try{
let resp=await fetch('/api/config',{method:'POST',body:f});
let r=await resp.json();
if(!resp.ok||r.err){sb.disabled=false;showCfgErr(r.err||'default');return;}
sb.disabled=false;
document.getElementById('wpass').value='';
toast(r.reboot?t('mSaved'):t('mSavedOnly'));
}catch(e){sb.disabled=false;showCfgErr('net');}}
async function spec(){specOn=!specOn;
document.getElementById('sw').textContent=specOn?t('bStopSweep'):t('bStartSweep');
await fetch('/api/spectrum?on='+(specOn?1:0),{method:'POST'});
if(specOn)drawLoop();}
async function drawLoop(){if(!specOn)return;
try{let s=await(await fetch('/api/spectrum')).json();
let c=document.getElementById('spec'),x=c.getContext('2d');
x.fillStyle='#05080e';x.fillRect(0,0,640,220);
x.fillStyle='#39d353';
for(let i=0;i<64;i++){let h=s.levels[i]*4.5;x.fillRect(i*10,200-h,8,h);}
x.strokeStyle='#f2c53d';x.setLineDash([4,4]);
let mx=(s.freq-s.from)/(s.to-s.from)*640;x.beginPath();x.moveTo(mx,10);x.lineTo(mx,200);x.stroke();x.setLineDash([]);
x.fillStyle='#8fa1b8';x.font='12px monospace';
x.fillText(s.from.toFixed(1),4,215);x.fillText(s.to.toFixed(1),600,215);
x.fillText(s.freq.toFixed(2)+' MHz',Math.min(mx+4,540),22);}catch(e){}
setTimeout(drawLoop,400);}
async function qcmd(a){await fetch('/api/qlab/cmd?addr='+encodeURIComponent(a),{method:'POST'});
toast('QLab '+a);}
async function qtest(){let o=document.getElementById('qtestout');o.textContent=t('mTesting');
try{let r=await(await fetch('/api/qlab/query?addr=/version')).json();
if(r.err)o.textContent=t('mNoReply')+r.err+t('mCheckOsc');
else o.innerHTML='<b class="ok">'+t('mQlabReplied')+'</b>'+t('mVersion')+(r.data||'ok');}
catch(e){o.textContent=t('mReqFailed');}}
async function qconnect(){let p=document.getElementById('qpass').value;
await fetch('/api/qlab/cmd?addr=/connect&s='+encodeURIComponent(p),{method:'POST'});toast(t('mConnectSent'));}
function walkCues(list,out,depth){for(let c of list){out.push({d:depth,n:c.number||'',m:c.listName||c.name||'',t:c.type||''});
if(c.cues)walkCues(c.cues,out,depth+1);}}
async function qcues(){let el=document.getElementById('qcues');el.textContent=t('mLoadingCues');
try{let r=await(await fetch('/api/qlab/query?addr=/cueLists')).json();
if(r.err){el.textContent=r.err;return;}
let flat=[];walkCues(r.data||[],flat,0);
el.innerHTML=flat.map(c=>'<div class="cue" style="padding-left:'+(6+c.d*14)+'px">'+
'<span class="num">'+c.n+'</span><span class="nm">'+c.m+'</span>'+
(c.n?'<button class="cue-btn" aria-label="Cue '+c.n+' select" onclick="qsel(\''+c.n+'\')">&#8982;</button><button class="cue-btn" aria-label="Cue '+c.n+' GO" onclick="qgo(\''+c.n+'\')">&#9654;</button>':'')+
'</div>').join('')||t('mEmpty');}catch(e){el.textContent=t('mFail');}}
function qsel(n){qcmd('/playhead/'+n);}
function qgo(n){qcmd('/cue/'+n+'/start');}
async function qactive(){try{
let r=await(await fetch('/api/qlab/query?addr=/runningOrPausedCues')).json();
let el=document.getElementById('qactive');
if(r.err||!r.data){el.textContent='—';return;}
el.innerHTML=r.data.map(c=>'<div class="cue"><span class="num">'+(c.number||'')+'</span><span class="nm">'+(c.listName||c.name||'')+'</span><span>'+(c.type||'')+'</span></div>').join('')||'—';}catch(e){}}
setInterval(()=>{if(document.getElementById('p4').style.display!='none')qactive();},2500);
let otaUploading=false;
async function ota(){let f=document.getElementById('fw').files[0];if(!f)return toast(t('mChooseBin'));
if(otaUploading)return;otaUploading=true;
let btn=document.getElementById('otaBtn');btn.disabled=true;
document.getElementById('otamsg').textContent=t('mUploading');
let d=new FormData();d.append('fw',f);
try{let r=await fetch('/update',{method:'POST',body:d});
let txt=(await r.text()).trim();
if(r.ok&&txt=='OK'){document.getElementById('otamsg').textContent=t('mDoneRebootShort');}
else{document.getElementById('otamsg').textContent=t('mErrorShort')+': '+txt;}}
catch(e){document.getElementById('otamsg').textContent=t('mLostConnCheck');}
btn.disabled=false;otaUploading=false;}
async function factoryResetWeb(){
if(!confirm(t('mFactoryConfirm')))return;
let m=document.getElementById('otamsg');m.textContent=t('mResetting');
try{let r=await fetch('/api/factory-reset',{method:'POST'});
let j=await r.json().catch(()=>({}));
if(r.ok&&j.ok)m.textContent=t('mRebootingDev');
else m.textContent=t('mErrorShort')+': '+(j.err||r.status);}
catch(e){m.textContent=t('mRebootingDev');}}

// --- Service range & response tester UI (local panel only; offline storage) ---
var rtPoints=[], rtSt=null, rtFwVer='', rtPolling=false, rtPollFails=0, rtBusyCmd=false, rtOffline=false;
var rtAwaiting=false, rtWatchResultId=0, rtFreshReady=false, rtSavedForResultId=-1, rtHintState='first';
function rtEsc(v){return String(v).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');}
function rtParseDistance(v){
  if(v===null||v===undefined)return null;
  var s=String(v).trim().replace(',', '.');
  if(!/^\d+(\.\d+)?$/.test(s) && !/^\.\d+$/.test(s))return null;
  var n=Number(s);
  if(!isFinite(n)||n<=0||n>100000)return null;
  return Math.round(n*10)/10;
}
function rtConditionLabel(code){
  if(code==='walls')return t('cWalls');
  if(code==='crowd')return t('cCrowd');
  return t('cLos');
}
function rtFmtSnr(v){return (Math.round(v*10)/10).toFixed(1);}
function rtBuildJsonExport(points, fwVer, note){
  return JSON.stringify({firmwareVersion:fwVer||'', note:note||'', exportedAt:new Date().toISOString(), points:points||[]}, null, 2);
}
function rtCsvCell(v){
  if(v===null||v===undefined)return '';
  var s=String(v);
  if(s.indexOf('"')>=0||s.indexOf(';')>=0||s.indexOf('\n')>=0||s.indexOf('\r')>=0)return '"'+s.replace(/"/g,'""')+'"';
  return s;
}
function rtBuildCsvExport(points, fwVer, note){
  var head=['Расстояние (м)','Условия','% потерь','RTT медиана (мс)','RSSI (dBm)','SNR (dB)','Время','Версия прошивки','Примечание'];
  var lines=[head.map(rtCsvCell).join(';')];
  for(var i=0;i<(points||[]).length;i++){
    var p=points[i];
    var row=[p.distanceM, p.conditions, p.lossPct, p.rttMedianMs, p.rssiDbm, (p.snrDb===null||p.snrDb===undefined)?null:rtFmtSnr(p.snrDb), p.time, fwVer||'', note||''];
    lines.push(row.map(rtCsvCell).join(';'));
  }
  return '\ufeff'+lines.join('\r\n')+'\r\n';
}
function rtChartSvg(points, emptyLabel){
  var W=360, H=210, x0=38, x1=344, y0=168, yTop=22;
  var maxD=10, i, p;
  for(i=0;i<(points||[]).length;i++){p=points[i];if(p.distanceM>maxD)maxD=p.distanceM;}
  var rawStep=(maxD*1.15)/4, mag=Math.pow(10, Math.floor(Math.log(rawStep)/Math.LN10)), norm=rawStep/mag;
  var stepN=(norm<=1)?1:((norm<=2)?2:((norm<=2.5)?2.5:((norm<=5)?5:10)));
  var step=stepN*mag;
  maxD=Math.ceil((maxD*1.12)/step)*step;
  if(maxD<step*2)maxD=step*2;
  var sx=function(d){return x0+(x1-x0)*d/maxD;};
  var sy=function(l){return y0-(y0-yTop)*Math.min(100,Math.max(0,l))/100;};
  var out=['<svg viewBox="0 0 '+W+' '+H+'" role="img" aria-label="'+rtEsc(t('hRangeLog'))+'">'];
  var col='#b8c2cc', grid='rgba(184,194,204,0.16)', txCol='#eef0f2';
  out.push('<line x1="'+x0+'" y1="'+yTop+'" x2="'+x0+'" y2="'+y0+'" stroke="'+col+'" stroke-width="1.5"/>');
  out.push('<line x1="'+x0+'" y1="'+y0+'" x2="'+x1+'" y2="'+y0+'" stroke="'+col+'" stroke-width="1.5"/>');
  var ticks=[0,25,50,75,100];
  for(i=0;i<ticks.length;i++){
    var yy=sy(ticks[i]);
    out.push('<line x1="'+(x0-3)+'" y1="'+yy+'" x2="'+x1+'" y2="'+yy+'" stroke="'+grid+'" stroke-width="1"/>');
    out.push('<text x="'+(x0-6)+'" y="'+(yy+4)+'" text-anchor="end" fill="'+col+'" font-size="10">'+ticks[i]+'</text>');
  }
  for(i=0;i<=4;i++){
    var xv=Math.round(i*step*10)/10, xx=sx(xv);
    out.push('<line x1="'+xx+'" y1="'+y0+'" x2="'+xx+'" y2="'+(y0+4)+'" stroke="'+col+'"/>');
    out.push('<text x="'+xx+'" y="'+(y0+16)+'" text-anchor="middle" fill="'+col+'" font-size="10">'+xv+'</text>');
  }
  out.push('<text x="6" y="14" fill="'+col+'" font-size="10">% '+(lang==='ru'?'потерь':'loss')+'</text>');
  if(!points||!points.length){
    out.push('<text x="'+((x0+x1)/2)+'" y="98" text-anchor="middle" fill="'+txCol+'" font-size="11">'+rtEsc(emptyLabel)+'</text>');
  } else {
    var sorted=points.slice().sort(function(a,b){return a.distanceM-b.distanceM;});
    var pts=[];
    for(i=0;i<sorted.length;i++)pts.push(sx(sorted[i].distanceM).toFixed(1)+','+sy(sorted[i].lossPct).toFixed(1));
    out.push('<polyline points="'+pts.join(' ')+'" fill="none" stroke="#5cb2a2" stroke-width="2"/>');
    for(i=0;i<sorted.length;i++){
      p=sorted[i];
      var c=p.lossPct<=5?'#8ec9a8':(p.lossPct<=20?'#d4b896':'#ff8a80');
      var px=sx(p.distanceM), py=sy(p.lossPct);
      out.push('<circle cx="'+px.toFixed(1)+'" cy="'+py.toFixed(1)+'" r="5" fill="'+c+'" stroke="#0b0e12" stroke-width="1.5"/>');
      var ty=(py-9<yTop+6)?py+15:py-9;
      out.push('<text x="'+px.toFixed(1)+'" y="'+ty.toFixed(1)+'" text-anchor="middle" fill="'+txCol+'" font-size="10">'+Math.round(p.lossPct)+'%</text>');
    }
  }
  out.push('</svg>');
  return out.join('');
}
function rtLoadPoints(){
  rtPoints=[];
  try{
    var raw=localStorage.getItem('gogoRangePointsV1');
    if(raw){var arr=JSON.parse(raw);if(Array.isArray(arr))rtPoints=arr;}
  }catch(e){rtPoints=[];}
}
function rtStorePoints(){
  try{localStorage.setItem('gogoRangePointsV1', JSON.stringify(rtPoints));}catch(e){}
}
function rtRenderSaveControls(){
  var distEl=document.getElementById('rtDist');
  if(!distEl)return;
  var d=rtParseDistance(distEl.value);
  var st=rtSt;
  var btn=document.getElementById('rtSavePointBtn');
  var hint=document.getElementById('rtSaveHint');
  var okToSave = !rtOffline && !rtBusyCmd && d!==null && rtFreshReady && st && st.complete===1 && st.resultId!==rtSavedForResultId && st.ok>=0 && !st.active;
  if(btn)btn.disabled=!okToSave;
  if(!hint)return;
  if(okToSave){
    hint.textContent=t('mRtReadyToSave');
  }else if(rtOffline){
    hint.textContent=t('mRtOfflineHint');
  }else if(d===null){
    hint.textContent=t('mRtBadDist');
  }else if(rtHintState==='saved'){
    hint.textContent=t('mRtJustSaved');
  }else if(rtHintState==='changed'){
    hint.textContent=t('mRtChangedDist');
  }else if(st && !st.active && (st.reason==='stop'||st.reason==='button'||st.reason==='timeout')){
    hint.textContent=t('mRtStoppedNoSave');
  }else{
    hint.textContent=t('mRtFirst');
  }
}
function rtRenderPoints(){
  var wrap=document.getElementById('rtChartWrap');
  if(wrap)wrap.innerHTML=rtChartSvg(rtPoints, t('mRtEmpty'));
  var leg=document.getElementById('rtLegend');
  if(leg)leg.textContent=t('mRtLegend');
  var list=document.getElementById('rtPointList');
  if(!list)return;
  if(!rtPoints.length){list.innerHTML='';return;}
  var rows='';
  for(var i=0;i<rtPoints.length;i++){
    var p=rtPoints[i];
    var rttTxt=(p.rttMedianMs===null||p.rttMedianMs===undefined)?'—':(p.rttMedianMs+' мс');
    var rssiTxt=(p.rssiDbm===null||p.rssiDbm===undefined)?'—':(p.rssiDbm+' dBm');
    rows+='<div class="rt-point"><b>'+p.distanceM+' '+(lang==='ru'?'м':'m')+'</b> · '+rtEsc(p.conditions)+' · '+t('mRtLost')+' <b>'+p.lossPct+'%</b> · RTT '+rttTxt+' · RSSI '+rssiTxt+'</div>';
  }
  list.innerHTML=rows;
}
function rtRenderAll(){
  var st=rtSt;
  var active = !!(st && st.active) && !rtOffline;
  var sBtn=document.getElementById('rtSingleBtn'), mBtn=document.getElementById('rtSeriesBtn'), stopB=document.getElementById('rtStopBtn');
  if(sBtn)sBtn.disabled = rtOffline || active || rtBusyCmd || !st || (st && st.canStart===0);
  if(mBtn)mBtn.disabled = rtOffline || active || rtBusyCmd || !st || (st && st.canStart===0);
  if(stopB)stopB.disabled = !active;
  var rc=document.getElementById('rangeCard');
  if(rc)rc.style.borderColor = rtOffline ? 'rgba(212,184,150,.75)' : '';
  var rh=document.getElementById('rtReadyHint');
  if(rh){
    if(st && st.canStart===0 && !active && !rtOffline) rh.textContent=t('mRtNeedMode');
    else rh.textContent='';
  }
  var sl=document.getElementById('rtStatusLine');
  if(sl){
    sl.style.color = rtOffline ? '#d4b896' : '';
    if(rtOffline){ sl.textContent=t('mRtNetErr'); }
    else if(active){
      if(st.total===1)sl.textContent=t('mRtRunSingle');
      else sl.textContent=t('mRtRunSeries')+' '+(st.done+1)+t('mRtOf')+st.total+'…';
    }else if(st && st.done>0){
      sl.textContent=t('mRtDoneOk')+' '+st.ok+t('mRtOf')+st.total+' · '+t('mRtLost')+' '+st.lossPct+'%';
    }else sl.textContent='';
  }
  var met=document.getElementById('rtMetrics');
  if(met){
    if(st && (st.done>0 || st.active)){
      var hasOk=st.ok>0;
      var h=kv(t('lRtLoss'), st.lossPct+'%');
      h+=kv(t('lRtRtt'), (hasOk && st.rttMed>0)?st.rttMed:'—');
      if(hasOk && st.total>1 && st.rttMax>0)h+=kv('RTT min–max', st.rttMin+'–'+st.rttMax+' мс');
      if(st.hasMetrics){
        h+=kv(t('lRtRssi'), st.rssi+' dBm');
        h+=kv(t('lRtSnr'), rtFmtSnr(st.snr)+' dB');
        h+=kv(t('lRtGwRssi'), st.gwRssi+' dBm');
        h+=kv(t('lRtGwSnr'), rtFmtSnr(st.gwSnr)+' dB');
      }
      met.innerHTML=h;
    }else met.innerHTML='';
  }
  var rl=document.getElementById('rtReasonLine');
  if(rl){
    if(rtOffline || (st && st.active) || !st)rl.textContent='';
    else if(st.reason==='button')rl.textContent=t('mRtStopBtn');
    else if(st.reason==='stop')rl.textContent=t('mRtStopManual');
    else if(st.reason==='timeout')rl.textContent=t('mRtStopTmo');
    else rl.textContent='';
  }
  rtRenderSaveControls();
  rtRenderPoints();
}
function rtApplyStatus(s){
  if(!s || typeof s.active==='undefined' || typeof s.resultId==='undefined')return;
  var wasActive = !!(rtSt && rtSt.active);
  rtSt=s;
  if(rtAwaiting && !s.active && s.resultId!==rtWatchResultId){
    rtAwaiting=false;
    rtPollFails=0;
    if(s.complete===1 && s.resultId!==rtSavedForResultId){
      rtFreshReady=true;
      rtHintState='ready';
    }else{
      rtFreshReady=false;
      rtHintState='first';
    }
  }else if(wasActive && !s.active && s.complete!==1){
    rtFreshReady=false;
  }
}
function rtStopPolling(){rtPolling=false;}
function rtSchedulePoll(ms){
  if(!rtPolling)return;
  setTimeout(function(){rtPollOnce();}, ms);
}
async function rtPollOnce(){
  if(!rtPolling)return;
  try{
    var r=await fetch('/api/rangetest');
    var s=await r.json();
    if(!r.ok || !s || typeof s.active==='undefined')throw new Error('bad range status');
    rtOffline=false;
    rtApplyStatus(s);
    rtPollFails=0;
    rtRenderAll();
    if((rtSt && rtSt.active) || rtAwaiting){rtSchedulePoll(450);}
    else{rtPolling=false;}
  }catch(e){
    rtPollFails++;
    rtOffline=true; rtFreshReady=false;
    if(rtPollFails<8){rtRenderAll();rtSchedulePoll(600);}
    else{rtPolling=false; rtAwaiting=false; rtRenderAll();}
  }
}
function rtKickPoll(){
  if(!rtPolling){rtPolling=true;rtPollFails=0;rtPollOnce();}
}
async function rtStart(kind){
  if(rtBusyCmd||rtOffline)return;
  rtBusyCmd=true;
  var sl=document.getElementById('rtStatusLine');
  if(sl)sl.textContent=t('mRtRunSingle');
  try{
    var r=await fetch('/api/rangetest?action='+encodeURIComponent(kind),{method:'POST'});
    var j=await r.json().catch(function(){return {};});
    if(r.ok && j.ok){
      rtWatchResultId=(rtSt&&typeof rtSt.resultId!=='undefined')?rtSt.resultId:0;
      rtAwaiting=true;
      rtFreshReady=false;
      rtHintState='running';
      rtBusyCmd=false;
      var rl=document.getElementById('rtReasonLine');if(rl)rl.textContent='';
      rtRenderAll();
      rtKickPoll();
      return;
    }
    if(sl)sl.textContent=t('mRtNeedMode');
  }catch(e){
    if(sl)sl.textContent=t('mRtNetErr');
  }
  rtBusyCmd=false;
  rtRenderAll();
}
async function rtStop(){
  if(rtOffline)return;
  var stopB=document.getElementById('rtStopBtn');if(stopB)stopB.disabled=true;
  try{
    var r=await fetch('/api/rangetest?action=stop',{method:'POST'});
    if(!r.ok)throw new Error('stop failed');
  }catch(e){
    rtOffline=true; rtFreshReady=false; rtRenderAll(); return;
  }
  rtAwaiting=false;
  rtFreshReady=false;
  if(rtPolling){rtPollOnce();}else{rtKickPoll();}
}
function rtOnDistInput(){rtFreshReady=false;rtHintState=(rtSt&&rtSt.done>0)?'changed':'first';rtRenderSaveControls();}
function rtSavePoint(){
  var dist=rtParseDistance(document.getElementById('rtDist').value);
  var st=rtSt;
  if(dist===null || !rtFreshReady || !st || st.complete!==1 || st.resultId===rtSavedForResultId)return;
  var condEl=document.getElementById('rtCond');
  var code=condEl?condEl.value:'los';
  var okN=st.ok;
  var p={
    distanceM:dist,
    conditionsCode:code,
    conditions:rtConditionLabel(code),
    lossPct:Math.round(st.lossPct*10)/10,
    rttMedianMs:(okN>0?st.rttMed:null),
    rssiDbm:(okN>0 && st.hasMetrics)?st.rssi:null,
    snrDb:(okN>0 && st.hasMetrics)?Math.round(st.snr*10)/10:null,
    time:new Date().toISOString()
  };
  rtPoints.push(p);
  rtStorePoints();
  rtSavedForResultId=st.resultId;
  rtFreshReady=false;
  rtHintState='saved';
  rtRenderAll();
}
function rtClearPoints(){
  if(!confirm(t('mRtClearConfirm')))return;
  rtPoints=[];
  rtStorePoints();
  rtRenderPoints();
}
function rtDownload(kind){
  var fw=rtFwVer||'';
  try{var stTxt=document.getElementById('devline').textContent||'';if(!fw){var m=stTxt.match(/v\d+\.\d+(?:-[A-Za-z0-9]+)?/);if(m)fw=m[0];}}catch(e){}
  var note=t('noteRtExport');
  var isJson=(kind==='json');
  var content=isJson?rtBuildJsonExport(rtPoints, fw, note):rtBuildCsvExport(rtPoints, fw, note);
  var mime=isJson?'application/json;charset=utf-8':'text/csv;charset=utf-8';
  var name='gogo-range-'+rtDateStamp()+'.'+(isJson?'json':'csv');
  var blob=new Blob([content],{type:mime});
  var url=URL.createObjectURL(blob);
  var a=document.createElement('a');
  a.href=url;a.download=name;a.rel='noopener';
  document.body.appendChild(a);
  a.click();
  setTimeout(function(){try{URL.revokeObjectURL(url);if(a.parentNode)a.parentNode.removeChild(a);}catch(e){}},500);
}
function rtDateStamp(){
  var d=new Date();
  function p2(n){return (n<10?'0':'')+n;}
  return d.getFullYear()+p2(d.getMonth()+1)+p2(d.getDate())+'-'+p2(d.getHours())+p2(d.getMinutes());
}
function openRangeTab(){
  var bs=document.querySelectorAll('.tabs button');
  if(bs&&bs.length>2)tab(2,bs[2]);
  rtRenderAll();
  rtKickPoll();
}
function rtInit(){
  try{
    rtLoadPoints();
    var b=document.getElementById('rtDist');
    if(b)b.addEventListener('input',rtOnDistInput);
    rtRenderAll();
    rtKickPoll();
  }catch(e){}
}

loadCfg();poll();setInterval(poll,2000);rtInit();
</script></body></html>)rawliteral";
