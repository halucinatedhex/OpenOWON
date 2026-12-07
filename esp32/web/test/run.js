/* Tests for js/core.js, run under JavaScriptCore by scripts/test-web.sh
 * (osascript -l JavaScript). Prints "ok N" or throws with the failures. */
var fails = [], count = 0;
function eq(a, b, what) {
  count++;
  var ok = typeof a === 'number' && typeof b === 'number' ? Math.abs(a - b) <= 1e-9 * Math.max(1, Math.abs(b)) : JSON.stringify(a) === JSON.stringify(b);
  if (!ok) fails.push(what + ': got ' + JSON.stringify(a) + ', want ' + JSON.stringify(b));
}
function near(a, b, tol, what) { count++; if (!(Math.abs(a - b) <= tol)) fails.push(what + ': got ' + a + ', want ' + b); }
function yes(c, what) { count++; if (!c) fails.push(what); }

/* scales */
var t = OO.nice(0, 1, 5);
eq(t.ticks, [0, 0.2, 0.4, 0.6, 0.8, 1], 'nice(0,1,5) ticks');
var lg = OO.logScale(1500, 4e5, 0, 100, true);
yes(lg.labelled.indexOf(1e4) >= 0 && lg.labelled.indexOf(1e5) >= 0, 'log labels 10k and 100k');
yes(lg.lo < 1500 && lg.hi > 4e5, 'log range padded');
eq(OO.si(14312.7, 6), ['14.3127', 'k'], 'si 14312.7');
eq(OO.si(-0.0012347, 4), ['-1.235', 'm'], 'si negative milli');
eq(OO.sic(2000), '2k', 'sic 2000');

/* time axis: a label needs ~80 CSS px, so a phone-width plot gets fewer
 * (on an iPhone, 21:03:18 21:03:20 ... ran into each other, 2026-12-06) */
var tw = OO.timeScale(0, 10, 0, 1200, true);
yes(tw.labelled.length >= 5 && tw.labelled.length <= 11, 'time axis, wide: 5-11 labels (' + tw.labelled.length + ')');
var tn = OO.timeScale(0, 10, 0, 280, true);
yes(tn.labelled.length <= 4, 'time axis, phone width: at most 4 labels (' + tn.labelled.length + ')');
var gap = (tn.map(tn.labelled[1]) - tn.map(tn.labelled[0]));
yes(gap >= 70, 'time axis, phone width: labels 70+ px apart (' + gap.toFixed(0) + ')');

/* firmware files: one picker, the page says what it was given */
function fw(head, text, len) {
  var b = new Uint8Array(len || 4096), i;
  for (i = 0; i < head.length; i++) b[i] = head[i];
  if (text) for (i = 0; i < text.length; i++) b[1000 + i] = text.charCodeAt(i);
  return b;
}
function le(v) { return [v & 255, v >>> 8 & 255, v >>> 16 & 255, v >>> 24 & 255]; }
var meterHead = le(0x2000c000).concat(le(0x0800351d));
var k1 = OO.fwKind(fw(meterHead, 'xx OpenOWON-0.2.0-rc6\0 more'));
eq(k1.kind, 'openowon', 'fwKind: OpenOWON meter image'); eq(k1.version, '0.2.0-rc6', 'fwKind: its version');
eq(OO.fwKind(fw(le(0x20006350).concat(le(0x08002aad)), 'nothing of ours')).kind, 'stock', 'fwKind: stock meter image');
var app = [0xe9, 6, 2, 0x2f].concat(new Array(28).fill(0)).concat([0x32, 0x54, 0xcd, 0xab]);
var k3 = OO.fwKind(fw(app, 'OpenOWON-0.1.2 page text; link-0.2.0-rc6\0'));
eq(k3.kind, 'link', 'fwKind: Link update (the ESP check comes first)'); eq(k3.version, 'link-0.2.0-rc6', 'fwKind: Link version');
eq(OO.fwKind(fw([0xe9, 3, 2, 0x2f], 'link-0.2.0')).kind, 'link-full', 'fwKind: Link full image (not for the page)');
eq(OO.fwKind(fw([0x50, 0x4b, 3, 4], '')).kind, 'unknown', 'fwKind: a zip');
eq(OO.fwKind(fw(meterHead, '', 32)).kind, 'unknown', 'fwKind: too short');

/* the 2nd reading: only what the meter pairs (app_dual_on_fn), and its text */
eq(OO.dualChoices('VOLT'), ['NONE', 'AC'], 'dual: DC volts offers AC');
eq(OO.dualChoices('VOLT AC'), ['NONE', 'DC', 'FREQ'], 'dual: AC volts offers DC and Hz');
eq(OO.dualChoices('CURR'), ['NONE', 'AC'], 'dual: DC current offers AC');
eq(OO.dualChoices('CURR AC'), ['NONE', 'DC', 'FREQ'], 'dual: AC current offers DC and Hz');
eq(OO.dualChoices('RES'), ['NONE'], 'dual: ohms offers none');
eq(OO.secText('VOLT AC', 0.0012346), '1.2346 mV AC', '2nd text: AC volts');
eq(OO.secText('VOLT', -2.5), '-2.5000 V DC', '2nd text: DC volts');
eq(OO.secText('FREQ', 50.02), '50.020 Hz', '2nd text: frequency');
eq(OO.secText('CURR AC', NaN), '—', '2nd text: no value yet');

/* the meter's identity, without its serial number (screenshots get shared) */
eq(OO.describeIdn('OWON,XDM1241,0,OpenOWON-0.2.0-rc7'), 'OpenOWON 0.2.0-rc7 · XDM1241', 'idn: OpenOWON');
var stockIdn = OO.describeIdn('OWON,XDM1241,24512247,V4.3.0,3');
eq(stockIdn, 'stock firmware V4.3.0 · XDM1241', 'idn: stock');
yes(stockIdn.indexOf('24512247') < 0, 'idn: no serial number');
eq(OO.describeIdn(''), '', 'idn: none yet');

/* statistics */
var s = OO.stats([1, 2, 3, 4]);
eq(s.mean, 2.5, 'mean'); eq(s.med, 2.5, 'median'); near(s.sd, Math.sqrt(1.25), 1e-12, 'sd');
eq(s.min, 1, 'min'); eq(s.max, 4, 'max'); near(s.rms, Math.sqrt(7.5), 1e-12, 'rms');
var s2 = OO.stats([1, NaN, 3]);
eq(s2.n, 2, 'NaN skipped');
var arr = [], k;
for (k = 0; k < 200; k++) arr.push(Math.sin(k / 7) * 3 + k * 0.01);
var roll = OO.rolling(arr, 25), direct = OO.stats(arr.slice(150 - 24, 151));
near(roll(150)[0], direct.mean, 1e-9, 'rolling mean');
near(roll(150)[1], direct.sd, 1e-9, 'rolling sigma');

/* the C3's frame: the same bytes as test/test_link_ring */
var vec = [0x01, 0x64, 0x00, 0x00, 0x00, 0x03, 0x00,
           0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
           0x00, 0x00, 0x10, 0xC0, 0x00, 0x00, 0x48, 0x42, 0x11, 0x01,
           0x00, 0x00, 0x40, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF];
var u8 = new Uint8Array(vec), items = OO.decodeFrame(u8.buffer);
eq(items.length, 3, 'frame items');
eq(items[0].seq, 100, 'seq0'); eq(items[0].v, 1.5, 'v0'); eq(items[0].flags, 0x10, 'flags0');
eq(items[1].seq, 101, 'seq1'); eq(items[1].v, -2.25, 'v1'); eq(items[1].sec, 50, 'sec1');
yes(items[2].gap, 'gap marked'); eq(items[2].v, 3, 'v2');

/* the meter's lines */
var st = OO.parseState('fn=VOLT AC;range=2;auto=1;cfg=1a2b');
eq(st.fn, 'VOLT AC', 'state fn'); eq(st.range, '2', 'state range');
var se = OO.parseSettings('backlight|I|40|40%|10/100/10;theme|E|2|amber|stock/dark/amber;version|T|0|OpenOWON-0.1.1|');
eq(se.length, 3, 'settings count');
eq(se[0].min, 10, 'int min'); eq(se[0].step, 10, 'int step');
eq(se[1].options, ['stock', 'dark', 'amber'], 'enum options');
eq(se[2].type, 'T', 'text type');

/* node names: the same rules as esp32/lib/wsetup */
['bench-meter', 'a', 'openowon-a3f2', 'abcdefghijklmnopqrstuvwx'].forEach(function (n) { yes(OO.nodeNameOk(n), 'name ok: ' + n); });
['', '-bench', 'bench-', 'Bench', 'bench meter', 'bench.local', 'abcdefghijklmnopqrstuvwxy'].forEach(function (n) { yes(!OO.nodeNameOk(n), 'name refused: ' + n); });

/* what shows where: the ESP32 sends no caps (everything shows); the desktop
 * live view sends caps without Wi-Fi or installs */
yes(OO.needsMet('wifi', undefined) && OO.needsMet('install', null), 'no caps: everything shows');
yes(!OO.needsMet('!install', undefined), 'no caps: the desktop note hides');
var desk = { wifi: false, install: false };
yes(!OO.needsMet('wifi', desk) && !OO.needsMet('install', desk), 'desktop: Wi-Fi and installs hide');
yes(OO.needsMet('!install', desk), 'desktop: its note shows');
yes(OO.needsMet('wifi', { wifi: true }), 'a cap that is there');

if (fails.length) throw new Error(fails.length + ' of ' + count + ' failed:\n' + fails.join('\n'));
'ok ' + count;
