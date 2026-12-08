/* OpenOWON Link page: connection, history, plot, statistics, controls,
 * settings, installs. Pure helpers live in core.js (OO). ?demo=1 (or a
 * page opened from disk) runs on simulated readings. */
(function () {
'use strict';
var $ = function (id) { return document.getElementById(id); };
var DEMO = /[?&]demo=1/.test(location.search) || location.protocol === 'file:';
var MAX_POINTS = 500000;

/* ================= state ================= */
var D = { vals: [], secs: [], times: [] };          /* the session, in the page */
var meter = { state: {}, settings: [], disp: ['—', '', '—', ''], kind: 'none', idn: '' };
var F = OO.FN.VOLT, fnKey = 'VOLT';
var dt = 62, lastSeq = -1, lastBatchAt = 0, burst = [], burstTimer = null, haveLive = false;
var view = { follow: true, span: 300, end: 0 }, sel = null, hover = null, ref = null, lim = [NaN, NaN];
var yLog = false, yFitSel = false, xElapsed = false, avgW = 5, bins = 50, hLog = false, gauss = true;
var tr = { raw: true, avg: true, band: true, env: false, fit: true, ref: false, lim: false, sec: false };
var captures = [], recStart = null, dirty = true, cmdId = 1, pending = {};
var clockChecked = false;                           /* the meter's clock: compared once per page load */

/* ================= ingest ================= */
function push(t, v, s) {
  D.times.push(t); D.vals.push(v); D.secs.push(s);
  if (D.times.length > MAX_POINTS) { var k = D.times.length - MAX_POINTS; D.times.splice(0, k); D.vals.splice(0, k); D.secs.splice(0, k); if (sel) sel = null; }
}
function rateDt() {
  var r = meter.state.rate, f = meter.state.fn;
  if (f === 'VOLT' || f === 'CURR' || f === 'RES' || f === 'TEMP') return r === 'S' ? 246 : r === 'M' ? 123 : 61.5;
  if (f === 'VOLT AC' || f === 'CURR AC') return 100;
  return 250;
}
/* Readings carry the meter's sequence number; times come from it, anchored
 * at "now" for the newest reading of each batch. */
function ingest(items, now) {
  items = OO.freshItems(items, lastSeq);                            /* a reconnect's backlog repeats what we hold */
  if (!items.length) return;
  var last = items[items.length - 1].seq;
  if (haveLive && lastSeq >= 0 && last > lastSeq && now > lastBatchAt) {
    var obs = (now - lastBatchAt) / (last - lastSeq);
    if (obs > 5 && obs < 5000) dt = dt * 0.8 + obs * 0.2;
  }
  var prevT = D.times.length ? D.times[D.times.length - 1] : -Infinity;
  for (var i = 0; i < items.length; i++) {
    var it = items[i], t = now - (last - it.seq) * dt;
    if (t <= prevT) t = prevT + 1;
    if (it.gap && D.vals.length) push(t - 0.5, NaN, NaN);        /* a gap: break the trace */
    if (it.flags & 2) continue;                                     /* a rough reading while ranging */
    push(t, (it.flags & 1) ? NaN : it.v, it.sec);
    prevT = t;
  }
  lastSeq = last; lastBatchAt = now; dirty = true;
  if (meter.state.dual && meter.state.dual !== 'NONE') showReading();   /* the 2nd value moves with the frames */
}
function onFrame(buf) {
  var items = OO.decodeFrame(buf);
  if (!haveLive) {                                                  /* the backlog burst after hello */
    burst = burst.concat(items);
    clearTimeout(burstTimer);
    burstTimer = setTimeout(function () { dt = rateDt(); ingest(burst, Date.now()); burst = []; haveLive = true; }, 400);
    return;
  }
  ingest(items, Date.now());
}

/* ================= connection ================= */
var ws = null, retry = 500;
function send(o) { if (ws && ws.readyState === 1) ws.send(JSON.stringify(o)); else if (DEMO) demoCmd(o); }
function cmd(scpi, cb) { var id = cmdId++; if (cb) pending[id] = cb; send({ t: 'cmd', id: id, scpi: scpi }); }
function setting(name, value) { send({ t: 'set', name: name, value: value }); }
function key(name) { send({ t: 'key', name: name }); }

function connect() {
  if (DEMO) { demoStart(); return; }
  ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws');
  ws.binaryType = 'arraybuffer';
  ws.onopen = function () {
    retry = 500; haveLive = false; burst = []; conn(true);
    /* Ask for hello, state, settings and the backlog: the C3's server
     * (ESP-IDF 6.1) can't send at the handshake. The bridge sends them
     * unasked and ignores this. */
    send({ t: 'hello' });
  };
  ws.onclose = function () { conn(false); setTimeout(connect, retry); retry = Math.min(retry * 2, 8000); };
  ws.onmessage = function (e) {
    if (typeof e.data !== 'string') { onFrame(e.data); return; }
    var m; try { m = JSON.parse(e.data); } catch (x) { return; }
    onMessage(m);
  };
}
function conn(ok) {
  $('conn').classList.toggle('bad', !ok);
  $('conntxt').textContent = ok ? (DEMO ? 'demo' : 'connected') : 'reconnecting…';
}
function onMessage(m) {
  switch (m.t) {
  case 'hello':
    if (m.meter) meter.kind = m.meter;
    if (m.idn) meter.idn = m.idn;          /* a claim's hello may not carry it: keep what we know */
    if (m.fw) $('fw-link').textContent = m.fw + (m.node ? ' · ' + m.node + '.local' : '');
    if (m.usb_busy) banner('An installer on USB is using the meter.', 'usb');
    else if (bannerKind === 'usb') banner('');      /* not the clock's question: that waits for an answer */
    meterInfo();
    break;
  case 'state': onState(m.raw); break;
  case 'settings':
    meter.settings = OO.parseSettings(m.raw); renderSettings(); meterInfo();
    if (!clockChecked && meter.settings.some(function (d) { return d.name === 'clock'; })) { clockChecked = true; checkClock(); }
    break;
  case 'disp': meter.disp = m.f; showReading(); break;
  case 'wifi': $('wifi-st').textContent = m.state + (m.ip ? ' · ' + m.ip : '') + (m.rssi ? ' · ' + m.rssi + ' dBm' : ''); break;
  case 'upd': showUpdate(m); break;
  case 'reply': if (pending[m.id]) { pending[m.id](m.timeout ? null : m.line); delete pending[m.id]; } break;
  }
}
function onState(raw) {
  var st = OO.parseState(raw), prev = meter.state;
  meter.state = st;
  if (st.fn && OO.FN[st.fn] && st.fn !== fnKey) {            /* a new function: a new quantity on the plot */
    fnKey = st.fn; F = OO.FN[st.fn];
    if (D.vals.length) push((D.times[D.times.length - 1] || Date.now()) + 1, NaN, NaN);
    sel = null; buildRanges();
  }
  if (prev.rate !== st.rate || prev.fn !== st.fn) dt = rateDt();
  syncControls(); meterInfo(); dirty = true;
}
var bannerKind = '';                              /* what the bar shows: '', 'usb', 'clock', 'msg' */
function banner(t, kind) { $('banner').textContent = t; $('banner').classList.toggle('on', !!t); bannerKind = t ? kind || 'msg' : ''; }
function meterInfo() {
  var m = meter.settings.filter(function (d) { return d.name === 'model' || d.name === 'version'; }).map(function (d) { return d.text; });
  var k = meter.kind === 'stock' ? 'Stock firmware: install OpenOWON from ⚙ Firmware' : meter.kind === 'ours' ? '' : meter.kind === 'probing' ? 'Looking for the meter…' : '';
  var who = OO.describeIdn(meter.idn);
  $('meterinfo').textContent = m.length ? m.join(' · ') : (who || (DEMO ? 'XDM1241 · demo' : 'meter'));
  $('fw-meter').textContent = who || '—';
  if (!DEMO && meter.kind !== 'ours') banner(k);
}

/* ================= reading, controls ================= */
function showReading() {
  var d = meter.disp;
  $('rd').textContent = d[0];
  $('ru').textContent = d[1];
  $('rng').textContent = d[2] || '—';
  $('readwrap').classList.toggle('over', /overload|open/i.test(d[0]));
  var st = meter.state, tags = [];
  if (st.auto === '1') tags.push('<span class="tag" style="background:transparent;color:var(--muted);padding:0">AUTO</span>');
  if (st.hold === '1') tags.push('<span class="tag">HOLD</span>');
  if (st.rel === '1') tags.push('<span class="tag">REL</span>');
  if (st.math && st.math !== 'OFF') tags.push('<span class="tag">' + st.math + '</span>');
  $('flags').innerHTML = tags.join('');
  /* the 2nd reading: it comes with every reading frame (the display record has only the main one) */
  var dual = st.dual && st.dual !== 'NONE' ? st.dual : '';
  $('secrow').hidden = !dual;
  if (dual) {
    $('seclbl').textContent = dual === 'POW' ? 'Power' : (OO.FN[dual] ? OO.FN[dual].name : dual);
    $('secv').textContent = OO.secText(dual, D.secs.length ? D.secs[D.secs.length - 1] : NaN);
  }
  var v = D.vals.length ? D.vals[D.vals.length - 1] : NaN, fs = 5 * Math.pow(10, Math.ceil(Math.log10(Math.abs(v) / 5 || 1e-30) - 1e-9));
  $('bgi').style.width = isFinite(v) ? Math.min(100, Math.abs(v) / fs * 100).toFixed(1) + '%' : '0%';
}
function buildFns() {
  $('fns').innerHTML = OO.FN_ORDER.map(function (k) { return '<button data-f="' + k + '">' + OO.FN[k].key + '</button>'; }).join('');
  Array.prototype.forEach.call(document.querySelectorAll('#fns button'), function (b) {
    b.onclick = function () { cmd(OO.FN[b.dataset.f].conf); };
  });
}
function buildRanges() {
  $('fnname').textContent = F.name;
  $('ranges').innerHTML = F.r.length ? '<span data-r="AUTO">Auto</span>' + F.r.map(function (x, i) { return '<span data-r="' + (i + 1) + '">' + x + '</span>'; }).join('') : '<span class="on">Fixed range</span>';
}
function segOn(id, pick) { Array.prototype.forEach.call($(id).children, function (c) { c.classList.toggle('on', pick(c)); }); }
function syncControls() {
  var st = meter.state;
  Array.prototype.forEach.call(document.querySelectorAll('#fns button'), function (b) { b.classList.toggle('on', b.dataset.f === st.fn); });
  if (F.r.length) segOn('ranges', function (c) { return st.auto === '1' ? c.dataset.r === 'AUTO' : c.dataset.r === String(+st.range + 1); });
  segOn('speed', function (c) { return c.dataset.r === st.rate; });
  segOn('math', function (c) { return st.rel !== '1' && (c.dataset.m === (st.math === 'STATS' ? 'AVER' : st.math || 'OFF')); });
  segOn('second', function (c) { var d = st.dual || 'NONE'; return c.dataset.s === (d === 'NONE' ? 'NONE' : d === 'FREQ' ? 'FREQ' : /AC/.test(d) ? 'AC' : 'DC'); });
  var can = OO.dualChoices(st.fn);                    /* what the meter pairs with this function */
  Array.prototype.forEach.call($('second').children, function (c) { c.classList.toggle('off', can.indexOf(c.dataset.s) < 0); });
  $('hold').classList.toggle('on', st.hold === '1');
  $('rel').classList.toggle('on', st.rel === '1');
  $('rec').title = 'Mark a capture in the history';
  showReading();
}
function wireControls() {
  $('ranges').addEventListener('click', function (e) { var r = e.target.dataset.r; if (!r) return; cmd(r === 'AUTO' ? 'AUTO ON' : 'RANGE ' + r); });
  $('speed').addEventListener('click', function (e) { if (e.target.dataset.r) cmd('RATE ' + e.target.dataset.r); });
  $('hold').onclick = function () { key('RUNSTOP'); };
  $('rel').onclick = function () { cmd(meter.state.rel === '1' ? 'CALC:STAT OFF' : 'CALC:FUNC NULL'); };
  $('math').addEventListener('click', function (e) { var m = e.target.dataset.m; if (m) cmd(m === 'OFF' ? 'CALC:STAT OFF' : 'CALC:FUNC ' + m); });
  $('second').addEventListener('click', function (e) {
    var s = e.target.dataset.s;
    if (!s) return;
    if (e.target.classList.contains('off')) { toast(OO.FN[meter.state.fn] ? OO.FN[meter.state.fn].name + ' has no ' + e.target.textContent + ' second reading' : 'Not with this function'); return; }
    cmd('FUNC2 ' + (s === 'NONE' ? 'NONe' : s));
  });
}

/* ================= settings drawer ================= */
var GROUPS = [['Display', ['backlight', 'dim', 'theme', 'bargraph', 'fixed_digits', 'batt_gauge']],
              ['Power', ['auto_off', 'low_batt_off', 'power_off']],
              ['Measurement', ['speed', 'f5_key', 'cont_threshold', 'diode_threshold', 'temp_unit', 'cj_offset', 'rtd_leads', 'dbm_ref']],
              ['Sound', ['beeper', 'beep_pitch', 'beep_volume', 'beep_style', 'beep_attack', 'beep_release', 'beep_glide', 'beep_pattern', 'click_len', 'click_volume']],
              ['System', ['wifi', 'wifi_setup', 'baud', 'terminal', 'defaults', 'version', 'model', 'clock', 'serial', 'cal', 'battery']]];
var LABEL = { backlight: 'Backlight', dim: 'Dim after', theme: 'Theme on the meter', bargraph: 'Bar graph', fixed_digits: 'Fixed-width digits', batt_gauge: 'Battery gauge',
  speed: 'Speed', cont_threshold: 'Continuity threshold (Ω)', diode_threshold: 'Diode threshold (0.1 V)', temp_unit: 'Temperature unit',
  cj_offset: 'CJ offset (0.1 °C)', rtd_leads: 'PT100 leads (mΩ)', dbm_ref: 'dBm reference', beeper: 'Beeper', beep_pitch: 'Beep pitch (Hz)',
  beep_volume: 'Beep volume (%)', beep_style: 'Beep style', beep_attack: 'Attack (ms)', beep_release: 'Release (ms)', beep_glide: 'Glide (%)',
  beep_pattern: 'Pattern', click_len: 'Click length (ms)', click_volume: 'Click volume (%, 0 = off)', f5_key: 'F5 key (shortcut)', wifi: 'Wi-Fi', wifi_setup: 'Wi-Fi setup mode', baud: 'Baud (USB side)',
  terminal: 'Terminal mode', defaults: 'Load defaults', version: 'Firmware', model: 'Model', clock: 'Clock', serial: 'Serial number',
  cal: 'Calibration', battery: 'Battery', auto_off: 'Switch off after (no keys)', low_batt_off: 'Switch off on an empty battery',
  power_off: 'Switch off now' };
var esc = OO.esc;
function renderSettings() {
  var by = {}; meter.settings.forEach(function (d) { by[d.name] = d; });
  var known = {}, html = '';
  GROUPS.forEach(function (g) {
    var rows = g[1].filter(function (n) { return by[n]; }).map(function (n) { known[n] = 1; return row(by[n]); }).join('');
    if (rows) html += '<div class="group"><h3>' + g[0] + '</h3>' + rows + '</div>';
  });
  var extra = meter.settings.filter(function (d) { return !known[d.name]; }).map(row).join('');   /* settings newer than this page */
  if (extra) html += '<div class="group"><h3>More</h3>' + extra + '</div>';
  $('settings').innerHTML = html || '<div class="msg">Waiting for the meter\'s settings…</div>';
}
function row(d) { return OO.settingRow(d, LABEL[d.name] || d.name); }
/* The meter's clock against this device's, once per page load: set it when
 * unset or a little out, ask when far out (another zone, daylight saving). */
function checkClock() {
  cmd('SYST:DATE?', function (dr) {
    cmd('SYST:TIME?', function (tr) {
      var a = OO.clockAction(OO.clockPlan(dr, tr, new Date()));
      if (a.sync) syncClock(a.toast);
      else if (a.ask) {
        $('banner').innerHTML = esc(a.ask) + ' <button class="btn" data-clk="sync">Sync</button> <button class="btn" data-clk="leave">Leave it</button>';
        $('banner').classList.add('on');
        bannerKind = 'clock';
      }
    });
  });
}
function syncClock(note) {                       /* not in the last seconds of a day: two commands */
  if (!OO.clockSafe(new Date())) { setTimeout(function () { syncClock(note); }, 1000); return; }
  setTimeout(function () {                       /* on the next whole second */
    var c = OO.clockCmds(new Date(Date.now() + 20));
    cmd(c[0]); cmd(c[1]);
    if (note) toast(note);
  }, OO.clockDelay(new Date()));
}
function wireSettings() {
  var s = $('settings');
  s.addEventListener('click', function (e) {
    var t = e.target;
    if (t.classList.contains('tg')) { setting(t.dataset.n, t.classList.contains('on') ? 0 : 1); return; }
    if (t.parentElement && t.parentElement.dataset.n && t.dataset.v != null) { setting(t.parentElement.dataset.n, +t.dataset.v); return; }
    if (t.dataset.a) { var q = OO.actionConfirm(t.dataset.a); if (!q || confirm(q)) setting(t.dataset.a, 1); return; }
    if (t.dataset.sync) syncClock('Clock set');
  });
  s.addEventListener('change', function (e) { var t = e.target; if (t.dataset.n) setting(t.dataset.n, +t.value); });
}

/* ================= updates and the Link's own settings ================= */
function api(path, body, raw) {
  var o = body === undefined ? {} : { method: 'POST', body: raw ? body : JSON.stringify(body) };
  return fetch(path, o).then(function (r) { return r.json(); });
}
function refreshStatus() {
  if (DEMO) return;
  api('/api/status').then(function (s) {
    /* hide what this host can't do (the desktop live view: no Wi-Fi, no installs) */
    var parts = document.querySelectorAll('[data-needs]');
    for (var i = 0; i < parts.length; i++) parts[i].hidden = !OO.needsMet(parts[i].dataset.needs, s.caps);
    linkSt = s;
    if (s.idn && s.idn !== meter.idn) { meter.idn = s.idn; meterInfo(); }
    $('wb').textContent = s.wayback ? 'stock V4.9.1 kept ✓' : 'not yet';
    $('restore-stock').hidden = !s.wayback;
    $('fw-link').textContent = s.fw + ' · ' + s.node + '.local';
    if (picked) fwCard();
  }).catch(function () {});
}
/* ---- firmware: one picker; the page says what the file is and offers the
 * one thing to do with it (OO.fwKind). The Link checks every file again. */
var linkSt = {}, picked = null;
function fwSay(t, bad) { $('upd-msg').textContent = t; $('upd-msg').classList.toggle('bad', !!bad); }
function post(path, buf) { return api(path, buf, true); }
function kb(n) { return (n / 1024).toFixed(0) + ' KB'; }
function btn(label, fn, go) {
  var b = document.createElement('button');
  b.className = 'btn' + (go ? ' go' : ''); b.textContent = label; b.onclick = fn;
  return b;
}
function fwCard() {
  var k = picked.k, ours = linkSt.meter === 'ours', acts = $('fw-acts'), what = '', note = '', bad = false;
  acts.innerHTML = '';
  $('fw-wire-row').hidden = true;
  if (k.kind === 'openowon') {
    what = 'OpenOWON ' + k.version + ' for the meter';
    note = picked.name + ', ' + kb(picked.buf.byteLength) + '. Installing replaces the meter\'s firmware and erases OpenOWON\'s settings, recordings and saved readings. Calibration is never touched. ' +
      (ours ? 'The meter restarts into its bootloader by itself.' : 'The meter isn\'t running OpenOWON now, so you\'ll switch it off and on when asked.');
    if (!linkSt.wayback) {
      note += '\n\nFirst, once: the Link keeps OWON\'s stock firmware so it can always put stock back. Choose firmware/XDM1041_OS_V4.9.1_20260111.bin from the OpenOWON download.';
      acts.appendChild(btn('Choose the stock file…', function () { $('wb-file').click(); }, true));
    } else {
      if (!ours) $('fw-wire-row').hidden = false;
      acts.appendChild(btn('Install on the meter', installPicked, true));
    }
  } else if (k.kind === 'stock') {
    what = 'OWON\'s stock firmware';
    if (linkSt.wayback) {
      note = picked.name + '. The Link already keeps stock V4.9.1 as the way back. Restoring puts it on the meter in place of OpenOWON.';
      acts.appendChild(btn('Put stock back on the meter…', restoreStock, false));
    } else {
      note = picked.name + '. The Link keeps stock V4.9.1 as the way back, so it can always put stock on the meter again. Nothing is installed yet.';
      acts.appendChild(btn('Keep it as the way back', function () { keepWayBack(picked.buf, picked.name); }, true));
    }
  } else if (k.kind === 'link') {
    what = 'Link firmware ' + (k.version || '').replace(/^link-/, '');
    note = picked.name + ', ' + kb(picked.buf.byteLength) + '. Updates the Link itself; its Wi-Fi settings stay. Sending takes about a minute, then it restarts and this page reconnects. The meter isn\'t touched.\n\nThe other way, for a new Link or one that won\'t start, is the installer app\'s Flash Link over the Link\'s USB: it erases the Wi-Fi settings.';
    acts.appendChild(btn('Update the Link', otaPicked, true));
  } else if (k.kind === 'link-full') {
    what = 'The Link\'s full image'; bad = true;
    note = 'This one is for the installer app\'s Flash Link, over the Link\'s USB. To update the Link here, choose OpenOWON-Link-…-c3-update.bin.';
  } else {
    what = 'Not a firmware file this page knows'; bad = true;
    note = 'Choose an OpenOWON release for the meter (OpenOWON-…-xdm1241.bin), a Link update (OpenOWON-Link-…-c3-update.bin), or OWON\'s stock XDM1041_OS_V4.9.1_20260111.bin.';
  }
  $('fw-what').textContent = what;
  $('fw-note').textContent = note;
  $('fw-card').classList.toggle('bad', bad);
  $('fw-card').hidden = false;
}
function keepWayBack(buf, name) {
  fwSay('Checking ' + name + '…');
  return post('/api/stock', buf).then(function (r) {
    fwSay(r.ok ? 'Stock V4.9.1 kept as the way back.' : name + ': ' + r.why, !r.ok);
    return refreshStatus();
  });
}
function installPicked() {
  var v = picked.k.version;
  if (!confirm('Install OpenOWON ' + v + ' on the meter?\n\nIts settings, recordings and saved readings are erased. Calibration is never touched.' +
               (linkSt.meter === 'ours' ? '' : '\n\nSwitch the meter off and on when the page asks.'))) return;
  fwSay('Sending ' + picked.name + ' to the Link…');
  post('/api/image?restore=0', picked.buf).then(function (r) {
    if (!r.ok) { fwSay(picked.name + ': ' + r.why, true); return; }
    return api('/api/install', { confirm: 'INSTALL', source: 0, entry: $('fw-wire').checked ? 1 : 0 }).then(function (q) {
      fwSay(q.ok ? 'Installing…' : q.why, !q.ok);
    });
  });
}
function restoreStock() {
  if (!confirm('Put OWON\'s stock firmware (V4.9.1) back on the meter?\n\nOpenOWON and its settings, recordings and saved readings are erased. Calibration is never touched.')) return;
  api('/api/install', { confirm: 'INSTALL', source: 1, entry: 0 }).then(function (r) { fwSay(r.ok ? 'Restoring stock…' : r.why, !r.ok); });
}
function otaPicked() {
  if (!confirm('Update the Link to ' + (picked.k.version || picked.name) + '?\n\nIt restarts and this page reconnects. Wi-Fi settings stay.')) return;
  fwSay('Sending ' + picked.name + ' to the Link…');
  post('/api/ota', picked.buf).then(function (r) {
    fwSay(r.ok ? 'Link updated: restarting.' : 'Link update refused' + (r.why ? ': ' + r.why : ''), !r.ok);
  });
}
function showUpdate(m) {
  if (m.state === 'idle') return;
  var pct = m.npacks ? m.pack / m.npacks * 100 : 0;
  $('upd-bar').style.width = (m.state === 'done' ? 100 : pct).toFixed(0) + '%';
  var t = m.state === 'done' ? 'Done: the meter is starting the new firmware.' : m.state === 'failed' ? 'Failed: ' + m.error : m.log + (m.npacks ? ' (pack ' + m.pack + '/' + m.npacks + ')' : '');
  $('upd-msg').textContent = t;
  $('upd-msg').classList.toggle('bad', m.state === 'failed');
  banner(m.active ? 'Installing meter firmware: ' + t : '');
}
function wireFirmware() {
  $('fw-pick').onclick = function () { $('fw-file').click(); };
  $('fw-file').onchange = function () {
    var f = this.files[0];
    this.value = '';
    if (!f) return;
    f.arrayBuffer().then(function (buf) {
      picked = { name: f.name, buf: buf, k: OO.fwKind(new Uint8Array(buf)) };
      fwSay('');
      fwCard();
    });
  };
  $('wb-file').onchange = function () {
    var f = this.files[0];
    this.value = '';
    if (f) f.arrayBuffer().then(function (buf) { keepWayBack(buf, f.name); });
  };
  $('restore-stock').onclick = restoreStock;
  $('pw-set').onclick = function () { api('/api/password', { pass: $('pw').value }).then(function () { toast($('pw').value ? 'Password set' : 'Password removed'); $('pw').value = ''; }); };
  $('log-start').onclick = function () { cmd('LOG:STAR'); };
  $('log-stop').onclick = function () { cmd('LOG:STOP'); };
  $('log-get').onclick = downloadLog;
  /* setup mode first (the setup network comes up), then the setup page */
  $('change-net').onclick = function (e) { e.preventDefault(); api('/api/setup', {}).then(function () { location.href = '/setup.html'; }, function () { location.href = '/setup.html'; }); };
}
/* The meter's own log, 200 readings a request, plotted as a capture. */
function downloadLog() {
  cmd('LOG:POIN?', function (n) {
    n = parseInt(n, 10);
    $('log-n').textContent = isFinite(n) ? n.toLocaleString() : '—';
    if (!(n > 0)) { toast('No stored readings'); return; }
    var vals = [];
    (function next(at) {
      if (at >= n) { addCapture('Meter log (' + n + ')', vals.map(function (v, i) { return [i, v]; })); return; }
      cmd('LOG:DATA? ' + at + ',' + Math.min(200, n - at), function (line) {
        if (line == null) { toast('Download stopped at ' + at); return; }
        line.split(',').forEach(function (s) { var v = parseFloat(s); vals.push(v >= 1e9 ? NaN : v); });
        next(at + 200);
      });
    })(0);
  });
}

/* ================= captures ================= */
function addCapture(name, pts) {
  captures.push({ name: name, pts: pts });
  $('captures').innerHTML = captures.map(function (c, i) {
    return '<div class="row">' + esc(c.name) + '<span class="grow"></span><button class="btn" data-ref="' + i + '">As reference</button><button class="btn" data-csv="' + i + '">CSV</button></div>';
  }).join('');
}
function wireCaptures() {
  $('captures').addEventListener('click', function (e) {
    var c = captures[e.target.dataset.ref != null ? e.target.dataset.ref : e.target.dataset.csv];
    if (!c) return;
    if (e.target.dataset.ref != null) { ref = c.pts.map(function (p) { return p[1]; }); tr.ref = true; document.querySelector('.trc[data-k=ref]').classList.add('on'); dirty = true; toast('Reference: ' + c.name); }
    else csvDownload(c.name, c.pts.map(function (p) { return [p[0], p[1]]; }), true);
  });
  $('clear').onclick = function () {               /* this browser only: the C3's history stays */
    D.times.length = 0; D.vals.length = 0; D.secs.length = 0;   /* held readings stay out: ingest keeps only newer ones */
    sel = null; hover = null; view.follow = true;
    if (recStart != null) { recStart = null; $('rec').classList.remove('on'); $('rec').textContent = '● Record'; }
    dirty = true;
  };
  $('rec').onclick = function () {
    if (recStart == null) { recStart = D.times.length ? D.times[D.times.length - 1] : Date.now(); this.classList.add('on'); this.textContent = '■ Stop'; return; }
    var a = idxAt(recStart), b = D.times.length, pts = [];
    for (var i = a; i < b; i++) pts.push([D.times[i], D.vals[i]]);
    addCapture(new Date(recStart).toTimeString().slice(0, 8) + ' · ' + F.name + ' · ' + dur(pts.length ? (pts[pts.length - 1][0] - pts[0][0]) / 1000 : 0), pts);
    recStart = null; this.classList.remove('on'); this.textContent = '● Record';
  };
}

/* ================= view, statistics ================= */
function idxAt(t) { return OO.keepAfter(D.times, t); }   /* first index with time >= t */
function viewRange() {
  var n = D.times.length;
  if (!n) return [0, 0];
  var tEnd = view.follow ? D.times[n - 1] : view.end;
  var b = Math.min(n, idxAt(tEnd + 0.5) + (view.follow ? 1 : 0));
  if (b > n) b = n;
  var a = view.span ? idxAt(tEnd - view.span * 1000) : 0;
  return [a, Math.max(b, Math.min(n, a + 2))];
}
function slice(a, b) { return { v: D.vals.slice(a, b), t: D.times.slice(a, b) }; }
function rstats(a, b) { var s = slice(a, b), st = OO.stats(s.v, s.t); st.a = a; st.b = b; return st; }
var clock = function (s, frac) { var d = new Date(s * 1000); return d.toTimeString().slice(0, 8) + (frac ? '.' + Math.floor(d.getMilliseconds() / 100) : ''); };
function dur(s) { return s < 60 ? s.toFixed(1) + ' s' : s < 3600 ? Math.floor(s / 60) + 'm ' + String(Math.round(s % 60)).padStart(2, '0') + 's' : (s / 3600).toFixed(2) + ' h'; }
function si(v, sig) { return OO.si(v, sig, F.noSI, F.dp); }
function siu(v, sig) { var p = si(v, sig); return p[0] + '<small>' + p[1] + F.unit + '</small>'; }
function sic(v) { return OO.sic(v, F.noSI); }

/* ================= canvas ================= */
var css = function (n) { return getComputedStyle(document.body).getPropertyValue(n).trim(); };
function ctxOf(id) {
  var c = $(id), r = c.getBoundingClientRect(), d = window.devicePixelRatio || 1;
  if (c.width !== Math.round(r.width * d) || c.height !== Math.round(r.height * d)) { c.width = Math.round(r.width * d); c.height = Math.round(r.height * d); }
  var g = c.getContext('2d'); g.setTransform(d, 0, 0, d, 0, 0); g.clearRect(0, 0, r.width, r.height);
  return [g, r.width, r.height];
}
function ln(g, x0, y0, x1, y1) { g.beginPath(); g.moveTo(x0, y0); g.lineTo(x1, y1); g.stroke(); }
function frameAxes(g, C, L, T, w, h, xs, ys, xmajor) {
  xmajor = xmajor || 6;
  g.lineWidth = 1; g.strokeStyle = C.axis; g.strokeRect(L + 0.5, T + 0.5, w, h);
  var yin = function (v) { var y = ys.map(v); return y >= T - 0.5 && y <= T + h + 0.5 ? Math.round(y) + 0.5 : null; };
  var xin = function (t) { var x = xs.map(t); return x >= L - 0.5 && x <= L + w + 0.5 ? Math.round(x) + 0.5 : null; };
  ys.ticks.forEach(function (v) { var y = yin(v); if (y !== null) { ln(g, L, y, L + 6, y); ln(g, L + w - 6, y, L + w, y); } });
  ys.minor.forEach(function (v) { var y = yin(v); if (y !== null) { ln(g, L, y, L + 3, y); ln(g, L + w - 3, y, L + w, y); } });
  xs.ticks.forEach(function (t) { var x = xin(t); if (x !== null) { ln(g, x, T + h, x, T + h - xmajor); ln(g, x, T, x, T + xmajor); } });
  xs.minor.forEach(function (t) { var x = xin(t); if (x !== null) { ln(g, x, T + h, x, T + h - 3); ln(g, x, T, x, T + 3); } });
  g.fillStyle = C.text2; g.font = '11px ' + css('--mono');
  g.textAlign = 'right'; ys.labelled.forEach(function (v) { var y = yin(v); if (y !== null) g.fillText(ys.lab(v), L - 7, y + 4); });
  g.textAlign = 'center'; xs.labelled.forEach(function (t) { var x = xin(t); if (x !== null) g.fillText(xs.lab(t), x, T + h + 15); });
}
function grid(g, C, L, T, w, h, xs, ys) {
  g.lineWidth = 1; g.strokeStyle = C.grid; g.setLineDash([1, 3]);
  ys.minor.forEach(function (v) { var y = Math.round(ys.map(v)) + 0.5; if (y > T && y < T + h) ln(g, L, y, L + w, y); });
  xs.minor.forEach(function (t) { var x = Math.round(xs.map(t)) + 0.5; if (x > L && x < L + w) ln(g, x, T, x, T + h); });
  g.setLineDash([]); g.strokeStyle = C.grid2;
  ys.ticks.forEach(function (v) { var y = Math.round(ys.map(v)) + 0.5; if (y > T && y < T + h) ln(g, L, y, L + w, y); });
  xs.ticks.forEach(function (t) { var x = Math.round(xs.map(t)) + 0.5; if (x > L && x < L + w) ln(g, x, T, x, T + h); });
}

/* ================= main plot ================= */
var geo = {};
function tsec(i) { return xElapsed ? (D.times[i] - D.times[0]) / 1000 : D.times[i] / 1000; }
function drawPlot(C) {
  var cv = ctxOf('main'), g = cv[0], W = cv[1], H = cv[2], L = 74, R = 16, T = 8, B = 40, w = W - L - R, h = H - T - B;
  var vr = viewRange(), a = vr[0], b = vr[1];
  if (b - a < 2) { g.fillStyle = C.dim; g.font = '13px ' + css('--sans'); g.textAlign = 'center'; g.fillText(DEMO ? 'Starting…' : 'Waiting for readings…', W / 2, H / 2); geo = { a: 0, b: 0, L: L, w: w }; return null; }
  var vs = rstats(a, b), st = sel ? rstats(sel[0], sel[1]) : vs, rs = yFitSel && sel ? st : vs;
  var lo = rs.min, hi = rs.max;
  if (!isFinite(lo)) { lo = -1; hi = 1; }
  if (tr.lim) { if (isFinite(lim[0])) lo = Math.min(lo, lim[0]); if (isFinite(lim[1])) hi = Math.max(hi, lim[1]); }
  var canLog = lo > 0; $('ylog').lastElementChild.classList.toggle('off', !canLog);
  var useLog = yLog && canLog, pad = (hi - lo) * 0.06 || Math.abs(hi) * 1e-4 || 1e-9;
  var ys = useLog ? OO.logScale(lo, hi, T + h, T, true, F.noSI) : OO.linScale(lo - pad, hi + pad, 6, T + h, T, F.noSI);
  var ta = tsec(a), tb = tsec(b - 1), xs = OO.timeScale(ta, tb, L, L + w, xElapsed, clock);
  var X = function (i) { return xs.map(tsec(i)); }, Y = function (v) { return ys.map(v); };
  geo = { a: a, b: b, L: L, w: w, T: T, h: h };
  grid(g, C, L, T, w, h, xs, ys);

  g.save(); g.beginPath(); g.rect(L, T, w, h); g.clip();
  /* per-pixel columns when dense */
  var n = b - a, cols = Math.max(1, Math.floor(w)), pts = [], dense = n > cols * 1.2;
  if (dense) {
    var ci = a;
    for (var c = 0; c < cols; c++) {
      var tEnd = ta + (c + 1) / cols * (tb - ta), mn = Infinity, mx = -Infinity, s = 0, k = 0, last = ci;
      while (ci < b && tsec(ci) <= tEnd + 1e-9) { var y = D.vals[ci]; if (isFinite(y)) { if (y < mn) mn = y; if (y > mx) mx = y; s += y; k++; } last = ci; ci++; }
      pts.push(k ? { x: L + c + 0.5, i: last, v: s / k, mn: mn, mx: mx } : { x: L + c + 0.5, i: last, v: NaN });
    }
  } else for (var i = a; i < b; i++) pts.push({ x: X(i), i: i, v: D.vals[i], mn: D.vals[i], mx: D.vals[i] });
  if (sel) { var x0 = X(sel[0]), x1 = X(sel[1] - 1); g.fillStyle = C.sel; g.fillRect(x0, T, x1 - x0, h); }
  var wn = Math.max(1, Math.round(avgW * 1000 / Math.max(dt, 5))), roll = (tr.avg || tr.band) ? OO.rolling(D.vals, wn) : null;
  var path = function (get) {
    g.beginPath(); var on = false;
    pts.forEach(function (p) { var v = get(p); if (!isFinite(v)) { on = false; return; } var y = Y(v); if (on) g.lineTo(p.x, y); else { g.moveTo(p.x, y); on = true; } });
  };
  if (tr.band) {
    var up = [], dn = [];
    pts.forEach(function (p) { var r = roll(p.i); if (isFinite(r[0])) { up.push([p.x, r[0] + r[1]]); dn.push([p.x, useLog ? Math.max(r[0] - r[1], ys.lo) : r[0] - r[1]]); } });
    if (up.length) { g.beginPath(); up.forEach(function (q, j) { if (j) g.lineTo(q[0], Y(q[1])); else g.moveTo(q[0], Y(q[1])); }); for (var j = dn.length - 1; j >= 0; j--) g.lineTo(dn[j][0], Y(dn[j][1])); g.closePath(); g.fillStyle = C.band; g.fill(); }
  }
  if (tr.env && dense) { g.fillStyle = C.env; pts.forEach(function (p) { if (isFinite(p.v)) g.fillRect(p.x - 0.5, Y(p.mx), 1, Math.max(1, Y(p.mn) - Y(p.mx))); }); }
  if (tr.ref && ref && ref.length) {
    g.strokeStyle = C.ref; g.lineWidth = 1.3; g.setLineDash([5, 4]); g.beginPath();
    var on = false;
    for (var c2 = 0; c2 < cols; c2++) { var k2 = Math.round(c2 / cols * (ref.length - 1)), v2 = ref[k2]; if (!isFinite(v2)) { on = false; continue; } if (on) g.lineTo(L + c2, Y(v2)); else { g.moveTo(L + c2, Y(v2)); on = true; } }
    g.stroke(); g.setLineDash([]);
  }
  if (tr.sec && meter.state.dual && meter.state.dual !== 'NONE') {     /* the 2nd display, on its own right-hand scale */
    var sv = D.secs.slice(a, b).filter(isFinite), smin = Math.min.apply(null, sv), smax = Math.max.apply(null, sv);
    if (sv.length && smax > smin) {
      var sy = function (v) { return T + h - (v - smin) / (smax - smin) * h * 0.9 - h * 0.05; };
      g.strokeStyle = C.text2; g.lineWidth = 1; g.beginPath(); var on2 = false;
      for (var i3 = a; i3 < b; i3++) { var v3 = D.secs[i3]; if (!isFinite(v3)) { on2 = false; continue; } if (on2) g.lineTo(X(i3), sy(v3)); else { g.moveTo(X(i3), sy(v3)); on2 = true; } }
      g.stroke();
      g.fillStyle = C.text2; g.textAlign = 'right'; g.font = '11px ' + css('--mono');
      g.fillText('2nd ' + OO.sic(smax) + ' … ' + OO.sic(smin), L + w - 6, T + h - 6);
    }
  }
  if (tr.raw) {
    path(function (p) { return p.v; });
    g.strokeStyle = C.accent; g.lineWidth = 1.3; g.lineJoin = 'round'; g.shadowColor = C.glow; g.shadowBlur = 8; g.stroke(); g.shadowBlur = 0;
    if (!dense && n < w / 6) { g.fillStyle = C.accent; pts.forEach(function (p) { if (isFinite(p.v)) { g.beginPath(); g.arc(p.x, Y(p.v), 2.2, 0, 7); g.fill(); } }); }
  }
  if (tr.avg) { path(function (p) { return roll(p.i)[0]; }); g.strokeStyle = C.mean; g.lineWidth = 2; g.stroke(); }
  if (tr.fit && isFinite(st.slope)) {
    var t0 = D.times[st.a], f = function (i) { return st.icpt + st.slope * (D.times[i] - t0) / 1000; };
    g.strokeStyle = C.fit; g.lineWidth = 1.6; g.setLineDash([8, 5]); ln(g, X(st.a), Y(f(st.a)), X(st.b - 1), Y(f(st.b - 1))); g.setLineDash([]);
  }
  if (tr.lim) {
    g.strokeStyle = C.bad; g.lineWidth = 1.2; g.setLineDash([10, 4, 2, 4]); g.font = '11px ' + css('--mono'); g.fillStyle = C.bad; g.textAlign = 'right';
    [['UL', lim[1]], ['LL', lim[0]]].forEach(function (q) { if (!isFinite(q[1])) return; ln(g, L, Y(q[1]), L + w, Y(q[1])); g.fillText(q[0] + ' ' + sic(q[1]) + F.unit, L + w - 6, Y(q[1]) + (q[0] === 'UL' ? -5 : 13)); });
    g.setLineDash([]);
    var out = vs.vals.filter(function (v) { return (isFinite(lim[1]) && v > lim[1]) || (isFinite(lim[0]) && v < lim[0]); }).length;
    g.fillText(out + ' outside limits', L + w - 6, T + h - 8);
  }
  if (sel) {
    var sx0 = X(sel[0]), sx1 = X(sel[1] - 1); g.strokeStyle = C.text2; g.lineWidth = 1; g.setLineDash([3, 3]); ln(g, sx0, T, sx0, T + h); ln(g, sx1, T, sx1, T + h); g.setLineDash([]);
    g.font = '600 11px ' + css('--sans'); g.textAlign = 'center';
    [['A', sx0], ['B', sx1]].forEach(function (q) { g.fillStyle = C.text2; g.beginPath(); g.roundRect(q[1] - 8, T + 4, 16, 15, 3); g.fill(); g.fillStyle = C.card; g.fillText(q[0], q[1], T + 15); });
  }
  if (view.follow && tr.raw && isFinite(D.vals[b - 1])) { g.fillStyle = C.accent; g.shadowColor = C.glow; g.shadowBlur = 14; g.beginPath(); g.arc(X(b - 1), Y(D.vals[b - 1]), 3.5, 0, 7); g.fill(); g.shadowBlur = 0; }
  g.restore();

  frameAxes(g, C, L, T, w, h, xs, ys);
  g.fillStyle = C.muted; g.font = '12px ' + css('--sans'); g.textAlign = 'center';
  g.fillText(xElapsed ? 'Elapsed time  t / s' : 'Time of day', L + w / 2, T + h + 33);
  g.save(); g.translate(14, T + h / 2); g.rotate(-Math.PI / 2);
  g.fillText(F.name + '  ' + F.q + ' / ' + (useLog || F.noSI ? '' : ys.pf[1]) + F.unit + (useLog ? '  (log)' : ''), 0, 0); g.restore();

  var items = [];
  if (tr.raw) items.push(['line', C.accent, [], 'Reading']);
  if (tr.avg) items.push(['line', C.mean, [], 'Moving average, ' + avgW + ' s']);
  if (tr.band) items.push(['box', C.band, [], '±1σ, ' + avgW + ' s window']);
  if (tr.env && dense) items.push(['box', C.env, [], 'Min/max per pixel']);
  if (tr.fit) items.push(['line', C.fit, [8, 5], 'Linear fit (' + (sel ? 'A–B' : 'window') + ')']);
  if (tr.ref && ref) items.push(['line', C.ref, [5, 4], 'Reference']);
  if (tr.lim) items.push(['line', C.bad, [10, 4, 2, 4], 'Limits']);
  if (items.length) {
    g.font = '11.5px ' + css('--sans');
    var lw = Math.max.apply(null, items.map(function (q) { return g.measureText(q[3]).width; })) + 44, lh = 17, bx = L + 10, by = T + 10;
    g.fillStyle = C.card; g.globalAlpha = 0.88; g.beginPath(); g.roundRect(bx, by, lw, items.length * lh + 10, 6); g.fill(); g.globalAlpha = 1;
    g.strokeStyle = C.line; g.lineWidth = 1; g.stroke();
    items.forEach(function (q, j) { var y = by + 14 + j * lh;
      if (q[0] === 'box') { g.fillStyle = q[1]; g.fillRect(bx + 8, y - 5, 22, 9); } else { g.strokeStyle = q[1]; g.lineWidth = 2; g.setLineDash(q[2]); ln(g, bx + 8, y, bx + 30, y); g.setLineDash([]); }
      g.fillStyle = C.text2; g.textAlign = 'left'; g.fillText(q[3], bx + 36, y + 4); });
  }
  if (sel) {
    var ya = D.vals[sel[0]], yb = D.vals[sel[1] - 1], dts = (D.times[sel[1] - 1] - D.times[sel[0]]) / 1000;
    var rows = [['A', clock(D.times[sel[0]] / 1000, true) + '   ' + si(ya, 5).join(' ') + F.unit], ['B', clock(D.times[sel[1] - 1] / 1000, true) + '   ' + si(yb, 5).join(' ') + F.unit],
      ['Δt', dts.toFixed(2) + ' s'], ['Δ' + F.q, si(yb - ya, 4).join(' ') + F.unit], ['fit', si(st.slope, 4).join(' ') + F.unit + '/s']];
    g.font = '11.5px ' + css('--mono'); var bw = 250, bh = rows.length * 16 + 10, bx2 = L + w - bw - 10, by2 = T + 10;
    g.fillStyle = C.card; g.globalAlpha = 0.9; g.beginPath(); g.roundRect(bx2, by2, bw, bh, 6); g.fill(); g.globalAlpha = 1; g.strokeStyle = C.line; g.stroke();
    rows.forEach(function (q, j) { g.textAlign = 'left'; g.fillStyle = C.dim; g.fillText(q[0], bx2 + 10, by2 + 18 + j * 16); g.fillStyle = C.text; g.fillText(q[1], bx2 + 44, by2 + 18 + j * 16); });
  }
  if (hover && !drag && hover.x > L && hover.x < L + w) {
    var hi2 = idxMain(hover.x), x = X(hi2), r2 = roll ? roll(hi2) : [NaN, NaN];
    g.strokeStyle = C.dim; g.lineWidth = 1; ln(g, x, T, x, T + h); ln(g, L, hover.y, L + w, hover.y);
    var lines = [clock(D.times[hi2] / 1000, true), 'reading  ' + si(D.vals[hi2], 6).join(' ') + F.unit];
    if (tr.avg) lines.push('avg      ' + si(r2[0], 6).join(' ') + F.unit);
    if (tr.band) lines.push('σ        ' + si(r2[1], 3).join(' ') + F.unit);
    var cy = useLog ? Math.pow(10, Math.log10(ys.lo) + (T + h - hover.y) / h * (Math.log10(ys.hi) - Math.log10(ys.lo))) : ys.lo + (T + h - hover.y) / h * (ys.hi - ys.lo);
    lines.push('cursor   ' + si(cy, 5).join(' ') + F.unit);
    g.font = '11.5px ' + css('--mono'); var bw3 = Math.max.apply(null, lines.map(function (t) { return g.measureText(t).width; })) + 18, bh3 = lines.length * 15 + 8;
    var bx3 = x + 12, by3 = hover.y + 12; if (bx3 + bw3 > L + w) bx3 = x - bw3 - 12; if (by3 + bh3 > T + h) by3 = hover.y - bh3 - 12;
    g.fillStyle = C.card; g.beginPath(); g.roundRect(bx3, by3, bw3, bh3, 6); g.fill(); g.strokeStyle = C.line; g.stroke();
    g.textAlign = 'left'; lines.forEach(function (t, j) { g.fillStyle = j ? C.text : C.dim; g.fillText(t, bx3 + 9, by3 + 16 + j * 15); });
  }
  return { st: st, useLog: useLog };
}

/* ================= overview strip ================= */
var ovgeo = {};
function drawOv(C) {
  var cv = ctxOf('ov'), g = cv[0], W = cv[1], H = cv[2], L = 74, w = W - L - 16, n = D.vals.length;
  ovgeo = { L: L, w: w };
  g.fillStyle = C.card2; g.fillRect(L, 0, w, H);
  if (n < 2) return;
  var mn = Infinity, mx = -Infinity;
  for (var i = 0; i < n; i++) { var v = D.vals[i]; if (v < mn) mn = v; if (v > mx) mx = v; }
  var lg = yLog && mn > 0, tf = function (v) { return lg ? Math.log10(v) : v; }, l0 = tf(mn), l1 = tf(mx);
  var Y = function (v) { return 3 + (1 - (tf(v) - l0) / (l1 - l0 || 1)) * (H - 6); }, t0 = D.times[0], t1 = D.times[n - 1];
  var X = function (t) { return L + (t - t0) / (t1 - t0 || 1) * w; };
  g.fillStyle = C.env;
  var cols = Math.floor(w), ci = 0;
  for (var c = 0; c < cols; c++) {
    var te = t0 + (c + 1) / cols * (t1 - t0), lo = Infinity, hi = -Infinity;
    while (ci < n && D.times[ci] <= te) { var y = D.vals[ci]; if (y < lo) lo = y; if (y > hi) hi = y; ci++; }
    if (hi >= lo) g.fillRect(L + c, Y(hi), 1, Math.max(1, Y(lo) - Y(hi)));
  }
  var vr = viewRange(), va = D.times[vr[0]], vb = D.times[Math.max(vr[0], vr[1] - 1)];
  g.fillStyle = 'rgba(0,0,0,.35)'; g.fillRect(L, 0, X(va) - L, H); g.fillRect(X(vb), 0, L + w - X(vb), H);
  g.strokeStyle = C.accent; g.lineWidth = 1.5; g.strokeRect(X(va), 1, Math.max(3, X(vb) - X(va)), H - 2);
  if (sel) { g.fillStyle = C.mean; g.fillRect(X(D.times[sel[0]]), H - 3, Math.max(2, X(D.times[sel[1] - 1]) - X(D.times[sel[0]])), 3); }
  g.strokeStyle = C.axis; g.lineWidth = 1; g.strokeRect(L + 0.5, 0.5, w, H - 1);
  g.fillStyle = C.dim; g.font = '10.5px ' + css('--mono'); g.textAlign = 'right'; g.fillText('session', L - 7, H / 2 - 2); g.fillText(dur((t1 - t0) / 1000), L - 7, H / 2 + 11);
}

/* ================= histogram ================= */
function drawHist(C, st, useLog) {
  var cv = ctxOf('hist'), g = cv[0], W = cv[1], H = cv[2], L = 52, R = 10, T = 6, B = 32, w = W - L - R, h = H - T - B;
  var vals = st.vals;
  if (!vals || vals.length < 2) return;
  var lg = useLog && st.min > 0, tf = function (v) { return lg ? Math.log10(v) : v; };
  var t0 = tf(st.min), t1 = tf(st.max), span = (t1 - t0) || 1e-9, bw = span / bins, cnt = new Array(bins).fill(0), sm = 0;
  vals.forEach(function (v) { var t = tf(v); sm += t; cnt[Math.min(bins - 1, Math.floor((t - t0) / bw))]++; });
  var mt = sm / vals.length, q = 0; vals.forEach(function (v) { q += (tf(v) - mt) * (tf(v) - mt); }); var sdt = Math.sqrt(q / vals.length);
  var pad = span * 0.04;
  var xs = lg ? OO.logScale(st.min, st.max, L, L + w, true, F.noSI) : OO.linScale(st.min - pad, st.max + pad, 6, L, L + w, F.noSI);
  var XT = function (t) { return xs.map(lg ? Math.pow(10, t) : t); };
  var cmax = Math.max.apply(null, cnt), gpk = gauss ? vals.length * bw / (sdt * Math.sqrt(2 * Math.PI) || 1) : 0, top = Math.max(cmax, gpk);
  var ys = hLog ? OO.logScale(0.8, top * 1.3, T + h, T, false) : OO.linScale(0, top * 1.08, 4, T + h, T);
  ys.lab = function (v) { return v >= 1000 ? (v / 1000) + 'k' : String(+v.toPrecision(3)); };
  grid(g, C, L, T, w, h, xs, ys);
  g.save(); g.beginPath(); g.rect(L, T, w, h); g.clip();
  g.fillStyle = C.sel; g.fillRect(XT(mt - sdt), T, XT(mt + sdt) - XT(mt - sdt), h);
  g.beginPath(); g.moveTo(XT(t0), T + h);
  cnt.forEach(function (c, i) { var y = c > 0 ? ys.map(c) : T + h; g.lineTo(XT(t0 + i * bw), y); g.lineTo(XT(t0 + (i + 1) * bw), y); });
  g.lineTo(XT(t1), T + h); g.closePath();
  var gr = g.createLinearGradient(0, T, 0, T + h); gr.addColorStop(0, C.accent); gr.addColorStop(1, C.env);
  g.globalAlpha = 0.55; g.fillStyle = gr; g.fill(); g.globalAlpha = 1; g.strokeStyle = C.accent; g.lineWidth = 1.3; g.stroke();
  if (gauss && sdt > 0) {
    g.beginPath(); for (var k = 0; k <= 160; k++) { var t = t0 - span * 0.05 + k / 160 * span * 1.1, c2 = gpk * Math.exp(-0.5 * Math.pow((t - mt) / sdt, 2));
      var y2 = c2 > 0.5 || !hLog ? ys.map(Math.max(c2, hLog ? 0.5 : 0)) : T + h + 5; if (k) g.lineTo(XT(t), y2); else g.moveTo(XT(t), y2); }
    g.strokeStyle = C.fit; g.lineWidth = 1.6; g.stroke();
  }
  g.strokeStyle = C.mean; g.lineWidth = 1.5; ln(g, XT(mt), T, XT(mt), T + h);
  g.restore();
  frameAxes(g, C, L, T, w, h, { ticks: xs.labelled, minor: xs.minor, labelled: xs.labelled, map: xs.map, lab: xs.lab }, ys, 5);
  g.fillStyle = C.muted; g.font = '11px ' + css('--sans'); g.textAlign = 'center';
  g.fillText(F.q + ' / ' + (lg || F.noSI ? '' : xs.pf[1]) + F.unit + (lg ? '  (log bins)' : '') + '   ·   mean ' + (lg ? '(geometric)' : '') + ' and ±1σ shaded' + (gauss ? '   ·   Gaussian fit' : ''), L + w / 2, T + h + 28);
  g.save(); g.translate(11, T + h / 2); g.rotate(-Math.PI / 2); g.fillText('count', 0, 0); g.restore();
}

/* ================= frame loop ================= */
function frame() {
  if (dirty) {
    dirty = false;
    var C = {};
    ['grid', 'grid2', 'axis', 'dim', 'text', 'text2', 'muted', 'accent', 'mean', 'sel', 'glow', 'env', 'band', 'fit', 'ref', 'bad', 'line', 'card', 'card2'].forEach(function (k) { C[k] = css('--' + k); });
    var r = drawPlot(C); drawOv(C);
    if (r) {
      var st = r.st; drawHist(C, st, r.useLog);
      var set = function (id, h) { $(id).innerHTML = h; };
      set('s-mean', siu(st.mean, 6)); set('s-med', siu(st.med, 6)); set('s-sd', siu(st.sd, 3)); set('s-rms', siu(st.rms, 6)); set('s-pp', siu(st.pp, 4));
      set('s-min', siu(st.min, 6)); set('s-max', siu(st.max, 6)); set('s-slope', siu(st.slope, 3).replace('</small>', '/s</small>'));
      set('s-n', st.n.toLocaleString()); set('s-dur', dur((D.times[st.b - 1] - D.times[st.a]) / 1000));
      set('scope', (sel ? '<b>Selection A–B</b> · ' : '<b>Visible window</b> · ') + clock(D.times[st.a] / 1000) + ' – ' + clock(D.times[st.b - 1] / 1000));
    }
    $('live').innerHTML = view.follow ? '<i class="dot"></i>Following live' : '<i class="dot"></i>Paused at ' + clock(view.end / 1000) + ' · <u id="golive">jump to live</u>';
    $('live').classList.toggle('paused', !view.follow);
    var gl = $('golive'); if (gl) gl.onclick = function () { view.follow = true; dirty = true; };
    showReading();
  }
  requestAnimationFrame(frame);
}

/* ================= interaction ================= */
var drag = null, ovdrag = null;
function pos(e, el) { var r = el.getBoundingClientRect(); return { x: e.clientX - r.left, y: e.clientY - r.top }; }
function idxMain(x) {
  if (geo.b - geo.a < 2) return 0;
  var ta = tsec(geo.a), tb = tsec(geo.b - 1), t = ta + (x - geo.L) / geo.w * (tb - ta);
  var i = idxAt((xElapsed ? D.times[0] + t * 1000 : t * 1000));
  return Math.max(geo.a, Math.min(geo.b - 1, i));
}
function clearWin() { Array.prototype.forEach.call(document.querySelectorAll('#win span'), function (s) { s.classList.remove('on'); }); }
function wirePlot() {
  var main = $('main'), ov = $('ov');
  main.onmousedown = function (e) { var p = pos(e, main); drag = { x0: p.x, i0: idxMain(p.x) }; };
  main.onmousemove = function (e) {
    hover = pos(e, main);
    if (drag && Math.abs(hover.x - drag.x0) > 3) { var i1 = idxMain(hover.x); sel = [Math.min(drag.i0, i1), Math.max(drag.i0, i1) + 1]; }
    dirty = true;
  };
  main.onmouseleave = function () { hover = null; dirty = true; };
  window.addEventListener('mouseup', function () { drag = null; ovdrag = null; ov.style.cursor = 'grab'; dirty = true; });
  main.ondblclick = function () { sel = null; dirty = true; };
  main.onwheel = function (e) {
    e.preventDefault();
    var n = D.times.length; if (n < 2) return;
    var vr = viewRange(), tA = D.times[vr[0]], tB = D.times[vr[1] - 1], tC = D.times[idxMain(pos(e, main).x)];
    var span = Math.max(2, Math.min((D.times[n - 1] - D.times[0]) / 1000, (tB - tA) / 1000 * (e.deltaY > 0 ? 1.2 : 1 / 1.2)));
    var nb = tC + (tB - tC) * span * 1000 / ((tB - tA) || 1);
    view.span = span;
    if (nb >= D.times[n - 1]) view.follow = true; else { view.follow = false; view.end = nb; }
    clearWin(); dirty = true;
  };
  var tOv = function (x) { var n = D.times.length; return D.times[0] + (x - ovgeo.L) / ovgeo.w * (D.times[n - 1] - D.times[0]); };
  ov.onmousedown = function (e) {
    if (D.times.length < 2) return;
    var t = tOv(pos(e, ov).x), vr = viewRange(), a = D.times[vr[0]], b = D.times[vr[1] - 1];
    ovdrag = t >= a && t <= b ? { m: 'move', d: t - b } : { m: 'new', t0: t }; ov.style.cursor = 'grabbing';
  };
  ov.onmousemove = function (e) {
    if (!ovdrag) return;
    var n = D.times.length, t = tOv(pos(e, ov).x), last = D.times[n - 1];
    if (ovdrag.m === 'move') { var end = Math.min(last, t - ovdrag.d); view.follow = end >= last - 1; view.end = end; }
    else { var a = Math.min(ovdrag.t0, t), b = Math.max(ovdrag.t0, t); if (b - a > 1000) { view.span = (b - a) / 1000; view.follow = b >= last - 1; view.end = b; } }
    clearWin(); dirty = true;
  };
  Array.prototype.forEach.call(document.querySelectorAll('.seg'), function (sg) {
    sg.addEventListener('click', function (e) {
      if (e.target.parentElement !== sg || e.target.classList.contains('off')) return;
      if (sg.closest('#settings') || sg.id === 'ranges' || sg.id === 'speed' || sg.id === 'math' || sg.id === 'second') return;   /* the meter says what's on */
      Array.prototype.forEach.call(sg.children, function (c) { c.classList.toggle('on', c === e.target); }); dirty = true;
    });
  });
  var idx = function (id, e) { return Array.prototype.indexOf.call($(id).children, e.target); };
  $('win').addEventListener('click', function (e) { var s = +e.target.dataset.s; if (isNaN(s)) return; view.span = s; view.follow = true; });
  $('ylog').addEventListener('click', function (e) { if (!e.target.classList.contains('off')) yLog = idx('ylog', e) === 1; });
  $('yfit').addEventListener('click', function (e) { yFitSel = idx('yfit', e) === 1; });
  $('xmode').addEventListener('click', function (e) { xElapsed = idx('xmode', e) === 1; });
  $('avgw').addEventListener('click', function (e) { if (e.target.dataset.w) avgW = +e.target.dataset.w; });
  $('bins').addEventListener('click', function (e) { if (e.target.dataset.b) bins = +e.target.dataset.b; });
  $('hlog').addEventListener('click', function (e) { hLog = idx('hlog', e) === 1; });
  $('gauss').onclick = function () { gauss = !gauss; this.classList.toggle('on', gauss); dirty = true; };
  Array.prototype.forEach.call(document.querySelectorAll('.trc'), function (t) { t.onclick = function () { tr[t.dataset.k] = !tr[t.dataset.k]; t.classList.toggle('on', tr[t.dataset.k]); dirty = true; }; });
  $('snap').onclick = function () { var vr = viewRange(); ref = D.vals.slice(vr[0], vr[1]); tr.ref = true; document.querySelector('.trc[data-k=ref]').classList.add('on'); dirty = true; };
  $('lim-lo').onchange = $('lim-hi').onchange = function () { lim = [parseFloat($('lim-lo').value), parseFloat($('lim-hi').value)]; dirty = true; };
  $('csv').onclick = function () {
    var r = sel || viewRange(), rows = [];
    for (var i = r[0]; i < r[1]; i++) rows.push([D.times[i], D.vals[i]]);
    csvDownload(F.name, rows, false);
  };
  $('png').onclick = function () {
    var c = $('main'), o = document.createElement('canvas'); o.width = c.width; o.height = c.height;
    var g = o.getContext('2d'); g.fillStyle = getComputedStyle(document.querySelector('.card')).backgroundColor; g.fillRect(0, 0, o.width, o.height); g.drawImage(c, 0, 0);
    download('openowon-plot.png', o.toDataURL());
  };
}
function download(name, url) { var a = document.createElement('a'); a.href = url; a.download = name; a.click(); }
function csvDownload(name, rows, index) {
  var s = (index ? 'index' : 'time') + ',' + name.toLowerCase().replace(/[^a-z0-9]+/g, '_') + '_' + F.unit + '\n';
  rows.forEach(function (r) { s += (index ? r[0] : new Date(r[0]).toISOString()) + ',' + (isFinite(r[1]) ? r[1].toPrecision(7) : '') + '\n'; });
  download('openowon.csv', URL.createObjectURL(new Blob([s], { type: 'text/csv' })));
}
function toast(t) { var e = $('toast'); e.textContent = t; e.classList.add('on'); clearTimeout(toast.h); toast.h = setTimeout(function () { e.classList.remove('on'); }, 1800); }

/* ================= theme, drawer ================= */
function wireChrome() {
  $('banner').addEventListener('click', function (e) {
    var k = e.target.dataset && e.target.dataset.clk;
    if (!k) return;
    banner('');
    if (k === 'sync') syncClock('Meter clock set from this device');
  });
  var th = localStorage.getItem('oo-theme') || 'bench';
  document.body.dataset.theme = th;
  segOn('theme', function (c) { return c.dataset.t === th; });
  $('theme').addEventListener('click', function (e) { if (e.target.dataset.t) { document.body.dataset.theme = e.target.dataset.t; localStorage.setItem('oo-theme', e.target.dataset.t); dirty = true; } });
  $('gear').onclick = function () { document.body.classList.add('open'); refreshStatus(); };
  $('close').onclick = $('scrim').onclick = function () { document.body.classList.remove('open'); };
  window.addEventListener('resize', function () { dirty = true; });
}

/* ================= demo: a light-dependent resistor on ohms ================= */
var demo = { seq: 0, lv: 4.4, tgt: 4.4, st: 'fn=RES;range=2;auto=1;rate=F;hold=0;rel=0;math=OFF;dual=NONE;power=0;rec=0;baud=115200;wifi=1;setup=0;cfg=00000000' };
function demoStart() {
  conn(true);
  onMessage({ t: 'hello', fw: 'demo', node: 'openowon-demo', meter: 'ours', idn: 'OWON,XDM1241,0,OpenOWON-0.1.1' });
  onMessage({ t: 'settings', raw: 'backlight|I|70|70%|10/100/10;theme|E|0|stock|stock/dark/amber/paper/synthwave;bargraph|B|1|ON|;beeper|B|1|ON|;speed|E|2|HIGH|LOW/MID/HIGH;wifi|B|1|ON|;defaults|A|0|>|;version|T|0|OpenOWON-0.1.1|;model|T|0|XDM1241|' });
  onMessage({ t: 'state', raw: demo.st });
  var items = [];
  for (var i = 0; i < 16 * 60 * 5; i++) items.push(demoReading());
  dt = 62.5; ingest(items, Date.now()); haveLive = true;
  setInterval(function () { ingest([demoReading()], Date.now()); var v = D.vals[D.vals.length - 1]; var p = OO.si(v, 6); meter.disp = [p[0], p[1] + 'Ω', '50 kΩ', 'AUTO']; }, 62.5);
}
function demoReading() {
  if (Math.random() < 1 / (16 * 8)) demo.tgt = 3.2 + Math.random() * 2.4;
  demo.lv += (demo.tgt + 0.03 * Math.sin(demo.seq / 80) - demo.lv) * (1 - Math.exp(-1 / (16 * 1.3)));
  return { seq: demo.seq++, v: Math.pow(10, demo.lv + (Math.random() - 0.5) * 0.0008), sec: 0, flags: 0x10 };
}
function demoCmd(o) { toast('demo: ' + (o.scpi || (o.name ? o.t + ' ' + o.name + (o.value != null ? '=' + o.value : '') : o.t))); }

/* ================= start ================= */
buildFns(); buildRanges(); wireControls(); wireSettings(); wireFirmware(); wireCaptures(); wirePlot(); wireChrome();
connect(); refreshStatus();
requestAnimationFrame(frame);
})();
