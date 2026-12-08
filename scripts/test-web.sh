#!/bin/sh
# The page under JavaScriptCore, via osascript: no Node needed.
#  1. esp32/web/js/core.js (pure: stats, scales, frames, parsing) against test/run.js
#  2. a smoke run of the whole page (app.js) on a stub DOM in demo mode
# Skipped where osascript doesn't exist.
cd "$(dirname "$0")/.." || exit 1
if ! command -v osascript >/dev/null 2>&1; then echo "test-web: no osascript here, skipped"; exit 0; fi
run() {   # files... -> the last expression's value, or FAIL ...
  src=$(mktemp)
  cat "$@" > "$src"
  osascript -l JavaScript -e "ObjC.import('Foundation'); var s = \$.NSString.stringWithContentsOfFileEncodingError('$src', 4, null).js; try { eval(s) } catch (e) { 'FAIL ' + e.message + ' ' + (e.line || '') }" 2>&1
  rm -f "$src"
}
out=$(run esp32/web/js/core.js esp32/web/test/run.js)
echo "test-web core: $out"
case "$out" in ok*) ;; *) exit 1 ;; esac
drive=$(mktemp)
cat > "$drive" <<'JS'
;(function () {
  var n = 0;
  for (var k = 0; k < 40; k++) intervals.forEach(function (f) { f(); });
  for (var i = 0; i < 6 && frames.length; i++) { var f = frames.shift(); f(); n++; }
  var E = elements, step = function () { while (frames.length) { var f = frames.shift(); f(); n++; if (n > 60) break; } };
  /* a selection drag, hover, wheel zoom, the log axis, limits, a snapshot */
  E.main.onmousedown({ clientX: 200, clientY: 100 });
  E.main.onmousemove({ clientX: 500, clientY: 120 });
  window_mouseup = true;
  step();
  E.main.onwheel({ deltaY: -1, clientX: 400, preventDefault: function () {} });
  step();
  E.ylog._l.click({ target: { classList: { contains: function () { return false; } } } });
  E['lim-lo'].value = '1000'; E['lim-hi'].value = '200000'; E['lim-lo'].onchange();
  E.snap.onclick();
  E.gauss.onclick.call(E.gauss);
  E.hlog._l.click({ target: {} });
  E.xmode._l.click({ target: {} });
  E.rec.onclick.call(E.rec); for (var k = 0; k < 20; k++) intervals.forEach(function (f) { f(); }); E.rec.onclick.call(E.rec);
  E.main.ondblclick();
  E.banner._l.click({ target: { dataset: { clk: 'leave' } } });   /* the clock question's buttons */
  E.banner._l.click({ target: { dataset: { clk: 'sync' } } });
  E.settings._l.click({ target: { classList: { contains: function () { return false; } }, parentElement: null, dataset: { sync: '1' } } });
  E.clear.onclick(); step();                        /* Clear, then live readings again */
  for (var k = 0; k < 20; k++) intervals.forEach(function (f) { f(); }); step();
  E.ov.onmousedown({ clientX: 300 }); E.ov.onmousemove({ clientX: 350 });
  step();
  timers.forEach(function (t) { t(); });
  return 'ok frames=' + n;
})();
JS
out=$(run esp32/web/test/smoke.js esp32/web/js/core.js esp32/web/js/app.js "$drive")
rm -f "$drive"
echo "test-web smoke: $out"
case "$out" in ok*) ;; *) exit 1 ;; esac
# 3. the page against a stand-in C3 (esp32/web/test/proto.js): what it asks
#    for on connect, and the clock check end to end.
drive=$(mktemp)
cat > "$drive" <<'JS'
;(function () {
  var fail = [];
  function want(c, what) { if (!c) fail.push(what); }
  sock.onopen();
  want(sent.length && sent[0].t === 'hello', 'asks for hello on connect (the C3 sends nothing at the handshake)');
  c3({ t: 'hello', fw: 'link-test', node: 'm', meter: 'ours', idn: 'OWON,XDM1241,0,OpenOWON-test' });
  c3({ t: 'settings', raw: 'clock|T|0|NOT SET|;battery|T|0|4.0 V  80%|' });
  var d = lastCmd('SYST:DATE?');
  want(d, 'asks the meter for its date once the settings show a clock');
  if (d) c3({ t: 'reply', id: d.id, line: '0,0,0', timeout: false });
  var t = lastCmd('SYST:TIME?');
  want(t, 'then its time');
  if (t) c3({ t: 'reply', id: t.id, line: '0,0,0', timeout: false });
  timers.splice(0).forEach(function (f) { f(); });   /* the wait for the next whole second */
  var sets = sentCmds().filter(function (c) { return /^SYST:(DATE|TIME) \d/.test(c); });
  want(sets.length === 2, 'an unset clock is set: ' + JSON.stringify(sets));
  var now = new Date();
  want(sets[1] === 'SYST:DATE ' + now.getFullYear() + ',' + (now.getMonth() + 1) + ',' + now.getDate(), 'date from this device');
  var n = sent.length;
  c3({ t: 'settings', raw: 'clock|T|0|2026-12-08 14:05|' });
  want(!sentCmds().slice(-3).some(function (c) { return c === 'SYST:DATE?'; }) && sent.length === n, 'checked once per page load');
  /* readings: a backlog, live ones, then reconnects (a phone waking) */
  c3frames(0, 100); flush(); c3frames(100, 20);
  want(render() === '120', 'backlog + live: ' + render());
  sock.onopen(); c3frames(0, 130); flush();
  want(render() === '130', 'a reconnect adds only the new readings, got ' + render());
  elements.clear.onclick();
  sock.onopen(); c3frames(0, 140); flush();
  want(render() === '10', 'Clear survives a reconnect: only readings after it, got ' + render());
  return fail.length ? 'FAIL ' + fail.join('; ') : 'ok ' + sent.length + ' sent';
})();
JS
out=$(run esp32/web/test/smoke.js esp32/web/test/proto.js esp32/web/js/core.js esp32/web/js/app.js "$drive")
rm -f "$drive"
echo "test-web protocol: $out"
case "$out" in ok*) ;; *) exit 1 ;; esac
# 4. a fresh page whose meter clock is far out: it asks, and the question
#    stays through a reconnect's hello until answered.
drive=$(mktemp)
cat > "$drive" <<'JS'
;(function () {
  var fail = [];
  function want(c, what) { if (!c) fail.push(what); }
  sock.onopen();
  c3({ t: 'hello', fw: 'link-test', node: 'm', meter: 'ours', idn: 'x' });
  c3({ t: 'settings', raw: 'clock|T|0|2026-01-01 00:00|' });
  c3({ t: 'reply', id: lastCmd('SYST:DATE?').id, line: '2026,1,1', timeout: false });
  c3({ t: 'reply', id: lastCmd('SYST:TIME?').id, line: '0,0,0', timeout: false });
  timers.splice(0).forEach(function (f) { f(); });
  var sets = function () { return sentCmds().filter(function (c) { return /^SYST:(DATE|TIME) \d/.test(c); }); };
  want(sets().length === 0, 'far out: nothing set without asking');
  want(/Sync/.test(elements.banner.innerHTML), 'far out: asks');
  sock.onopen(); c3({ t: 'hello', fw: 'link-test', node: 'm', meter: 'ours', idn: 'x', usb_busy: false });
  want(/Sync/.test(elements.banner.innerHTML) && elements.banner.classList.contains('on'), 'the question survives a reconnect');
  elements.banner._l.click({ target: { dataset: { clk: 'sync' } } });
  timers.splice(0).forEach(function (f) { f(); });
  want(sets().length === 2, 'Sync sets it: ' + JSON.stringify(sets()));
  want(!elements.banner.classList.contains('on'), 'and the question goes');
  return fail.length ? 'FAIL ' + fail.join('; ') : 'ok';
})();
JS
out=$(run esp32/web/test/smoke.js esp32/web/test/proto.js esp32/web/js/core.js esp32/web/js/app.js "$drive")
rm -f "$drive"
echo "test-web clock question: $out"
case "$out" in ok*) exit 0 ;; *) exit 1 ;; esac
