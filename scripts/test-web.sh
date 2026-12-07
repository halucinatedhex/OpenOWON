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
  E.ov.onmousedown({ clientX: 300 }); E.ov.onmousemove({ clientX: 350 });
  step();
  timers.forEach(function (t) { t(); });
  return 'ok frames=' + n;
})();
JS
out=$(run esp32/web/test/smoke.js esp32/web/js/core.js esp32/web/js/app.js "$drive")
rm -f "$drive"
echo "test-web smoke: $out"
case "$out" in ok*) exit 0 ;; *) exit 1 ;; esac
