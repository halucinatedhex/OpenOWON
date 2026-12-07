/* The Wi-Fi setup page: pick a network, password, node name, connect, see
 * the result in place. Talks to /api/scan, /api/wifi, /api/forget, /api/order. */
(function () {
'use strict';
var $ = function (id) { return document.getElementById(id); };
var chosen = null, polling = null;
document.body.dataset.theme = localStorage.getItem('oo-theme') || 'bench';

function esc(s) { return String(s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }
function bars(rssi) {
  var n = rssi >= -55 ? 4 : rssi >= -65 ? 3 : rssi >= -75 ? 2 : 1, h = '';
  for (var i = 1; i <= 4; i++) h += '<i class="' + (i <= n ? 'on' : '') + '" style="height:' + (i * 3 + 2) + 'px"></i>';
  return '<span class="bars">' + h + '</span>';
}
function post(path, body) { return fetch(path, { method: 'POST', body: JSON.stringify(body) }).then(function (r) { return r.json(); }); }

function scan() {
  $('nets').innerHTML = '<div class="hint2">Scanning…</div>';
  fetch('/api/scan').then(function (r) { return r.json(); }).then(function (list) {
    var seen = {};
    list = list.filter(function (n) { if (seen[n.ssid]) return false; seen[n.ssid] = 1; return true; })
               .sort(function (a, b) { return b.rssi - a.rssi; });
    $('nets').innerHTML = list.length ? list.map(function (n) {
      return '<div class="net" data-ssid="' + esc(n.ssid) + '">' + bars(n.rssi) + '<span class="name">' + esc(n.ssid) + '</span>' +
             (n.secure ? '<span class="lock">🔒</span>' : '<span class="lock">open</span>') + '</div>';
    }).join('') : '<div class="hint2">No networks found. Rescan, or use Other network.</div>';
  }).catch(function () { $('nets').innerHTML = '<div class="hint2 bad">Scan failed.</div>'; });
}

function pick(ssid, el) {
  chosen = ssid;
  Array.prototype.forEach.call(document.querySelectorAll('.net'), function (n) { n.classList.toggle('on', n === el); });
  $('ssid').style.display = ssid === null ? 'block' : 'none';
  if (ssid === null) $('ssid').focus(); else $('pass').focus();
  validate();
}

function validate() {
  var name = $('name').value.trim(), ok = OO.nodeNameOk(name);
  $('name').classList.toggle('bad', !!name && !ok);
  $('name-hint').classList.toggle('bad', !!name && !ok);
  $('name-url').textContent = name || '…';
  var ssid = chosen === null ? $('ssid').value.trim() : chosen;
  $('go').disabled = !(ssid && ok);
}

function connect() {
  var ssid = chosen === null ? $('ssid').value.trim() : chosen, name = $('name').value.trim();
  $('result').className = 'result';
  $('result').textContent = 'Trying ' + ssid + '… (the setup network stays up meanwhile)';
  $('go').disabled = true;
  post('/api/wifi', { ssid: ssid, pass: $('pass').value, name: name }).then(function (r) {
    if (!r.ok) { $('result').className = 'result bad'; $('result').textContent = r.why || 'Not accepted'; validate(); return; }
    clearInterval(polling);
    polling = setInterval(poll, 1000);
  }).catch(function () { $('result').className = 'result bad'; $('result').textContent = 'No answer from the Link'; validate(); });
}

function poll() {
  fetch('/api/wifi').then(function (r) { return r.json(); }).then(function (w) {
    show(w);
    if (w.join === 2 || w.join === 3) {
      clearInterval(polling);
      $('result').className = 'result ' + (w.join === 2 ? 'ok' : 'bad');
      $('result').innerHTML = w.join === 2
        ? esc(w.msg) + '<br><a href="http://' + esc(w.node) + '.local/">Open http://' + esc(w.node) + '.local</a> (or http://' + esc(w.ip) + '/) once this device is back on that network.'
        : esc(w.msg) + '. Check the password and try again.';
      validate();
    }
  });
}

function show(w) {
  $('status').textContent = w.state === 'setup' ? 'Setup mode: pick the network this meter should join.'
    : w.state === 'connected' ? 'Connected' + (w.ip ? ' as http://' + w.node + '.local (' + w.ip + ')' : '') + '. You can change it here.'
    : w.state === 'off' ? 'Wi-Fi is off (Utility → WI-FI on the meter).' : 'Connecting…';
  if (!$('name').value) { $('name').value = w.node || ''; validate(); }
  $('saved').innerHTML = (w.saved && w.saved.length) ? w.saved.map(function (s, i) {
    return '<div class="row">' + esc(s) + '<span class="grow"></span>' + (i ? '<button class="btn" data-up="' + i + '">Up</button>' : '') +
           '<button class="btn" data-forget="' + esc(s) + '">Forget</button></div>';
  }).join('') : 'None yet.';
}

$('nets').addEventListener('click', function (e) { var n = e.target.closest('.net'); if (n) pick(n.dataset.ssid, n); });
$('other').onclick = function () { pick(null, this); };
$('rescan').onclick = scan;
$('show').onclick = function () { var p = $('pass'); p.type = p.type === 'password' ? 'text' : 'password'; this.textContent = p.type === 'password' ? 'Show' : 'Hide'; };
$('name').oninput = validate;
$('ssid').oninput = validate;
$('go').onclick = connect;
$('saved').addEventListener('click', function (e) {
  if (e.target.dataset.forget) post('/api/forget', { ssid: e.target.dataset.forget }).then(poll);
  if (e.target.dataset.up) post('/api/order', { from: +e.target.dataset.up, to: +e.target.dataset.up - 1 }).then(poll);
});
fetch('/api/wifi').then(function (r) { return r.json(); }).then(show).catch(function () { $('status').textContent = 'No answer from the Link.'; });
scan();
})();
