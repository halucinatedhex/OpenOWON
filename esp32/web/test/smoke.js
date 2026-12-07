/* A smoke run of the page under JavaScriptCore with a stub DOM: startup in
 * demo mode, then frames with every trace and mode on. Catches thrown
 * errors (undefined names, bad calls), not drawing mistakes. */
var log = [];
function stub(name) {
  var target = function () { return stub(name + '()'); };
  return new Proxy(target, {
    get: function (t, k) {
      if (k === Symbol.toPrimitive) return function () { return 0; };
      if (k === 'valueOf') return function () { return 0; };
      if (k === 'toString') return function () { return ''; };
      if (k === 'length') return 0;
      if (k in t && k !== 'name') return t[k];
      if (k === 'then') return undefined;
      t[k] = stub(name + '.' + String(k));
      return t[k];
    },
    set: function (t, k, v) { t[k] = v; return true; },
    apply: function () { return stub(name + '()'); },
  });
}
var elements = {};
function el(id) {
  if (elements[id]) return elements[id];
  var e = { id: id, dataset: {}, style: {}, children: [], innerHTML: '', textContent: '', value: '', files: [], checked: false,
    classList: { _s: {}, add: function (c) { this._s[c] = 1; }, remove: function (c) { delete this._s[c]; }, contains: function (c) { return !!this._s[c]; }, toggle: function (c, on) { if (on === undefined) on = !this._s[c]; if (on) this._s[c] = 1; else delete this._s[c]; } },
    addEventListener: function (ev, fn) { (this._l = this._l || {})[ev] = fn; },
    getBoundingClientRect: function () { return { width: 900, height: 300, left: 0, top: 0 }; },
    getContext: function () { return ctx; }, closest: function () { return null; },
    get lastElementChild() { return el(id + ':last'); }, toDataURL: function () { return ''; }, click: function () {} };
  elements[id] = e;
  return e;
}
var ctx = stub('ctx');
ctx.measureText = function (t) { return { width: String(t).length * 7 }; };
ctx.createLinearGradient = function () { return { addColorStop: function () {} }; };
var document = { getElementById: el, querySelectorAll: function () { return []; }, querySelector: function () { return el('q'); },
                 createElement: function () { return el('new' + Math.random()); }, body: { dataset: {}, classList: el('body').classList } };
var window = { devicePixelRatio: 2, addEventListener: function () {} };
var location = { search: '?demo=1', protocol: 'http:', host: 'x' };
var localStorage = { getItem: function () { return null; }, setItem: function () {} };
var getComputedStyle = function () { return { getPropertyValue: function () { return '#888'; }, backgroundColor: '#000' }; };
var frames = [];
var requestAnimationFrame = function (f) { frames.push(f); };
var timers = [];
var setTimeout = function (f) { timers.push(f); return timers.length; }, clearTimeout = function () {};
var intervals = [];
var setInterval = function (f) { intervals.push(f); return 1; };
var fetch = function () { return { then: function () { return { then: function () { return { catch: function () {} }; }, catch: function () {} }; } }; };
var confirm = function () { return true; }, alert = function () {};
var URL = { createObjectURL: function () { return ''; } }, Blob = function () {};
var WebSocket = function () {};
var Date_now = Date.now;
