/* The page against a stand-in for the C3's WebSocket (loaded after smoke.js,
 * before app.js): not demo mode, so connect() opens a socket and everything
 * the page sends is recorded in `sent`. The drive in scripts/test-web.sh
 * plays the C3's side: hello, settings, replies, frames. */
location = { search: '', protocol: 'http:', host: 'x' };
var sent = [], sock = null;
WebSocket = function (url) { sock = this; this.url = url; this.readyState = 1; this.send = function (s) { sent.push(JSON.parse(s)); }; };
function c3(m) { sock.onmessage({ data: JSON.stringify(m) }); }
function sentCmds() { return sent.filter(function (m) { return m.t === 'cmd'; }).map(function (m) { return m.scpi; }); }
function lastCmd(scpi) { var c = sent.filter(function (m) { return m.t === 'cmd' && m.scpi === scpi; }); return c[c.length - 1]; }
/* A readings frame as the C3 sends it (esp32/lib/ring; OO.decodeFrame). */
function frameBuf(seq0, n) {
  var b = new ArrayBuffer(7 + 10 * n), dv = new DataView(b);
  dv.setUint8(0, 1); dv.setUint32(1, seq0, true); dv.setUint16(5, n, true);
  for (var i = 0; i < n; i++) { var o = 7 + 10 * i; dv.setFloat32(o, 1 + i / 1000, true); dv.setFloat32(o + 4, 0, true); dv.setUint8(o + 8, 0); dv.setUint8(o + 9, i ? 1 : 0); }
  return b;
}
function c3frames(seq0, n) { sock.onmessage({ data: frameBuf(seq0, n) }); }
function flush() { timers.splice(0).forEach(function (f) { f(); }); }
function render() { for (var i = 0; i < 4 && frames.length; i++) frames.shift()(); return elements['s-n'] ? elements['s-n'].innerHTML : ''; }
