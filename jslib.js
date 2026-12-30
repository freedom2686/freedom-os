// Бібліотека JavaScript, написана на самому JavaScript: рушій виконує її перед скриптами кожної сторінки.
// $ - прихований об'єкт із вбудованими функціями рушія (jslib.c, jsdom.c); сторінка його не бачить.
(function ($) {
'use strict';
const G = globalThis, I = Symbol.iterator, L = Symbol('listeners'), D = Symbol('data');
// Дописати методи (і геттери) з літерала неперелічуваними властивостями
const def = (o, m) => {
    const copy = k => { const d = Object.getOwnPropertyDescriptor(m, k); d.enumerable = false; Object.defineProperty(o, k, d); };
    Object.getOwnPropertyNames(m).forEach(copy); Object.getOwnPropertySymbols(m).forEach(copy);
    return o;
};
const isFn = f => typeof f === 'function', isObj = o => o !== null && (typeof o === 'object' || typeof o === 'function');
const fail = e => {
    let s;
    try { s = $.isError(e) ? e + (e.stack ? ' (' + e.stack + ')' : '') : typeof e === 'object' ? JSON.stringify(e) : String(e); } catch (x) { s = 'error'; }
    $.log(2, 'Uncaught ' + s);
};
const later = [];
G.queueMicrotask = f => { later.push(f); };

// ---------- Object ----------
const create0 = Object.create0; delete Object.create0;
def(Object, {
    create(p, d) { const o = create0(p); if (d !== undefined) Object.defineProperties(o, d); return o; },
    defineProperties(o, d) { for (const k of Object.keys(d)) Object.defineProperty(o, k, d[k]); return o; },
    entries(o) { return Object.keys(o).map(k => [k, o[k]]); },
    values(o) { return Object.keys(o).map(k => o[k]); },
    assign(t, ...src) { for (const s of src) if (s !== null && s !== undefined) { for (const k of Object.keys(s)) t[k] = s[k]; for (const k of Object.getOwnPropertySymbols(s)) t[k] = s[k]; } return t; },
    fromEntries(it) { const o = {}; for (const [k, v] of it) o[k] = v; return o; },
    is(a, b) { return a === b ? a !== 0 || 1 / a === 1 / b : a !== a && b !== b; },
    getOwnPropertyDescriptors(o) { const r = {}; for (const k of Object.getOwnPropertyNames(o)) r[k] = Object.getOwnPropertyDescriptor(o, k); return r; },
    groupBy(it, f) { const r = create0(null); let i = 0; for (const x of it) { const k = f(x, i++); (r[k] = r[k] || []).push(x); } return r; },
});
Object.defineProperty(Object.prototype, '__proto__', { get() { return Object.getPrototypeOf(this); }, set(p) { Object.setPrototypeOf(this, p); }, configurable: true });
def(Object.prototype, {
    __defineGetter__(k, f) { Object.defineProperty(this, k, { get: f, enumerable: true, configurable: true }); },
    __defineSetter__(k, f) { Object.defineProperty(this, k, { set: f, enumerable: true, configurable: true }); },
});

// ---------- ітератори ----------
const split1 = String.prototype.split;
const iter = next => { const o = create0($.IterProto); o.next = next; return o; };
const idx = (a, f) => { let i = 0; return iter(() => i < a.length ? { value: f(i++), done: false } : { value: undefined, done: true }); };
def(Array.prototype, {
    [I]() { return idx(this, i => this[i]); }, values() { return idx(this, i => this[i]); }, keys() { return idx(this, i => i); }, entries() { return idx(this, i => [i, this[i]]); },
    at(i) { i = Math.trunc(i) || 0; return this[i < 0 ? this.length + i : i]; },
    flat(d = 1) { const r = []; for (const x of this) if (Array.isArray(x) && d >= 1) r.push(...x.flat(d - 1)); else r.push(x); return r; },
    flatMap(f, t) { return this.map(f, t).flat(); },
    toSorted(f) { return [...this].sort(f); }, toReversed() { return [...this].reverse(); }, toSpliced(...a) { const r = [...this]; r.splice(...a); return r; },
    with(i, v) { const r = [...this]; r[i < 0 ? r.length + i : i] = v; return r; },
    toLocaleString() { return this.join(); },
    copyWithin(t, s, e) { const p = this.slice(s, e); for (let i = 0; i < p.length && t + i < this.length; i++) this[t + i] = p[i]; return this; },
});
def(Array, {
    from(it, f, t) {
        const r = []; let i = 0;
        if (it === null || it === undefined) throw new TypeError('Array.from requires an array-like or iterable object');
        if (typeof it === 'string' || isFn(it[I])) for (const x of it) { r.push(f ? f.call(t, x, i) : x); i++; }
        else for (const n = Math.trunc(it.length) || 0; i < n; i++) r.push(f ? f.call(t, it[i], i) : it[i]);
        return r;
    },
    of(...a) { return a; },
});
def(String.prototype, { [I]() { const a = split1.call(String(this), ''); return idx(a, i => a[i]); } });
def(Map.prototype, {
    [I]() { return this.entries(); },
    entries() { let i = 0; return iter(() => { let e; while ((e = $.entry(this, i++)) === null); return e ? { value: e, done: false } : (i--, { value: undefined, done: true }); }); },
    keys() { const it = this.entries(); return iter(() => { const r = it.next(); if (!r.done) r.value = r.value[0]; return r; }); },
    values() { const it = this.entries(); return iter(() => { const r = it.next(); if (!r.done) r.value = r.value[1]; return r; }); },
    forEach(f, t) { for (const [k, v] of this) f.call(t, v, k, this); },
});
def(Set.prototype, {
    [I]() { return this.values(); }, values: Map.prototype.values, keys: Map.prototype.values,
    entries: Map.prototype.entries, forEach(f, t) { for (const v of this) f.call(t, v, v, this); },
    union(o) { return new Set([...this, ...o]); }, intersection(o) { return new Set([...this].filter(x => o.has(x))); }, difference(o) { return new Set([...this].filter(x => !o.has(x))); },
});
G.WeakMap = class WeakMap extends Map {}; G.WeakSet = class WeakSet extends Set {};
G.WeakRef = class WeakRef { constructor(o) { this[D] = o; } deref() { return this[D]; } };
G.FinalizationRegistry = class FinalizationRegistry { register() {} unregister() {} };
const syms = new Map();
def(Symbol, { for(k) { k = String(k); if (!syms.has(k)) syms.set(k, Symbol(k)); return syms.get(k); }, keyFor(s) { for (const [k, v] of syms) if (v === s) return k; } });
G.Reflect = {
    get: (...a) => $.rget(...a), set: (...a) => $.rset(...a), has: (o, k) => k in o, ownKeys: o => [...Object.getOwnPropertyNames(o), ...Object.getOwnPropertySymbols(o)],
    apply: (f, t, a) => f.apply(t, a), construct: (f, a, n) => $.construct(f, a, n || f), getPrototypeOf: Object.getPrototypeOf, setPrototypeOf(o, p) { Object.setPrototypeOf(o, p); return true; },
    defineProperty(o, k, d) { try { Object.defineProperty(o, k, d); return true; } catch (e) { return false; } }, deleteProperty: (o, k) => $.rdel(o, k), getOwnPropertyDescriptor: Object.getOwnPropertyDescriptor,
    isExtensible: Object.isExtensible, preventExtensions(o) { Object.preventExtensions(o); return true; },
};

// ---------- рядки ----------
const expand = (t, m, s) => t.indexOf('$') < 0 ? t : t.split('$$').map(p => {
    let r = '', i = 0;
    while (i < p.length) {
        const c = p[i], n = p[i + 1];
        if (c !== '$' || n === undefined) { r += c; i++; }
        else if (n === '&') { r += m[0]; i += 2; }
        else if (n === '`') { r += s.slice(0, m.index); i += 2; }
        else if (n === "'") { r += s.slice(m.index + m[0].length); i += 2; }
        else if (n >= '0' && n <= '9') { const two = p.slice(i + 1, i + 3), k = /^\d\d$/.test(two) && +two > 0 && +two < m.length ? two : n; if (+k > 0 && +k < m.length) { r += m[+k] === undefined ? '' : m[+k]; i += 1 + k.length; } else { r += '$'; i++; } }
        else if (n === '<' && m.groups) { const e = p.indexOf('>', i), v = m.groups[p.slice(i + 2, e)]; r += v === undefined ? '' : v; i = e + 1; }
        else { r += '$'; i++; }
    }
    return r;
}).join('$');
const all = (re, s) => { const r = []; let m; re.lastIndex = 0; while ((m = re.exec(s))) { r.push(m); if (m[0] === '') re.lastIndex++; } re.lastIndex = 0; return r; };
const replace = (s, ms, r) => {
    const out = []; let at = 0;
    for (const m of ms) { out.push(s.slice(at, m.index), isFn(r) ? String(r(...m, m.index, s, ...(m.groups ? [m.groups] : []))) : expand(r, m, s)); at = m.index + m[0].length; }
    out.push(s.slice(at));
    return out.join('');
};
const split0 = String.prototype.split;
def(String.prototype, {
    replace(p, r) {
        const s = String(this);
        if (!isFn(r)) r = String(r);
        if ($.isRegex(p)) { if (p.global) return replace(s, all(p, s), r); const m = p.exec(s); return m ? replace(s, [m], r) : s; }
        p = String(p);
        const i = s.indexOf(p);
        return i < 0 ? s : replace(s, [Object.assign([p], { index: i })], r);
    },
    replaceAll(p, r) {
        const s = String(this);
        if ($.isRegex(p)) return s.replace(p, r);
        p = String(p);
        const ms = [];
        for (let i = s.indexOf(p); i >= 0; i = s.indexOf(p, i + (p.length || 1))) { ms.push(Object.assign([p], { index: i })); if (i >= s.length) break; }
        return replace(s, ms, isFn(r) ? r : String(r));
    },
    match(p) { const s = String(this); if (!$.isRegex(p)) p = new RegExp(p === undefined ? '' : p); if (!p.global) return p.exec(s); const a = all(p, s).map(m => m[0]); return a.length ? a : null; },
    matchAll(p) { return all($.isRegex(p) ? p : new RegExp(p, 'g'), String(this))[I](); },
    search(p) { const m = new RegExp(p).exec(String(this)); return m ? m.index : -1; },
    split(p, n) {
        if (!$.isRegex(p)) return split0.call(this, p, n);
        const s = String(this), r = []; let at = 0;
        if (s === '') return p.exec('') ? [] : [''];
        for (const m of all(new RegExp(p.source, p.flags.replace(/[gy]/g, '') + 'g'), s)) {
            if (m[0] === '' && (m.index === at || m.index >= s.length)) continue;
            r.push(s.slice(at, m.index), ...m.slice(1)); at = m.index + m[0].length;
        }
        r.push(s.slice(at));
        return n === undefined ? r : r.slice(0, n);
    },
    padStart(n, f = ' ') { const s = String(this), k = n - s.length; f = String(f); return k > 0 && f ? f.repeat(Math.ceil(k / f.length)).slice(0, k) + s : s; },
    padEnd(n, f = ' ') { const s = String(this), k = n - s.length; f = String(f); return k > 0 && f ? s + f.repeat(Math.ceil(k / f.length)).slice(0, k) : s; },
    concat(...a) { return a.reduce((x, y) => x + y, String(this)); },
    normalize() { return String(this); }, isWellFormed() { return true; }, toWellFormed() { return String(this); },
});
def(String, { raw(t, ...v) { return t.raw.map((s, i) => s + (i < v.length && i < t.raw.length - 1 ? v[i] : '')).join(''); } });
const flags0 = Object.getOwnPropertyDescriptor(RegExp.prototype, 'flags').get;      // сторінка може підмінити flags своїм, який спитає global
for (const [n, f] of [['global', 'g'], ['ignoreCase', 'i'], ['multiline', 'm'], ['sticky', 'y'], ['unicode', 'u'], ['dotAll', 's']])
    Object.defineProperty(RegExp.prototype, n, { get() { return flags0.call(this).includes(f); }, configurable: true });
const group = n => { let [a, b] = String(n).split('.'), s = ''; const neg = a[0] === '-'; if (neg) a = a.slice(1); while (a.length > 3) { s = ',' + a.slice(-3) + s; a = a.slice(0, -3); } return (neg ? '-' : '') + a + s + (b ? '.' + b : ''); };
const fmtNum = (n, o = {}) => {
    if (!isFinite(n)) return String(n);
    let max = o.maximumFractionDigits, min = o.minimumFractionDigits || 0;
    if (max === undefined) max = Math.max(min, o.style === 'percent' ? 0 : o.style === 'currency' ? 2 : 3);
    if (o.style === 'currency' && o.minimumFractionDigits === undefined) min = max;
    let s = (o.style === 'percent' ? n * 100 : n).toFixed(max);
    if (s.includes('.')) { while (s.length - s.indexOf('.') - 1 > min && s.endsWith('0')) s = s.slice(0, -1); if (s.endsWith('.')) s = s.slice(0, -1); }
    if (o.useGrouping !== false) s = group(s);
    return o.style === 'percent' ? s + '%' : o.style === 'currency' ? (o.currency || '') + ' ' + s : s;
};
def(Number.prototype, { toLocaleString(l, o) { return fmtNum(+this, o); } });
const parse0 = JSON.parse0; delete JSON.parse0;
def(JSON, {
    parse(s, f) {
        const v = parse0(s);
        if (!isFn(f)) return v;
        const walk = (h, k) => { const x = h[k]; if (isObj(x)) for (const q of Object.keys(x)) { const y = walk(x, q); if (y === undefined) delete x[q]; else x[q] = y; } return f.call(h, k, x); };
        return walk({ '': v }, '');
    },
});

// ---------- Promise ----------
const PS = Symbol('state');
const settle = (p, st, v) => {
    const s = p[PS];
    if (s.st) return;
    s.st = st; s.v = v;
    if (st === 2 && !s.cb.length) lost.push(p);
    for (const c of s.cb) later.push(() => c(st, v));
    s.cb = [];
};
const lost = [];
const resolve = (p, v) => {
    if (p[PS].st || p[PS].lock) return;
    if (v === p) return settle(p, 2, new TypeError('Chaining cycle detected for promise'));
    let t;
    try { t = isObj(v) ? v.then : undefined; } catch (e) { return settle(p, 2, e); }
    if (!isFn(t)) return settle(p, 1, v);
    p[PS].lock = true;
    let done = false;
    later.push(() => {
        const free = () => { if (done) return false; done = true; p[PS].lock = false; return true; };
        try { t.call(v, x => { if (free()) resolve(p, x); }, e => { if (free()) settle(p, 2, e); }); } catch (e) { if (free()) settle(p, 2, e); }
    });
};
class Promise {
    constructor(f) {
        if (!isFn(f)) throw new TypeError('Promise resolver is not a function');
        def(this, { [PS]: { st: 0, v: undefined, cb: [], lock: false } });
        try { f(v => resolve(this, v), e => { if (!this[PS].lock) settle(this, 2, e); }); } catch (e) { if (!this[PS].lock) settle(this, 2, e); }
    }
    then(a, b) {
        const s = this[PS], p = new Promise(() => {});
        const run = (st, v) => {
            const f = st === 1 ? a : b;
            if (!isFn(f)) return st === 1 ? resolve(p, v) : settle(p, 2, v);
            try { resolve(p, f(v)); } catch (e) { settle(p, 2, e); }
        };
        s.seen = true;
        if (s.st) later.push(() => run(s.st, s.v)); else s.cb.push(run);
        return p;
    }
    catch(b) { return this.then(undefined, b); }
    finally(f) { return this.then(v => Promise.resolve(f()).then(() => v), e => Promise.resolve(f()).then(() => { throw e; })); }
    static resolve(v) { return v instanceof Promise ? v : new Promise(r => r(v)); }
    static reject(e) { return new Promise((r, j) => j(e)); }
    static withResolvers() { const o = {}; o.promise = new Promise((a, b) => { o.resolve = a; o.reject = b; }); return o; }
    static all(it) { return new Promise((r, j) => { const o = []; let n = 0, i = 0; for (const p of it) { const k = i++; n++; Promise.resolve(p).then(v => { o[k] = v; if (!--n) r(o); }, j); } if (!i) r(o); }); }
    static allSettled(it) { return Promise.all([...it].map(p => Promise.resolve(p).then(value => ({ status: 'fulfilled', value }), reason => ({ status: 'rejected', reason })))); }
    static race(it) { return new Promise((r, j) => { for (const p of it) Promise.resolve(p).then(r, j); }); }
    static any(it) { return new Promise((r, j) => { const e = []; let n = 0, i = 0; for (const p of it) { const k = i++; n++; Promise.resolve(p).then(r, x => { e[k] = x; if (!--n) j(Object.assign(new Error('All promises were rejected'), { name: 'AggregateError', errors: e })); }); } if (!i) j(new Error('All promises were rejected')); }); }
}
def(G, { Promise });
$.async = g => new Promise((r, j) => {                       // рушій викликає це для кожної async-функції
    const step = (m, v) => {
        let x;
        try { x = g[m](v); } catch (e) { return j(e); }
        if (x.done) r(x.value); else Promise.resolve(x.value).then(v => step('next', v), e => step('throw', e));
    };
    step('next');
});
$.drain = () => {
    for (let i = 0; i < later.length; i++) { try { later[i](); } catch (e) { fail(e); } if (i > 1000) { later.splice(0, i + 1); i = -1; } }
    later.length = 0;
    for (const p of lost.splice(0)) if (!p[PS].seen) fail(p[PS].v);
};

// ---------- Date (лише UTC: часового поясу система не знає) ----------
const DAY = 864e5, WD = ['Sunday', 'Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday'];
const MN = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
const days = (y, m) => { y += Math.floor(m / 12); m = (m % 12 + 12) % 12; const Y = m < 2 ? y - 1 : y, era = Math.floor(Y / 400), yo = Y - era * 400, d = Math.floor((153 * ((m + 10) % 12) + 2) / 5), e = yo * 365 + Math.floor(yo / 4) - Math.floor(yo / 100) + d; return era * 146097 + e - 719468; };
const civil = t => {
    const z = Math.floor(t / DAY) + 719468, era = Math.floor(z / 146097), e = z - era * 146097, yo = Math.floor((e - Math.floor(e / 1460) + Math.floor(e / 36524) - Math.floor(e / 146096)) / 365);
    const doy = e - (365 * yo + Math.floor(yo / 4) - Math.floor(yo / 100)), mp = Math.floor((5 * doy + 2) / 153), m = mp < 10 ? mp + 2 : mp - 10, r = (t % DAY + DAY) % DAY;
    return [yo + era * 400 + (m < 2 ? 1 : 0), m, doy - Math.floor((153 * mp + 2) / 5) + 1, Math.floor(r / 36e5), Math.floor(r / 6e4) % 60, Math.floor(r / 1e3) % 60, r % 1000];
};
const utc = (y, m = 0, d = 1, h = 0, n = 0, s = 0, ms = 0) => { [y, m, d, h, n, s, ms] = [y, m, d, h, n, s, ms].map(x => Math.trunc(x)); if (y >= 0 && y <= 99) y += 1900; const t = (days(y, m) + d - 1) * DAY + h * 36e5 + n * 6e4 + s * 1e3 + ms; return Math.abs(t) <= 864e13 ? t : NaN; };
const parseDate = s => {
    s = String(s).trim();
    let m = /^([+-]?\d{4,6})(?:-(\d\d?))?(?:-(\d\d?))?(?:[T ](\d\d?):(\d\d)(?::(\d\d)(?:[.,](\d+))?)?)?\s*(Z|[+-]\d\d:?\d\d)?$/i.exec(s);
    const zone = z => { if (!z || /^(z|gmt|utc)$/i.test(z)) return 0; const q = /([+-])(\d\d):?(\d\d)/.exec(z); return q ? (q[1] === '-' ? 1 : -1) * (+q[2] * 60 + +q[3]) * 6e4 : 0; };
    if (m) return utc(+m[1], (m[2] || 1) - 1, +(m[3] || 1), +(m[4] || 0), +(m[5] || 0), +(m[6] || 0), +((m[7] || '0') + '00').slice(0, 3)) + zone(m[8]);
    m = /^(\d\d?)\/(\d\d?)\/(\d{4})(?:,?\s+(\d\d?):(\d\d)(?::(\d\d))?)?/.exec(s);
    if (m) return utc(+m[3], m[1] - 1, +m[2], +(m[4] || 0), +(m[5] || 0), +(m[6] || 0));
    const y = /\b(\d{4})\b/.exec(s), mo = MN.findIndex(x => new RegExp('\\b' + x.slice(0, 3), 'i').test(s)), d = /\b(\d\d?)\b(?!:)/.exec(s), t = /(\d\d?):(\d\d)(?::(\d\d))?/.exec(s), z = /(?:gmt|utc)?\s*([+-]\d\d:?\d\d)/i.exec(s);
    return y && mo >= 0 ? utc(+y[1], mo, d ? +d[1] : 1, t ? +t[1] : 0, t ? +t[2] : 0, t && t[3] ? +t[3] : 0) + zone(z && z[1]) : NaN;
};
const p2 = n => String(n).padStart(2, '0');
class Date {
    constructor(...a) { const t = a.length === 0 ? $.now() : a.length > 1 ? utc(...a) : a[0] instanceof Date ? a[0][D] : typeof a[0] === 'string' ? parseDate(a[0]) : Math.trunc(Number(a[0])); def(this, { [D]: t }); }
    static now() { return $.now(); }
    static parse(s) { return parseDate(s); }
    static UTC(...a) { return utc(...a); }
    getTime() { return this[D]; } valueOf() { return this[D]; } setTime(t) { return this[D] = Number(t); } getTimezoneOffset() { return 0; } getYear() { return this.getFullYear() - 1900; }
    getDay() { return isNaN(this[D]) ? NaN : ((Math.floor(this[D] / DAY) + 4) % 7 + 7) % 7; } getUTCDay() { return this.getDay(); }
    toISOString() { if (isNaN(this[D])) throw new RangeError('Invalid time value'); const [y, m, d, h, n, s, ms] = civil(this[D]); return (y < 0 || y > 9999 ? (y < 0 ? '-' : '+') + String(Math.abs(y)).padStart(6, '0') : String(y).padStart(4, '0')) + '-' + p2(m + 1) + '-' + p2(d) + 'T' + p2(h) + ':' + p2(n) + ':' + p2(s) + '.' + String(ms).padStart(3, '0') + 'Z'; }
    toJSON() { return isNaN(this[D]) ? null : this.toISOString(); }
    toDateString() { if (isNaN(this[D])) return 'Invalid Date'; const [y, m, d] = civil(this[D]); return WD[this.getDay()].slice(0, 3) + ' ' + MN[m].slice(0, 3) + ' ' + p2(d) + ' ' + y; }
    toTimeString() { const [, , , h, n, s] = civil(this[D]); return p2(h) + ':' + p2(n) + ':' + p2(s) + ' GMT+0000 (UTC)'; }
    toString() { return isNaN(this[D]) ? 'Invalid Date' : this.toDateString() + ' ' + this.toTimeString(); }
    toUTCString() { if (isNaN(this[D])) return 'Invalid Date'; const [y, m, d, h, n, s] = civil(this[D]); return WD[this.getDay()].slice(0, 3) + ', ' + p2(d) + ' ' + MN[m].slice(0, 3) + ' ' + y + ' ' + p2(h) + ':' + p2(n) + ':' + p2(s) + ' GMT'; }
    toGMTString() { return this.toUTCString(); }
    toLocaleDateString(l, o) { return fmtDate(this, l, o || { year: 'numeric', month: 'numeric', day: 'numeric' }); }
    toLocaleTimeString(l, o) { return fmtDate(this, l, o || { hour: '2-digit', minute: '2-digit', second: '2-digit' }); }
    toLocaleString(l, o) { return o ? fmtDate(this, l, o) : this.toLocaleDateString(l) + ', ' + this.toLocaleTimeString(l); }
    [Symbol.toPrimitive](h) { return h === 'number' ? this[D] : this.toString(); }
}
const UK = ['січня', 'лютого', 'березня', 'квітня', 'травня', 'червня', 'липня', 'серпня', 'вересня', 'жовтня', 'листопада', 'грудня'], UW = ['неділя', 'понеділок', 'вівторок', 'середа', 'четвер', "п'ятниця", 'субота'];
const fmtDate = (t, l, o) => {
    if (isNaN(t[D])) return 'Invalid Date';
    const [y, m, d, h, n, s] = civil(t[D]), uk = String(l || 'uk').startsWith('uk'), words = o.month === 'long' || o.month === 'short', dt = [], tm = [];
    const yr = o.year && (o.year === '2-digit' ? p2(y % 100) : String(y)), dy = o.day && (o.day === '2-digit' || (uk && !words) ? p2(d) : String(d));
    const mo = o.month && (words ? (uk ? (o.month === 'short' ? UK[m].slice(0, 3) + '.' : UK[m]) : o.month === 'short' ? MN[m].slice(0, 3) : MN[m]) : o.month === '2-digit' || uk ? p2(m + 1) : String(m + 1));
    if (uk) dt.push(...[dy, mo, yr].filter(Boolean)); else dt.push(...[mo, dy, yr].filter(Boolean));
    let r = words ? (uk ? dt.join(' ') : (mo || '') + (dy ? ' ' + dy : '') + (yr ? ', ' + yr : '')) : dt.join(uk ? '.' : '/');
    if (o.weekday) r = (uk ? UW : WD)[t.getDay()].slice(0, o.weekday === 'long' ? 99 : uk ? 2 : 3) + (r ? ', ' + r : '');
    const h12 = o.hour12 === undefined ? !uk && l !== undefined && !/GB|de|fr/.test(l) : o.hour12;
    if (o.hour) tm.push(h12 ? String(h % 12 || 12) : p2(h));
    if (o.minute) tm.push(p2(n)); if (o.second) tm.push(p2(s));
    if (tm.length) r += (r ? ', ' : '') + tm.join(':') + (h12 && o.hour ? (h < 12 ? ' AM' : ' PM') : '');
    return r || t.toLocaleDateString(l);
};
['FullYear', 'Month', 'Date', 'Hours', 'Minutes', 'Seconds', 'Milliseconds'].forEach((n, i) => {
    const get = function () { return isNaN(this[D]) ? NaN : civil(this[D])[i]; };
    const set = function (...a) { const c = civil(isNaN(this[D]) ? 0 : this[D]); a.forEach((v, k) => { c[i + k] = Number(v); }); const y = c[0]; c[0] = 2000; let t = utc(...c); t += (days(y, c[1]) - days(2000, c[1])) * DAY; return this[D] = t; };
    def(Date.prototype, { ['get' + n]: get, ['getUTC' + n]: get, ['set' + n]: set, ['setUTC' + n]: set });
});
def(G, { Date });
G.Intl = {
    NumberFormat: function (l, o) { return { format: n => fmtNum(Number(n), o), resolvedOptions: () => ({ locale: 'uk' }) }; },
    DateTimeFormat: function (l, o) { return { format: d => fmtDate(new Date(d === undefined ? $.now() : d), l, o || { year: 'numeric', month: 'numeric', day: 'numeric' }), resolvedOptions: () => ({ locale: 'uk', timeZone: 'UTC' }) }; },
    PluralRules: function () { return { select: n => n === 1 ? 'one' : 'other' }; }, Collator: function () { return { compare: (a, b) => String(a).localeCompare(b) }; },
};

// ---------- двійкові масиви: звичайні масиви з приведенням ----------
// Масив живе окремо від буфера: buffer - знімок його байтів, а запис через DataView повертається в усі масиви цього буфера
const pull = b => { const m = b[D]; for (const v of m.v) { const q = $.bytes(v.a, v.k); if (!v.o && (q.length >= m.b.length || !m.b.length)) m.b = q; else for (let i = 0; i < q.length; i++) m.b[v.o + i] = q[i]; } return m; };
class ArrayBuffer {
    constructor(n = 0) { def(this, { [D]: { b: new Array(n).fill(0), v: [] } }); }
    get byteLength() { return pull(this).b.length; } slice(a, e) { const r = new ArrayBuffer(0); r[D].b = pull(this).b.slice(a, e); return r; } static isView(x) { return x instanceof DataView || !!x && x[BF] !== undefined; }
}
const BF = Symbol('view'), KINDS = [['Int8Array', 1], ['Uint8Array', 1], ['Uint8ClampedArray', 1], ['Int16Array', 2], ['Uint16Array', 2], ['Int32Array', 4], ['Uint32Array', 4], ['Float32Array', 4], ['Float64Array', 8]];
G.ArrayBuffer = ArrayBuffer;
KINDS.forEach(([n, size], k) => {
    const C = class extends Array {
        constructor(a = 0, off = 0, len) {
            super(); def(this, { [BF]: null, byteOffset: off });
            if (typeof a === 'number') { this.length = a; this.fill(0); return; }
            const buf = a instanceof ArrayBuffer, v = buf ? $.nums(pull(a).b, off, len === undefined ? Math.floor((a[D].b.length - off) / size) : len, k) : a[BF] === undefined || a.constructor !== C ? $.nums($.bytes(Array.from(a), k), 0, -1, k) : a;
            this.length = v.length; for (let i = 0; i < v.length; i++) this[i] = v[i];
            if (buf) { def(this, { [BF]: a }); a[D].v.push({ a: this, o: off, k, size }); }
        }
        set(a, o = 0) { Array.from(a).forEach((x, i) => { this[o + i] = x; }); }
        subarray(a, b) { return new C(this.slice(a, b)); }
        get byteLength() { return this.length * size; }
        get buffer() { if (!this[BF]) { const b = new ArrayBuffer(0); b[D].v.push({ a: this, o: 0, k, size }); def(this, { [BF]: b }); } pull(this[BF]); return this[BF]; }
        static from(a, f) { return new C(Array.from(a, f)); } static of(...a) { return new C(a); }
    };
    C.BYTES_PER_ELEMENT = C.prototype.BYTES_PER_ELEMENT = size; Object.defineProperty(C, 'name', { value: n }); G[n] = C;
});
class DataView { constructor(b, o = 0, n) { def(this, { [D]: b }); this.buffer = b; this.byteOffset = o; this.byteLength = n === undefined ? b.byteLength - o : n; } }
KINDS.forEach(([n, size], k) => {
    if (k === 2) return;
    const nm = n.replace('Array', ''), at = (v, o) => { o = Number(o) || 0; if (o < 0 || o + size > v.byteLength) throw new RangeError('Offset is outside the bounds of the DataView'); return v.byteOffset + o; };
    def(DataView.prototype, {
        ['get' + nm](o, le) { const p = at(this, o), b = pull(this[D]).b.slice(p, p + size); return $.nums(le ? b : b.reverse(), 0, 1, k)[0]; },
        ['set' + nm](o, x, le) {
            const p = at(this, o), m = pull(this[D]), b = $.bytes([x], k); if (!le) b.reverse();
            for (let i = 0; i < size; i++) m.b[p + i] = b[i];
            for (const v of m.v) for (let i = Math.max(0, Math.floor((p - v.o) / v.size)); i < v.a.length && v.o + i * v.size < p + size; i++) v.a[i] = $.nums(m.b, v.o + i * v.size, 1, v.k)[0];
        },
    });
});
G.DataView = DataView;
const utf8 = s => { const e = encodeURIComponent(s), r = []; for (let i = 0; i < e.length; i++) if (e[i] === '%') { r.push(parseInt(e.substr(i + 1, 2), 16)); i += 2; } else r.push(e.charCodeAt(i)); return r; };
const unutf8 = a => { try { return decodeURIComponent(Array.from(a, b => '%' + b.toString(16).padStart(2, '0')).join('')); } catch (e) { return String.fromCharCode(...a); } };
G.TextEncoder = class TextEncoder { encode(s = '') { return new Uint8Array(utf8(s)); } };
G.TextDecoder = class TextDecoder { decode(a = []) { return unutf8(a); } };
const B64 = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
G.btoa = s => { s = String(s); let r = ''; for (let i = 0; i < s.length; i += 3) { const a = s.charCodeAt(i), b = s.charCodeAt(i + 1), c = s.charCodeAt(i + 2), n = a << 16 | (b || 0) << 8 | (c || 0); r += B64[n >> 18 & 63] + B64[n >> 12 & 63] + (isNaN(b) ? '=' : B64[n >> 6 & 63]) + (isNaN(c) ? '=' : B64[n & 63]); } return r; };
G.atob = s => { s = String(s).replace(/[\s=]+/g, ''); let r = '', n = 0, b = 0; for (const c of s) { const v = B64.indexOf(c); if (v < 0) throw new Error('The string to be decoded is not correctly encoded'); n = n << 6 | v; b += 6; if (b >= 8) { b -= 8; r += String.fromCharCode(n >> b & 255); n &= (1 << b) - 1; } } return r; };
G.crypto = { getRandomValues(a) { for (let i = 0; i < a.length; i++) a[i] = Math.floor(Math.random() * 256); return a; }, randomUUID() { return 'xxxxxxxx-xxxx-4xxx-8xxx-xxxxxxxxxxxx'.replace(/x/g, () => Math.floor(Math.random() * 16).toString(16)); } };
G.structuredClone = v => { const seen = new Map(), go = x => { if (!isObj(x)) return x; if (seen.has(x)) return seen.get(x); let r; if (Array.isArray(x)) { r = []; seen.set(x, r); x.forEach(y => r.push(go(y))); } else if (x instanceof Date) r = new Date(+x); else if (x instanceof Map) r = new Map([...x].map(go)); else if (x instanceof Set) r = new Set([...x].map(go)); else { r = {}; seen.set(x, r); for (const k of Object.keys(x)) r[k] = go(x[k]); } return r; }; return go(v); };
G.Proxy = function Proxy(t, h) { if (!new.target) throw new TypeError("Constructor Proxy requires 'new'"); return $.proxy(t, h); };
G.Proxy.revocable = (t, h) => { const proxy = $.proxy(t, h); return { proxy, revoke() { $.revoke(proxy); } }; };

// ---------- console ----------
const show = (x, d = 0) => {
    if (typeof x === 'string') return d ? JSON.stringify(x) : x;
    if (isFn(x)) return 'ƒ ' + (x.name || 'anonymous') + '()';
    if (!isObj(x)) return typeof x === 'symbol' ? x.toString() : Object.is(x, -0) ? '-0' : String(x);
    if ($.isError(x)) return x + (x.stack ? ' (' + x.stack + ')' : '');
    if ($.isNode(x)) return x.nodeType === 1 ? '<' + x.localName + (x.id ? ' id="' + x.id + '"' : '') + '>' : x.nodeName;
    if (d > 2) return Array.isArray(x) ? '[…]' : '{…}';
    if (Array.isArray(x)) return '[' + x.slice(0, 50).map(y => show(y, d + 1)).join(', ') + (x.length > 50 ? ', …' : '') + ']';
    if (x instanceof Date || $.isRegex(x)) return String(x);
    if (x instanceof Map) return 'Map(' + x.size + ') ' + show([...x], d + 1);
    if (x instanceof Set) return 'Set(' + x.size + ') ' + show([...x], d + 1);
    const n = x.constructor && x.constructor.name;
    return (n && n !== 'Object' ? n + ' ' : '') + '{' + Object.keys(x).slice(0, 30).map(k => k + ': ' + show(x[k], d + 1)).join(', ') + '}';
};
const say = l => (...a) => $.log(l, a.map(x => show(x)).join(' '));
const counts = {}, marks = {};
G.console = { log: say(0), info: say(0), debug: say(0), warn: say(1), error: say(2), trace: say(0), dir: say(0), dirxml: say(0), table: say(0), group: say(0), groupCollapsed: say(0), groupEnd() {}, clear() {},
    assert(c, ...a) { if (!c) say(2)('Assertion failed:', ...a); }, count(k = 'default') { counts[k] = (counts[k] || 0) + 1; say(0)(k + ': ' + counts[k]); }, time(k = 'default') { marks[k] = $.ms(); }, timeLog(k = 'default') { say(0)(k + ': ' + ($.ms() - marks[k]) + ' ms'); }, timeEnd(k = 'default') { say(0)(k + ': ' + ($.ms() - marks[k]) + ' ms'); } };

// ---------- таймери ----------
let timers = [], tid = 0;
const addTimer = (f, ms, rep, a) => { if (!isFn(f)) f = new Function(String(f)); ms = Math.max(Number(ms) || 0, rep ? 10 : 0); timers.push({ id: ++tid, at: $.ms() + ms, f, every: rep ? ms : 0, a }); return tid; };
const drop = id => { timers = timers.filter(t => t.id !== id); };
G.setTimeout = (f, ms, ...a) => addTimer(f, ms, false, a); G.setInterval = (f, ms, ...a) => addTimer(f, ms, true, a); G.setImmediate = (f, ...a) => addTimer(f, 0, false, a);
G.clearTimeout = G.clearInterval = G.clearImmediate = drop;
G.requestAnimationFrame = f => addTimer(() => f($.ms()), 33, false, []); G.cancelAnimationFrame = drop;
G.requestIdleCallback = f => addTimer(() => f({ didTimeout: false, timeRemaining: () => 10 }), 20, false, []); G.cancelIdleCallback = drop;
$.timers = () => {
    const now = $.ms(), due = timers.filter(t => t.at <= now).sort((a, b) => a.at - b.at || a.id - b.id);
    for (const t of due) {
        if (!timers.includes(t)) continue;                   // його щойно скасував сусід
        if (t.every) t.at = Math.max(t.at + t.every, now + 1); else drop(t.id);
        try { t.f(...t.a); } catch (e) { fail(e); }
        $.drain();
    }
    return timers.length ? Math.max(0, Math.min(...timers.map(t => t.at)) - $.ms()) : -1;
};

// ---------- події ----------
class Event {
    constructor(type, o = {}) { this.type = String(type); this.bubbles = !!o.bubbles; this.cancelable = !!o.cancelable; this.composed = !!o.composed; this.defaultPrevented = false; this.target = this.currentTarget = null; this.eventPhase = 0; this.timeStamp = $.ms(); this.isTrusted = false; }
    preventDefault() { if (this.cancelable) this.defaultPrevented = true; }
    stopPropagation() { this.cancelBubble = true; } stopImmediatePropagation() { this.cancelBubble = this[D] = true; }
    get srcElement() { return this.target; } get returnValue() { return !this.defaultPrevented; } set returnValue(v) { if (!v) this.preventDefault(); }
    initEvent(t, b, c) { this.type = t; this.bubbles = !!b; this.cancelable = !!c; }
    composedPath() { const r = []; for (let n = this.target; n; n = n.parentNode) r.push(n); r.push(G); return r; }
}
const sub = (name, P, dflt) => { const C = class extends P { constructor(t, o = {}) { super(t, o); for (const k in dflt) this[k] = o[k] === undefined ? dflt[k] : o[k]; } }; Object.defineProperty(C, 'name', { value: name }); G[name] = C; return C; };
G.Event = Event;
const UIEvent = sub('UIEvent', Event, { detail: 0, view: null }), keys = { ctrlKey: false, shiftKey: false, altKey: false, metaKey: false };
const MouseEvent = sub('MouseEvent', UIEvent, { clientX: 0, clientY: 0, pageX: 0, pageY: 0, screenX: 0, screenY: 0, offsetX: 0, offsetY: 0, button: 0, buttons: 0, which: 1, relatedTarget: null, ...keys });
sub('PointerEvent', MouseEvent, { pointerId: 1, pointerType: 'mouse' }); sub('WheelEvent', MouseEvent, { deltaX: 0, deltaY: 0 }); sub('TouchEvent', UIEvent, { touches: [] });
const KeyboardEvent = sub('KeyboardEvent', UIEvent, { key: '', code: '', keyCode: 0, which: 0, charCode: 0, repeat: false, ...keys });
const InputEvent = sub('InputEvent', UIEvent, { data: null, inputType: 'insertText' });
sub('CustomEvent', Event, { detail: null }); sub('FocusEvent', UIEvent, { relatedTarget: null }); sub('MessageEvent', Event, { data: null, origin: '' }); sub('ErrorEvent', Event, { message: '', error: null }); sub('ProgressEvent', Event, { loaded: 0, total: 0 }); sub('SubmitEvent', Event, { submitter: null });
for (const n of ['PopState', 'HashChange', 'Storage', 'PageTransition', 'BeforeUnload', 'PromiseRejection', 'Animation', 'Transition', 'MediaQueryList', 'Clipboard', 'Composition', 'Drag'])
    sub(n + 'Event', n === 'Drag' ? MouseEvent : n === 'Clipboard' || n === 'Composition' ? UIEvent : Event, { PopState: { state: null }, HashChange: { oldURL: '', newURL: '' }, Storage: { key: null, oldValue: null, newValue: null, url: '' }, PageTransition: { persisted: false }, PromiseRejection: { promise: null, reason: undefined },
        Animation: { animationName: '', elapsedTime: 0 }, Transition: { propertyName: '', elapsedTime: 0 }, MediaQueryList: { matches: false, media: '' }, Clipboard: { clipboardData: null }, Composition: { data: '' }, Drag: { dataTransfer: null } }[n] || {});
CustomEvent.prototype.initCustomEvent = function (t, b, c, d) { this.initEvent(t, b, c); this.detail = d; };

const list = (o, t) => { const m = o[L]; return m && m[t] || []; };
const inline = (n, type) => {                                // onclick="..." у розмітці
    const c = $.isNode(n) && n.nodeType === 1 && $.attr(n, 'on' + type);
    if (!c) return null;
    const h = n[D] || (def(n, { [D]: {} }), n[D]);
    if (!h[type] || h[type].c !== c) { let f = null; try { f = new Function('event', c); } catch (e) { fail(e); } h[type] = { c, f }; }
    return h[type].f;
};
const fire = (o, e, cap, only) => {
    e.currentTarget = o;
    for (const l of list(o, e.type).slice()) {
        if (e[D]) return;
        if (!only && l.cap !== cap) continue;
        if (l.once) o.removeEventListener(e.type, l.f, l.cap);
        try { if (isFn(l.f)) l.f.call(o, e); else l.f.handleEvent(e); } catch (x) { fail(x); }
    }
    if (cap && !only) return;
    const h = isFn(o['on' + e.type]) ? o['on' + e.type] : inline(o, e.type);
    if (h && !e[D]) try { if (h.call(o, e) === false) { e.cancelable = true; e.preventDefault(); } } catch (x) { fail(x); }
};
class EventTarget {
    addEventListener(t, f, o) { if (!f) return; const cap = !!(isObj(o) ? o.capture : o), m = this[L] || (def(this, { [L]: {} }), this[L]), l = m[t] = m[t] || []; if (!l.some(x => x.f === f && x.cap === cap)) l.push({ f, cap, once: !!(isObj(o) && o.once) }); if (isObj(o) && o.signal) o.signal.addEventListener('abort', () => this.removeEventListener(t, f, cap)); }
    removeEventListener(t, f, o) { const cap = !!(isObj(o) ? o.capture : o), m = this[L]; if (m && m[t]) m[t] = m[t].filter(x => x.f !== f || x.cap !== cap); }
    dispatchEvent(e) {
        const path = [];
        e.target = this !== G ? this : e.type === 'load' ? document : G; e.cancelBubble = false;
        if ($.isNode(this)) { for (let n = this.parentNode; n; n = n.parentNode) path.push(n); if (e.type !== 'load') path.push(G); }
        for (let i = path.length; i-- && !e.cancelBubble;) fire(path[i], e, true);
        if (!e.cancelBubble) fire(this, e, false, true);
        if (e.bubbles) for (let i = 0; i < path.length && !e.cancelBubble; i++) fire(path[i], e, false);
        e.currentTarget = null;
        return !e.defaultPrevented;
    }
    attachEvent(t, f) { this.addEventListener(t.slice(2), f); }
}
G.EventTarget = EventTarget;
for (const k of ['addEventListener', 'removeEventListener', 'dispatchEvent']) G[k] = EventTarget.prototype[k].bind(G);
G.DOMException = class DOMException extends Error { constructor(m = '', n = 'Error') { super(m); def(this, { name: String(n), code: { NotFoundError: 8, NotSupportedError: 9, InvalidStateError: 11, SyntaxError: 12, InvalidAccessError: 15, SecurityError: 18, NetworkError: 19, AbortError: 20, QuotaExceededError: 22, TimeoutError: 23 }[n] || 0 }); } };
class AbortSignal extends EventTarget {
    constructor() { super(); this.aborted = false; this.reason = undefined; this.onabort = null; } throwIfAborted() { if (this.aborted) throw this.reason; }
    static abort(r) { const c = new G.AbortController(); c.abort(r); return c.signal; }
    static timeout(ms) { const c = new G.AbortController(); setTimeout(() => c.abort(new DOMException('The operation timed out', 'TimeoutError')), ms); return c.signal; }
    static any(l) { const c = new G.AbortController(); for (const s of l) if (s.aborted) c.abort(s.reason); else s.addEventListener('abort', () => c.abort(s.reason)); return c.signal; }
}
G.AbortSignal = AbortSignal;
G.AbortController = class AbortController { constructor() { this.signal = new AbortSignal(); } abort(r) { const s = this.signal; if (s.aborted) return; s.aborted = true; s.reason = r === undefined ? new DOMException('The operation was aborted', 'AbortError') : r; s.dispatchEvent(new Event('abort')); } };

// ---------- вузли ----------
const html = s => s === null || s === undefined ? '' : String(s);
const toNode = x => $.isNode(x) ? x : $.ctext(x);
const memo = f => { const m = new Map(); return k => { let v = m.get(k); if (v === undefined) { v = f(k); if (m.size < 2000) m.set(k, v); } return v; }; };
const camel = memo(k => k.replace(/-([a-z])/g, (m, c) => c.toUpperCase())), kebab = memo(k => k.replace(/[A-Z]/g, c => '-' + c.toLowerCase()));
const named = a => { for (const e of a) for (const k of [e.id, e.name]) if (k && !(k in a)) def(a, { [k]: e }); return a; };      // form.elements.email, document.forms.search
const listOf = a => { def(a, { item: i => a[i] || null, namedItem: n => a.find(x => x.id === n || x.name === n) || null }); return a; };
class Node extends EventTarget {
    get nodeType() { return $.type(this); }
    get nodeName() { const n = $.tag(this); return $.type(this) === 1 ? n.toUpperCase() : n; }
    get nodeValue() { return $.type(this) === 3 ? $.text(this) : null; } set nodeValue(v) { if ($.type(this) === 3) $.setText(this, html(v)); }
    get parentNode() { return $.parent(this); } get parentElement() { const p = $.parent(this); return p && $.type(p) === 1 ? p : null; }
    get firstChild() { return $.first(this); } get lastChild() { return $.last(this); } get nextSibling() { return $.next(this); } get previousSibling() { return $.prev(this); }
    get childNodes() { return listOf($.kids(this)); } hasChildNodes() { return $.first(this) !== null; }
    get textContent() { return $.type(this) === 9 ? null : $.text(this); } set textContent(v) { $.setText(this, html(v)); }
    get ownerDocument() { return document; } get isConnected() { return $.contains(document, this); } get baseURI() { return $.info('base'); }
    getRootNode() { let n = this, p; while ((p = $.parent(n))) n = p; return n; }
    appendChild(c) { return ran(c, () => $.insert(this, c)); } insertBefore(c, b) { return ran(c, () => $.insert(this, c, b)); }
    removeChild(c) { if (!c || $.parent(c) !== this) throw new Error('The node to be removed is not a child of this node'); $.remove(c); return c; }
    replaceChild(c, o) { if (!o || $.parent(o) !== this) throw new Error('The node to be replaced is not a child of this node'); ran(c, () => $.insert(this, c, o)); $.remove(o); return o; }
    cloneNode(d) { return $.clone(this, d); } contains(n) { return $.contains(this, n); } isSameNode(n) { return this === n; } isEqualNode(n) { return !!n && $.outer(this) === $.outer(n); }
    normalize() {}
    compareDocumentPosition(o) { if (this === o) return 0; if ($.contains(this, o)) return 20; if ($.contains(o, this)) return 10; const p = n => { const r = []; for (; n; n = $.parent(n)) r.unshift(n); return r; }, a = p(this), b = p(o); if (a[0] !== b[0]) return 1; let i = 0; while (a[i] === b[i]) i++; for (let n = a[i]; n; n = $.next(n)) if (n === b[i]) return 4; return 2; }
}
Object.assign(Node, { ELEMENT_NODE: 1, TEXT_NODE: 3, COMMENT_NODE: 8, DOCUMENT_NODE: 9, DOCUMENT_FRAGMENT_NODE: 11 }); Object.assign(Node.prototype, { ELEMENT_NODE: 1, TEXT_NODE: 3, COMMENT_NODE: 8, DOCUMENT_NODE: 9, DOCUMENT_FRAGMENT_NODE: 11 });
// Вставлений скрипт має виконатись, картинка - завантажитись: про нові вузли знає сторінка (page.c)
const ran = (c, f) => {
    const was = $.isNode(c) && $.contains(document, c), t = $.isNode(c) ? $.type(c) : 0;
    const news = was || t === 3 ? [] : t === 11 ? $.elems(c) : t === 1 ? [c] : [];
    f();
    for (const n of news) if ($.contains(document, n)) for (const s of $.tag(n) === 'script' ? [n] : $.byTag(n, 'script')) $.cmd('script', '', s);
    return c;
};
const parentMix = {
    get children() { return listOf($.elems(this)); }, get childElementCount() { return $.elems(this).length; },
    get firstElementChild() { return $.elems(this)[0] || null; }, get lastElementChild() { return $.elems(this).pop() || null; },
    querySelector(s) { return $.query(this, String(s)); }, querySelectorAll(s) { return listOf($.queryAll(this, String(s))); },
    getElementsByTagName(t) { return listOf($.byTag(this, String(t))); }, getElementsByClassName(c) { const w = String(c).trim().split(/\s+/); return listOf($.byTag(this, '*').filter(n => w.every(x => n.classList.contains(x)))); },
    append(...a) { for (const x of a) this.appendChild(toNode(x)); }, prepend(...a) { const f = $.first(this); for (const x of a) this.insertBefore(toNode(x), f); }, replaceChildren(...a) { $.setText(this, ''); this.append(...a); },
};
const childMix = {
    remove() { $.remove(this); }, before(...a) { for (const x of a) this.parentNode.insertBefore(toNode(x), this); }, after(...a) { const n = $.next(this), p = this.parentNode; for (const x of a) p.insertBefore(toNode(x), n); },
    replaceWith(...a) { this.before(...a); $.remove(this); },
    get nextElementSibling() { let n = this; while ((n = $.next(n)) && $.type(n) !== 1); return n; }, get previousElementSibling() { let n = this; while ((n = $.prev(n)) && $.type(n) !== 1); return n; },
};
class Text extends Node { constructor(s = '') { return $.ctext(s); } get data() { return $.text(this); } set data(v) { $.setText(this, html(v)); } get length() { return this.data.length; } get wholeText() { return this.data; } }
def(Text.prototype, childMix);
class DocumentFragment extends Node { constructor() { return $.cfrag(); } getElementById(id) { return $.query(this, '#' + id); } }
def(DocumentFragment.prototype, parentMix);

class DOMTokenList {
    constructor(n, a) { def(this, { [D]: { n, a } }); }
    get value() { return html($.attr(this[D].n, this[D].a)); } set value(v) { $.setAttr(this[D].n, this[D].a, v); }
    get length() { return words(this).length; } item(i) { return words(this)[i] || null; } contains(c) { return words(this).includes(String(c)); }
    add(...c) { const w = words(this); for (const x of c) if (!w.includes(String(x))) w.push(String(x)); this.value = w.join(' '); }
    remove(...c) { if (this.value) this.value = words(this).filter(x => !c.some(y => String(y) === x)).join(' '); }
    toggle(c, f) { const on = f === undefined ? !this.contains(c) : !!f; if (on) this.add(c); else this.remove(c); return on; }
    replace(a, b) { if (!this.contains(a)) return false; this.remove(a); this.add(b); return true; }
    forEach(f, t) { words(this).forEach(f, t); } toString() { return this.value; } [I]() { return words(this)[I](); }
}
const words = l => [...new Set(l.value.split(/\s+/).filter(Boolean))];

// element.style: читаємо й пишемо атрибут style. Властивості - геттери на прототипі
const readCss = n => { const m = new Map(); for (const p of html($.attr(n, 'style')).match(/(?:[^;("']|\([^)]*\)|"[^"]*"|'[^']*')+/g) || []) { const i = p.indexOf(':'); if (i > 0) { const k = p.slice(0, i).trim(); m.set(k.startsWith('--') ? k : k.toLowerCase(), p.slice(i + 1).trim()); } } return m; };
class CSSStyleDeclaration {
    constructor(n) { def(this, { [D]: n }); }
    get cssText() { return html($.attr(this[D], 'style')); } set cssText(v) { $.setAttr(this[D], 'style', html(v)); }
    get length() { return readCss(this[D]).size; } item(i) { return [...readCss(this[D]).keys()][i] || ''; }
    getPropertyValue(k) { return html(readCss(this[D]).get(String(k))).replace(/\s*!important$/, ''); } getPropertyPriority(k) { return /!important$/.test(html(readCss(this[D]).get(k))) ? 'important' : ''; }
    setProperty(k, v, p) { const m = readCss(this[D]); v = html(v).trim(); if (v === '') m.delete(k); else m.set(k, v + (p ? ' !important' : '')); $.setAttr(this[D], 'style', [...m].map(([a, b]) => a + ': ' + b + ';').join(' ')); }
    removeProperty(k) { const o = this.getPropertyValue(k); this.setProperty(k, ''); return o; }
}
const PROPS = ('align-content align-items align-self animation background background-color background-image background-position background-repeat background-size border border-bottom border-bottom-color border-bottom-width border-collapse border-color '
    + 'border-left border-left-color border-left-width border-radius border-right border-right-color border-right-width border-style border-top border-top-color border-top-width border-width bottom box-shadow box-sizing clear clip-path color column-gap cursor direction display filter flex '
    + 'flex-basis flex-direction flex-grow flex-shrink flex-wrap font font-family font-size font-style font-weight gap grid-column grid-row grid-template-columns grid-template-rows height inset justify-content left letter-spacing line-height list-style '
    + 'margin margin-bottom margin-left margin-right margin-top max-height max-width min-height min-width object-fit opacity order outline overflow overflow-x overflow-y padding padding-bottom padding-left padding-right padding-top pointer-events '
    + 'position right row-gap scroll-behavior text-align text-decoration text-overflow text-shadow text-transform top touch-action transform transform-origin transition user-select vertical-align visibility white-space width will-change word-break word-spacing word-wrap z-index zoom').split(' ');
for (const p of PROPS) for (const k of new Set([p, camel(p), 'webkit' + camel('-' + p)])) Object.defineProperty(CSSStyleDeclaration.prototype, k, { get() { return this.getPropertyValue(p); }, set(v) { this.setProperty(p, v); }, configurable: true, enumerable: true });
Object.defineProperty(CSSStyleDeclaration.prototype, 'cssFloat', { get() { return this.getPropertyValue('float'); }, set(v) { this.setProperty('float', v); }, configurable: true });

const rect = n => { const [x, y, w, h] = $.cmd('rect', '', n) || [0, 0, 0, 0]; return { x, y, width: w, height: h, left: x, top: y, right: x + w, bottom: y + h, toJSON() { return { x, y, width: w, height: h }; } }; };
const num = (n, a) => { const v = parseInt($.attr(n, a)); return isNaN(v) ? undefined : v; };
const isSvg = n => { for (; n && $.type(n) === 1; n = $.parent(n)) { const t = $.tag(n); if (t === 'svg') return true; if (t === 'foreignobject') return false; } return false; };
class Element extends Node {
    get tagName() { return $.tag(this).toUpperCase(); } get localName() { return $.tag(this); } get namespaceURI() { return isSvg(this) ? 'http://www.w3.org/2000/svg' : 'http://www.w3.org/1999/xhtml'; } get prefix() { return null; }
    get id() { return html($.attr(this, 'id')); } set id(v) { $.setAttr(this, 'id', v); }
    get className() { return html($.attr(this, 'class')); } set className(v) { $.setAttr(this, 'class', html(v)); }
    get classList() { return new DOMTokenList(this, 'class'); } set classList(v) { this.className = v; }
    get innerHTML() { return $.html(this); } set innerHTML(v) { $.setHtml(this, html(v)); }
    get outerHTML() { return $.outer(this); } set outerHTML(v) { const f = $.frag(html(v), this.parentNode ? $.tag(this.parentNode) : 'div'); $.insert(this.parentNode, f, this); $.remove(this); }
    insertAdjacentHTML(w, s) { const p = /^(before|after)(begin|end)$/i.exec(w); if (!p) throw new Error('Invalid position'); this.insertAdjacentElement(w, $.frag(html(s), $.tag(/begin$/i.test(w) === /^before/i.test(w) ? this.parentNode : this))); }
    insertAdjacentElement(w, e) { w = w.toLowerCase(); if (w === 'beforebegin') $.insert(this.parentNode, e, this); else if (w === 'afterbegin') $.insert(this, e, $.first(this)); else if (w === 'beforeend') $.insert(this, e); else $.insert(this.parentNode, e, $.next(this)); return e; }
    insertAdjacentText(w, s) { this.insertAdjacentElement(w, $.ctext(s)); }
    getAttribute(k) { return $.attr(this, String(k).toLowerCase()); } setAttribute(k, v) { $.setAttr(this, String(k).toLowerCase(), v); } removeAttribute(k) { $.delAttr(this, String(k).toLowerCase()); } hasAttribute(k) { return $.attr(this, String(k).toLowerCase()) !== null; }
    getAttributeNames() { return $.attrs(this); } hasAttributes() { return $.attrs(this).length > 0; } toggleAttribute(k, f) { const on = f === undefined ? !this.hasAttribute(k) : f; if (on) this.setAttribute(k, ''); else this.removeAttribute(k); return on; }
    getAttributeNS(n, k) { return this.getAttribute(k); } setAttributeNS(n, k, v) { this.setAttribute(k, v); } hasAttributeNS(n, k) { return this.hasAttribute(k); } removeAttributeNS(n, k) { this.removeAttribute(k); }
    getAttributeNode(k) { return this.attributes.find(a => a.name === String(k).toLowerCase()) || null; } setAttributeNode(a) { this.setAttribute(a.name, a.value); return null; } removeAttributeNode(a) { this.removeAttribute(a.name); return a; }
    get attributes() { const n = this; return def($.attrs(n).map(name => ({ name, localName: name, nodeName: name, nodeType: 2, ownerElement: n, specified: true, get value() { return html($.attr(n, name)); }, set value(v) { $.setAttr(n, name, v); }, get nodeValue() { return this.value; }, get textContent() { return this.value; } })), {
        item(i) { return this[i] || null; }, getNamedItem(k) { return this.find(a => a.name === String(k).toLowerCase()) || null; }, setNamedItem(a) { n.setAttribute(a.name, a.value); return null; }, removeNamedItem(k) { const a = this.getNamedItem(k); n.removeAttribute(k); return a; }, getNamedItemNS(x, k) { return this.getNamedItem(k); } }); }
    matches(s) { return $.matches(this, String(s)); } webkitMatchesSelector(s) { return this.matches(s); } msMatchesSelector(s) { return this.matches(s); } closest(s) { for (let n = this; n && $.type(n) === 1; n = $.parent(n)) if ($.matches(n, String(s))) return n; return null; }
    get dataset() {
        const n = this, o = {};
        for (const a of $.attrs(n)) if (a.startsWith('data-')) Object.defineProperty(o, camel(a.slice(5)), { get: () => html($.attr(n, a)), set: v => $.setAttr(n, a, v), enumerable: true, configurable: true });
        return n[DS] ? (Object.keys(n[DS]).forEach(k => { if (!(k in o)) { $.setAttr(n, 'data-' + kebab(k), n[DS][k]); } else if (Object.getOwnPropertyDescriptor(n[DS], k).value !== undefined) o[k] = n[DS][k]; }), n[DS] = o) : (def(n, { [DS]: o }), o);
    }
    get style() { if (!this[ST]) def(this, { [ST]: new CSSStyleDeclaration(this) }); return this[ST]; } set style(v) { this.style.cssText = v; }
    getBoundingClientRect() { const r = rect(this), y = G.scrollY; r.y -= y; r.top -= y; r.bottom -= y; return r; } getClientRects() { return [this.getBoundingClientRect()]; }
    get offsetWidth() { return rect(this).width; } get offsetHeight() { return rect(this).height; } get offsetLeft() { return rect(this).x; } get offsetTop() { return rect(this).y; } get offsetParent() { return this.isConnected && this !== document.body && this !== document.documentElement && rect(this).width ? document.body : null; }
    get clientWidth() { return this === document.documentElement ? G.innerWidth : rect(this).width; } get clientHeight() { return this === document.documentElement ? G.innerHeight : rect(this).height; } get scrollWidth() { return rect(this).width; } get scrollHeight() { return rect(this).height; }
    get clientLeft() { return 0; } get clientTop() { return 0; } get scrollTop() { return this === document.documentElement ? G.scrollY : 0; } set scrollTop(v) { if (this === document.documentElement || this === document.body) G.scrollTo(0, v); } get scrollLeft() { return 0; } set scrollLeft(v) {}
    scrollIntoView() { $.cmd('scroll', String(Math.max(0, rect(this).y - 8))); } scroll() {} scrollTo() {} scrollBy() {} getAnimations() { return []; } animate() { return { play() {}, pause() {}, cancel() {}, finished: Promise.resolve(), addEventListener() {} }; }
    focus() { $.cmd('focus', '', this); } blur() { $.cmd('blur', '', this); } click() { $.click(this); } attachShadow() { return this; } setPointerCapture() {} releasePointerCapture() {} hasPointerCapture() { return false; } get shadowRoot() { return null; } get assignedSlot() { return null; }
    requestFullscreen() { return Promise.reject(new TypeError('Fullscreen is not supported')); } checkVisibility() { return this.isConnected && $.computed(this, 'display') !== 'none'; } get outerText() { return this.innerText; }
    get contentEditable() { return html($.attr(this, 'contenteditable')) || 'inherit'; } set contentEditable(v) { $.setAttr(this, 'contenteditable', html(v)); } get draggable() { return $.attr(this, 'draggable') === 'true'; } set draggable(v) { $.setAttr(this, 'draggable', String(!!v)); }
    get innerText() { return $.text(this).replace(/[ \t\n]+/g, ' ').trim(); } set innerText(v) { $.setText(this, html(v)); }
    get hidden() { return this.hasAttribute('hidden'); } set hidden(v) { this.toggleAttribute('hidden', !!v); }
    get isContentEditable() { return false; }
}
const SH = Symbol('sheet'), CX = Symbol('canvas'), DS = Symbol('dataset'), ST = Symbol('style'), FR = Symbol('frame');
def(Element.prototype, parentMix); def(Element.prototype, childMix);
// Властивості, що просто відображають атрибут
for (const [p, a] of [['title'], ['lang'], ['dir'], ['alt'], ['name'], ['rel'], ['target'], ['type'], ['placeholder'], ['htmlFor', 'for'], ['htmlContent', 'content'], ['media'], ['method'], ['accept'], ['role'], ['label'], ['srcset'], ['sizes'], ['loading'], ['crossOrigin', 'crossorigin'], ['slot'], ['accessKey', 'accesskey'], ['download'], ['cite'], ['scope'], ['pattern'], ['min'], ['max'], ['step'], ['align'], ['bgColor', 'bgcolor'], ['charset'], ['content'], ['enctype'], ['autocomplete'], ['nonce'], ['popover'], ['integrity'], ['httpEquiv', 'http-equiv'], ['decoding'], ['inputMode', 'inputmode'], ['summary'], ['headers']])
    Object.defineProperty(Element.prototype, p, { get() { const v = $.attr(this, a || p); return v === null && p === 'type' && this.localName === 'input' ? 'text' : p === 'content' && this.localName === 'template' ? this : html(v); }, set(v) { $.setAttr(this, a || p, html(v)); }, configurable: true });
for (const [p, a] of [['disabled'], ['readOnly', 'readonly'], ['required'], ['multiple'], ['autofocus'], ['open'], ['async'], ['defer'], ['controls'], ['loop'], ['muted'], ['autoplay'], ['noValidate', 'novalidate'], ['defaultChecked', 'checked'], ['reversed'], ['inert'], ['noModule', 'nomodule'], ['allowFullscreen', 'allowfullscreen']])
    Object.defineProperty(Element.prototype, p, { get() { return $.attr(this, a || p) !== null; }, set(v) { this.toggleAttribute(a || p, !!v); }, configurable: true });
for (const [p, dflt] of [['tabIndex', -1], ['maxLength', -1], ['colSpan', 1], ['rowSpan', 1], ['size', 20], ['rows', 2], ['cols', 20], ['start', 1], ['border', 0], ['cellPadding', 0], ['cellSpacing', 0]])
    Object.defineProperty(Element.prototype, p, { get() { if (p === 'rows' && this.localName !== 'textarea') return listOf($.byTag(this, 'tr')); const v = num(this, p.toLowerCase()); return v === undefined ? dflt : v; }, set(v) { $.setAttr(this, p.toLowerCase(), v); }, configurable: true });
const absUrl = u => { try { return new URL(u, $.info('base')).href; } catch (e) { return u; } };
for (const p of ['href', 'src', 'action', 'poster', 'data']) Object.defineProperty(Element.prototype, p, { get() { const v = $.attr(this, p); return v === null ? '' : absUrl(v); }, set(v) { $.setAttr(this, p, v); }, configurable: true });
for (const p of ['protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin']) Object.defineProperty(Element.prototype, p, { get() { if (this.localName !== 'a' && this.localName !== 'area') return undefined; try { return new URL(this.href)[p]; } catch (e) { return ''; } }, configurable: true });
def(Element.prototype, {
    get value() { const t = this.localName; return t === 'li' || t === 'progress' ? num(this, 'value') || 0 : t === 'input' || t === 'textarea' || t === 'select' || t === 'option' ? $.value(this) : html($.attr(this, 'value')); },
    set value(v) { const t = this.localName; if (t === 'input' || t === 'textarea') $.setValue(this, html(v)); else if (t === 'select') { for (const o of this.options) if (o.value === String(v)) { pick(this, o); return; } } else $.setAttr(this, 'value', html(v)); },
    get defaultValue() { return html($.attr(this, 'value')); }, set defaultValue(v) { $.setAttr(this, 'value', v); }, get valueAsNumber() { return parseFloat(this.value); }, set valueAsNumber(v) { this.value = v; },
    get checked() { return $.checked(this); }, set checked(v) { check(this, v); }, get indeterminate() { return false; }, set indeterminate(v) {},
    get options() { return listOf($.byTag(this, 'option')); }, get selectedIndex() { const o = this.options, i = o.findIndex(x => $.attr(x, 'selected') !== null); return i < 0 && o.length ? 0 : i; }, set selectedIndex(i) { const o = this.options[i]; if (o) pick(this, o); }, get selectedOptions() { return listOf(this.options.filter((x, i) => i === this.selectedIndex)); },
    get selected() { const s = this.closest('select'); return s ? s.options[s.selectedIndex] === this : false; }, set selected(v) { const s = this.closest('select'); if (v && s) pick(s, this); }, get index() { const s = this.closest('select'); return s ? s.options.indexOf(this) : 0; },
    add(o, b) { this.insertBefore(o, typeof b === 'number' ? this.options[b] : b || null); },
    get text() { return this.localName === 'body' ? '' : $.text(this).trim(); }, set text(v) { $.setText(this, v); },
    get form() { return this.closest('form'); }, get labels() { return this.id ? document.querySelectorAll('label[for="' + this.id + '"]') : []; }, get control() { return this.htmlFor ? document.getElementById(this.htmlFor) : this.querySelector('input,select,textarea'); },
    get elements() { return named(listOf(this.querySelectorAll('input,select,textarea,button'))); }, submit() { $.cmd('submit', '', this); }, requestSubmit() { $.submit(this); }, reset() { for (const e of this.elements) { if (e.type === 'checkbox' || e.type === 'radio') e.checked = e.defaultChecked; else if (e.localName !== 'button' && e.localName !== 'select') e.value = e.localName === 'textarea' ? e.textContent : e.defaultValue; } },
    checkValidity() { return !this.required || this.value !== ''; }, reportValidity() { return this.checkValidity(); }, setCustomValidity() {}, get validity() { return { valid: this.checkValidity() }; }, select() { this.focus(); }, setSelectionRange() {}, get selectionStart() { return this.value.length; }, set selectionStart(v) {}, get selectionEnd() { return this.value.length; }, set selectionEnd(v) {},
    get width() { const v = num(this, 'width'); return v === undefined ? rect(this).width : v; }, set width(v) { $.setAttr(this, 'width', v); }, get height() { const v = num(this, 'height'); return v === undefined ? rect(this).height : v; }, set height(v) { $.setAttr(this, 'height', v); },
    get naturalWidth() { return ($.cmd('natural', '', this) || [0])[0]; }, get naturalHeight() { return ($.cmd('natural', '', this) || [0, 0])[1]; }, get complete() { return true; }, decode() { return Promise.resolve(); },
    get cells() { return listOf($.elems(this).filter(x => x.localName === 'td' || x.localName === 'th')); }, get tBodies() { return listOf($.elems(this).filter(x => x.localName === 'tbody')); }, get rowIndex() { const t = this.closest('table'); return t ? $.byTag(t, 'tr').indexOf(this) : -1; }, get cellIndex() { return this.parentNode ? this.parentNode.cells.indexOf(this) : -1; },
    insertRow(i = -1) { const b = this.localName === 'table' ? this.tBodies[0] || this.appendChild($.create('tbody')) : this, r = $.create('tr'); b.insertBefore(r, i < 0 ? null : $.elems(b)[i] || null); return r; }, insertCell(i = -1) { const c = $.create('td'); this.insertBefore(c, i < 0 ? null : this.cells[i] || null); return c; }, deleteRow(i) { const r = $.byTag(this, 'tr'); $.remove(r[i < 0 ? r.length - 1 : i]); },
    showModal() { this.open = true; }, show() { this.open = true; }, close() { this.open = false; }, play() { return Promise.reject(new Error('NotSupportedError: media playback is not supported')); }, pause() {}, load() {}, get paused() { return true; }, canPlayType() { return ''; }, getContext(t) { return this.localName === 'canvas' && t === '2d' ? this[CX] || (def(this, { [CX]: canvas2d(this) }), this[CX]) : null; }, toDataURL() { return 'data:,'; }, toBlob(f) { setTimeout(() => f(null), 0); },
    get sheet() { return this.localName === 'style' && this.isConnected ? this[SH] || (def(this, { [SH]: new CSSStyleSheet(D, this) }), this[SH]) : null; },
    // Вміст <iframe> не вантажимо; порожній документ - щоб бібліотеки, які ним користуються, не падали
    get contentDocument() { if (this.localName !== 'iframe') return undefined; if (!this[FR]) { const b = $.create('body'); def(this, { [FR]: { body: b, head: $.create('head'), documentElement: b, readyState: 'complete', open() { return this; }, write() {}, close() {}, createElement: t => $.create(t), createTextNode: t => $.ctext(t), getElementById: () => null, getElementsByTagName(t) { return t === 'head' ? listOf([this.head]) : t === 'body' ? listOf([b]) : b.getElementsByTagName(t); }, getElementsByClassName: c => b.getElementsByClassName(c), createDocumentFragment: () => $.cfrag(), createComment: () => $.ctext(''), querySelector: q => b.querySelector(q), querySelectorAll: q => b.querySelectorAll(q), addEventListener() {}, removeEventListener() {} } }); } return this[FR]; },
    get contentWindow() { return this.localName === 'iframe' ? { document: this.contentDocument, postMessage() {}, addEventListener() {}, removeEventListener() {}, location: { href: 'about:blank' } } : undefined; },
});
// Полотна не малюємо: контекст приймає всі команди й нічого не показує, щоб через графік не зупинявся решта скрипту
const canvas2d = c => {
    const data = (w, h) => ({ width: w, height: h, colorSpace: 'srgb', data: new Uint8ClampedArray(w * h > 262144 ? 0 : w * h * 4) });
    const x = { canvas: c, fillStyle: '#000000', strokeStyle: '#000000', lineWidth: 1, lineCap: 'butt', lineJoin: 'miter', miterLimit: 10, globalAlpha: 1, globalCompositeOperation: 'source-over', font: '10px sans-serif', textAlign: 'start', textBaseline: 'alphabetic', shadowBlur: 0, shadowColor: 'rgba(0, 0, 0, 0)', shadowOffsetX: 0, shadowOffsetY: 0, imageSmoothingEnabled: true, filter: 'none',
        measureText(s) { const w = String(s).length * (parseFloat(this.font.replace(/^[^\d]*/, '')) || 10) * 0.55; return { width: w, actualBoundingBoxLeft: 0, actualBoundingBoxRight: w, actualBoundingBoxAscent: 8, actualBoundingBoxDescent: 2, fontBoundingBoxAscent: 9, fontBoundingBoxDescent: 2 }; },
        getImageData: (a, b, w, h) => data(w, h), createImageData: (w, h) => isObj(w) ? data(w.width, w.height) : data(w, h), createPattern: () => ({ setTransform() {} }), isPointInPath: () => false, isPointInStroke: () => false, getLineDash: () => [], getContextAttributes: () => ({ alpha: true }) };
    for (const k of ['createLinearGradient', 'createRadialGradient', 'createConicGradient']) x[k] = () => ({ addColorStop() {} });
    for (const k of 'save restore scale rotate translate transform setTransform resetTransform clearRect fillRect strokeRect beginPath closePath moveTo lineTo bezierCurveTo quadraticCurveTo arc arcTo ellipse rect roundRect fill stroke clip fillText strokeText drawImage putImageData setLineDash drawFocusIfNeeded reset'.split(' ')) x[k] = () => {};
    return x;
};
const pick = (s, o) => { for (const x of s.options) if (x !== o) $.delAttr(x, 'selected'); $.setAttr(o, 'selected', ''); };
const check = (n, v) => { if (v && n.type === 'radio' && n.name) for (const r of $.queryAll(n.closest('form') || document, 'input[type=radio]')) if (r !== n && r.name === n.name) $.setChecked(r, false); $.setChecked(n, !!v); };

// Веб-шрифтів немає: FontFace "завантажується" одразу, а текст малюється найближчим вбудованим шрифтом
class FontFace { constructor(f, src, o = {}) { Object.assign(this, { family: String(f), style: 'normal', weight: 'normal', stretch: 'normal', unicodeRange: 'U+0-10FFFF', display: 'auto' }, o); this.status = 'unloaded'; this.loaded = Promise.resolve(this); } load() { this.status = 'loaded'; return this.loaded; } }
class FontFaceSet extends EventTarget {
    constructor() { super(); def(this, { [D]: new Set() }); this.status = 'loaded'; this.onloading = this.onloadingdone = this.onloadingerror = null; this.ready = Promise.resolve(this); }
    add(f) { this[D].add(f); return this; } delete(f) { return this[D].delete(f); } has(f) { return this[D].has(f); } clear() { this[D].clear(); } forEach(f, t) { this[D].forEach(f, t); } get size() { return this[D].size; } [I]() { return this[D][I](); } values() { return this[D].values(); }
    check() { return true; } load() { return Promise.resolve([]); }
}
const FONTS = new FontFaceSet(), AS = Symbol('adopted'), DOCTYPE = { name: 'html', publicId: '', systemId: '', nodeType: 10, nodeName: 'html' };
const NodeFilter = { FILTER_ACCEPT: 1, FILTER_REJECT: 2, FILTER_SKIP: 3, SHOW_ALL: 0xFFFFFFFF, SHOW_ELEMENT: 1, SHOW_TEXT: 4, SHOW_COMMENT: 128, SHOW_DOCUMENT: 256, SHOW_DOCUMENT_FRAGMENT: 1024 };
class TreeWalker {
    constructor(r, w, f) { def(this, { [D]: { w: w === null ? -1 : w | 0, f } }); this.root = this.currentNode = r; this.whatToShow = w; this.filter = f || null; }
    [L](n) { const { w, f } = this[D]; return !(w & 1 << $.type(n) - 1) ? 3 : f ? (isFn(f) ? f(n) : f.acceptNode(n)) : 1; }
    nextNode() {
        let n = this.currentNode, skip = false;
        for (;;) {
            let q = skip ? null : $.first(n);
            while (!q && n && n !== this.root) { q = $.next(n); if (!q) n = $.parent(n); }
            if (!q) return null;
            n = q; const v = this[L](n); skip = v === 2;
            if (v === 1) return this.currentNode = n;
        }
    }
    parentNode() { for (let n = this.currentNode; n && n !== this.root;) { n = $.parent(n); if (n && this[L](n) === 1) return this.currentNode = n; } return null; }
    previousNode() { for (let n = this.currentNode; n && n !== this.root;) { let q = $.prev(n); if (q) for (let c; (c = $.elems(q).length || $.first(q) ? q.lastChild : null);) q = c; n = q || $.parent(n); if (n && this[L](n) === 1) return this.currentNode = n; } return null; }
    firstChild() { for (let n = $.first(this.currentNode); n; n = $.next(n)) if (this[L](n) === 1) return this.currentNode = n; return null; } nextSibling() { for (let n = $.next(this.currentNode); n; n = $.next(n)) if (this[L](n) === 1) return this.currentNode = n; return null; }
}
class NodeIterator extends TreeWalker { nextNode() { if (!this[I]) { def(this, { [I]: true }); if (this[L](this.root) === 1) return this.root; } return super.nextNode(); } detach() {} }

class Document extends Node {
    get documentElement() { return $.elems(this)[0] || null; } get body() { return $.query(this, 'body'); } set body(b) { const o = this.body; if (o) o.replaceWith(b); } get head() { return $.query(this, 'head'); }
    get title() { const t = $.query(this, 'title'); return t ? $.text(t).replace(/\s+/g, ' ').trim() : ''; } set title(v) { let t = $.query(this, 'title'); if (!t) this.head.appendChild(t = $.create('title')); $.setText(t, v); }
    getElementById(id) { return $.byId(String(id)); } getElementsByName(n) { return listOf($.byTag(this, '*').filter(x => $.attr(x, 'name') === n)); }
    createElement(t) { return $.create(String(t)); } createElementNS(n, t) { return $.create(String(t)); } createTextNode(s) { return $.ctext(s); } createDocumentFragment() { return $.cfrag(); } createComment() { return $.ctext(''); } createAttribute(n) { return { name: n, value: '' }; }
    createEvent(t) { return new (G[t] || G[t.replace(/s$/, '')] || Event)(''); } importNode(n, d) { return $.clone(n, d); } adoptNode(n) { $.remove(n); return n; }
    createRange() { return { setStart() {}, setEnd() {}, selectNode() {}, selectNodeContents() {}, collapse() {}, createContextualFragment: s => $.frag(s), getBoundingClientRect: () => rect(document.body), getClientRects: () => [] }; }
    createTreeWalker(r, w = -1, f) { return new TreeWalker(r, w, f); } createNodeIterator(r, w = -1, f) { return new NodeIterator(r, w, f); } createAttributeNS(n, k) { return { name: k, value: '' }; } createCDATASection(s) { return $.ctext(s); } createProcessingInstruction() { return $.ctext(''); }
    get doctype() { return DOCTYPE; } get dir() { const e = this.documentElement; return e ? e.dir : ''; } set dir(v) { this.documentElement.dir = v; } get designMode() { return 'off'; } set designMode(v) {} get anchors() { return listOf($.queryAll(this, 'a[name]')); } get embeds() { return listOf($.byTag(this, 'embed')); } get plugins() { return this.embeds; }
    get fullscreenEnabled() { return false; } get fullscreenElement() { return null; } exitFullscreen() { return Promise.reject(new TypeError('Fullscreen is not supported')); } get adoptedStyleSheets() { return this[AS] || (def(this, { [AS]: [] }), this[AS]); } set adoptedStyleSheets(v) { def(this, { [AS]: [...v] }); }
    getAnimations() { return []; } queryCommandSupported() { return false; } queryCommandEnabled() { return false; } queryCommandState() { return false; } hasStorageAccess() { return Promise.resolve(false); } elementsFromPoint() { return []; } caretRangeFromPoint() { return null; } get pointerLockElement() { return null; }
    write(...a) { const s = a.join(''), c = this.currentScript, f = $.frag(s, 'body'); if (c && $.parent(c)) ran(f, () => $.insert($.parent(c), f, $.next(c))); else ran(f, () => $.insert(this.body, f)); } writeln(...a) { this.write(...a, '\n'); } open() { return this; } close() {}
    get forms() { return named(listOf($.byTag(this, 'form'))); } get images() { return listOf($.byTag(this, 'img')); } get links() { return listOf($.queryAll(this, 'a[href]')); } get scripts() { return listOf($.byTag(this, 'script')); } get all() { return listOf($.byTag(this, '*')); } get styleSheets() { return listOf($.byTag(this, 'style').map(s => s.sheet)); }
    get URL() { return $.info('url'); } get documentURI() { return $.info('url'); } get location() { return G.location; } set location(v) { G.location.href = v; } get domain() { return G.location.hostname; } get referrer() { return ''; } get lastModified() { return ''; } get characterSet() { return 'UTF-8'; } get charset() { return 'UTF-8'; } get contentType() { return 'text/html'; } get compatMode() { return 'CSS1Compat'; }
    get readyState() { return $.info('state'); } get activeElement() { return $.focused || this.body; } get defaultView() { return G; } get hidden() { return false; } get visibilityState() { return 'visible'; } hasFocus() { return true; } get scrollingElement() { return this.documentElement; }
    get cookie() { return $.info('cookie') || ''; } set cookie(v) { $.cmd('cookie', String(v)); }
    get currentScript() { return $.script || null; } get implementation() { return { createHTMLDocument: () => ({ body: $.create('body'), createElement: t => $.create(t) }), hasFeature: () => true }; } get fonts() { return FONTS; }
    execCommand() { return false; } elementFromPoint(x, y) { return null; } getSelection() { return G.getSelection(); } evaluate() { return null; }
}
def(Document.prototype, parentMix);
$.protos(Element.prototype, Text.prototype, Document.prototype, DocumentFragment.prototype);
def(G, { Node, Element, Text, Document, DocumentFragment, DOMTokenList, CSSStyleDeclaration, NodeList: Array, HTMLCollection: Array, HTMLElement: Element, HTMLDocument: Document, Comment: Text, CharacterData: Text, ShadowRoot: class ShadowRoot {}, FontFace, FontFaceSet, NodeFilter, TreeWalker, NodeIterator });
const kind = (name, test) => {                               // усі елементи мають один прототип, тому instanceof перевіряє тег
    const C = class {}; Object.defineProperty(C, 'name', { value: name }); G[name] = C;
    Object.defineProperty(C, Symbol.hasInstance, { value: n => $.isNode(n) && $.type(n) === 1 && test($.tag(n), n) });
    Object.setPrototypeOf(C.prototype, Element.prototype);
};
for (const [c, ...t] of [['Input', 'input'], ['Button', 'button'], ['Select', 'select'], ['TextArea', 'textarea'], ['Form', 'form'], ['Anchor', 'a'], ['Image', 'img'], ['Div', 'div'], ['Span', 'span'], ['Paragraph', 'p'], ['Table', 'table'], ['Script', 'script'], ['Style', 'style'], ['Link', 'link'], ['Canvas', 'canvas'], ['Video', 'video'], ['Audio', 'audio'], ['Media', 'video', 'audio'], ['Iframe', 'iframe'], ['IFrame', 'iframe'], ['Template', 'template'], ['Body', 'body'], ['Label', 'label'], ['Option', 'option'], ['UList', 'ul'], ['LI', 'li'], ['Heading', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6'],
    ['Html', 'html'], ['Head', 'head'], ['Meta', 'meta'], ['Title', 'title'], ['Base', 'base'], ['OList', 'ol'], ['DList', 'dl'], ['BR', 'br'], ['HR', 'hr'], ['Pre', 'pre'], ['Quote', 'blockquote', 'q'], ['Picture', 'picture'], ['Source', 'source'], ['Track', 'track'], ['Slot', 'slot'], ['Dialog', 'dialog'], ['Details', 'details'], ['OptGroup', 'optgroup'], ['FieldSet', 'fieldset'], ['Legend', 'legend'],
    ['TableRow', 'tr'], ['TableCell', 'td', 'th'], ['TableSection', 'tbody', 'thead', 'tfoot'], ['TableCol', 'col', 'colgroup'], ['TableCaption', 'caption'], ['Object', 'object'], ['Embed', 'embed'], ['Param', 'param'], ['Map', 'map'], ['Area', 'area'], ['Progress', 'progress'], ['Meter', 'meter'], ['Output', 'output'], ['DataList', 'datalist'], ['Data', 'data'], ['Time', 'time'], ['Unknown'], ['Font', 'font'], ['Marquee', 'marquee']])
    kind('HTML' + c + 'Element', x => t.includes(x));
kind('SVGElement', (t, n) => isSvg(n)); kind('SVGGraphicsElement', (t, n) => isSvg(n)); kind('SVGGeometryElement', (t, n) => isSvg(n) && /^(path|rect|circle|ellipse|line|polygon|polyline)$/.test(t));
for (const [c, t] of [['SVG'], ['G'], ['Path'], ['Rect'], ['Circle'], ['Ellipse'], ['Line'], ['Polygon'], ['Polyline'], ['Text'], ['TSpan'], ['Use'], ['Image'], ['Defs'], ['Symbol'], ['Style'], ['Title'], ['Marker'], ['Mask'], ['Pattern'], ['Filter'], ['ClipPath'], ['LinearGradient'], ['RadialGradient'], ['Stop'], ['ForeignObject'], ['Animate'], ['A']]) kind('SVG' + c + 'Element', (x, n) => x === c.toLowerCase() && isSvg(n));
const document = $.root();
def(G, { document, window: G, self: G, top: G, parent: G, frames: G, opener: null, frameElement: null, name: '', closed: false, length: 0 });
G.Image = function (w, h) { const n = $.create('img'); if (w) n.width = w; if (h) n.height = h; return n; };
G.Option = function (t = '', v) { const n = $.create('option'); $.setText(n, t); if (v !== undefined) n.value = v; return n; };
G.Audio = function (s) { const n = $.create('audio'); if (s) n.src = s; return n; };

// ---------- події від користувача (викликає page.c) ----------
$.click = (n, x = 0, y = 0) => {                             // повна дія кліка; повертає true, якщо типову дію скасовано
    if (n.disabled) return true;
    const t = n.localName, ty = t === 'input' ? n.type : '', box = ty === 'checkbox' || ty === 'radio', was = box && n.checked, sy = G.scrollY;
    const o = { bubbles: true, cancelable: true, clientX: x, clientY: y - sy, pageX: x, pageY: y, screenX: x, screenY: y - sy, detail: 1, view: G };
    if (box) check(n, ty === 'radio' ? true : !was);         // прапорець міняється до обробників, а скасування повертає його
    const e = new MouseEvent('click', o);
    if (o.pageY) { const r = rect(n); e.offsetX = x - r.x; e.offsetY = y - r.y; }
    n.dispatchEvent(e);
    if (e.defaultPrevented) { if (box) $.setChecked(n, was); return true; }
    if (box && n.checked !== was) { n.dispatchEvent(new Event('input', { bubbles: true })); n.dispatchEvent(new Event('change', { bubbles: true })); }
    if (box) return true;
    const b = n.closest('a[href],button,input,label,summary,select');
    if (!b) return false;
    if (b.localName === 'label') { const c = b.control; if (c && c !== n && !$.contains(b, n.closest('input,button,select,textarea,a'))) { if (c.type === 'checkbox' || c.type === 'radio') $.click(c); else c.focus(); return true; } return false; }
    if (b.localName === 'summary') { const d = b.parentNode; if (d.localName === 'details') { d.open = !d.open; d.dispatchEvent(new Event('toggle')); } return true; }
    if (b.localName === 'select') { const k = b.options.length; if (k) { b.selectedIndex = (b.selectedIndex + 1) % k; b.dispatchEvent(new Event('input', { bubbles: true })); b.dispatchEvent(new Event('change', { bubbles: true })); } return true; }
    const bt = b.localName === 'button' ? html($.attr(b, 'type')) || 'submit' : b.localName === 'input' ? b.type : '';
    if (b.form && (bt === 'submit' || bt === 'image')) { $.submit(b.form, b); return true; }
    if (b.form && bt === 'reset') { b.form.reset(); return true; }
    if (b.localName === 'a') {
        const h = $.attr(b, 'href');
        if (!/^\s*javascript:/i.test(h)) $.cmd('nav', h);
        else try { eval(decodeURIComponent(h.replace(/^\s*javascript:/i, ''))); } catch (x) { fail(x); }
        return true;
    }
    return false;
};
$.submit = (f, by) => { const e = new SubmitEvent('submit', { bubbles: true, cancelable: true, submitter: by || null }); f.dispatchEvent(e); if (!e.defaultPrevented) $.cmd('submit', by && by.name ? by.name + '=' + by.value : '', f); };
const KC = { Enter: 13, Backspace: 8, Escape: 27, ArrowUp: 38, ArrowDown: 40, ArrowLeft: 37, ArrowRight: 39, Tab: 9, ' ': 32, PageUp: 33, PageDown: 34, Home: 36, End: 35, Delete: 46 };
$.dispatch = (n, type, arg, x, y) => {
    if (type === 'click') return $.click(n, x, y);
    if (type === 'keydown' || type === 'keyup' || type === 'keypress') { const kc = KC[arg] || arg.toUpperCase().charCodeAt(0) || 0, e = new KeyboardEvent(type, { bubbles: true, cancelable: true, key: arg, code: KC[arg] ? (arg === ' ' ? 'Space' : arg) : /^[a-z]$/i.test(arg) ? 'Key' + arg.toUpperCase() : /^\d$/.test(arg) ? 'Digit' + arg : '', keyCode: kc, which: kc }); (n || document.body).dispatchEvent(e); return e.defaultPrevented; }
    if (type === 'input') { n.dispatchEvent(new InputEvent('input', { bubbles: true, data: arg })); return false; }
    if (type === 'focus' || type === 'blur') { $.focused = type === 'focus' ? n : null; n.dispatchEvent(new FocusEvent(type)); n.dispatchEvent(new FocusEvent(type === 'focus' ? 'focusin' : 'focusout', { bubbles: true })); return false; }
    if (type === 'script') { $.script = n; return false; }
    if (type === 'load' && !n) { G.dispatchEvent(new Event('load')); const h = document.body && inline(document.body, 'load'); if (h) try { h.call(G, new Event('load')); } catch (e) { fail(e); } return false; }
    if (type === 'DOMContentLoaded') { document.dispatchEvent(new Event(type, { bubbles: true })); return false; }
    if (type === 'readystatechange') { document.dispatchEvent(new Event(type)); return false; }
    const M = /^(mouse|dbl|context|pointer)/.test(type), e = new (M ? MouseEvent : Event)(type, { bubbles: type !== 'load' && type !== 'error' && type !== 'mouseenter' && type !== 'mouseleave', cancelable: true, clientX: x, clientY: y - G.scrollY, pageX: x, pageY: y });
    (n || G).dispatchEvent(e);
    return e.defaultPrevented;
};

// ---------- адреси ----------
class URLSearchParams {
    constructor(q = '') { const l = []; if (typeof q === 'string') { for (const p of q.replace(/^\?/, '').split('&')) if (p) { const i = p.indexOf('='), d = s => { try { return decodeURIComponent(s.replace(/\+/g, ' ')); } catch (e) { return s; } }; l.push(i < 0 ? [d(p), ''] : [d(p.slice(0, i)), d(p.slice(i + 1))]); } } else if (isFn(q[I])) for (const [k, v] of q) l.push([String(k), String(v)]); else for (const k of Object.keys(q)) l.push([k, String(q[k])]); def(this, { [D]: l }); }
    get(k) { const e = this[D].find(x => x[0] === k); return e ? e[1] : null; } getAll(k) { return this[D].filter(x => x[0] === k).map(x => x[1]); } has(k) { return this[D].some(x => x[0] === k); }
    set(k, v) { const e = this[D].find(x => x[0] === k); if (e) { e[1] = String(v); this[D] = this[D].filter(x => x[0] !== k || x === e); } else this.append(k, v); this[ST] && this[ST](); } append(k, v) { this[D].push([String(k), String(v)]); this[ST] && this[ST](); } delete(k) { this[D] = this[D].filter(x => x[0] !== k); this[ST] && this[ST](); } sort() { this[D].sort((a, b) => a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0); }
    toString() { const e = s => encodeURIComponent(s).replace(/%20/g, '+'); return this[D].map(([k, v]) => e(k) + '=' + e(v)).join('&'); } forEach(f, t) { for (const [k, v] of this[D]) f.call(t, v, k, this); } entries() { return this[D][I](); } keys() { return this[D].map(x => x[0])[I](); } values() { return this[D].map(x => x[1])[I](); } [I]() { return this[D][I](); } get size() { return this[D].length; }
}
class URL {
    constructor(u, b) {
        u = String(u).trim();
        let m = /^([a-z][a-z0-9+.-]*):(?:\/\/(?:([^\/?#@]*)@)?([^\/?#:]*)(?::(\d*))?)?([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(u);
        if (!m) {
            if (b === undefined) throw new TypeError('Invalid URL');
            const B = new URL(b);
            if (u.startsWith('//')) u = B.protocol + u; else if (u.startsWith('/')) u = B.origin + u; else if (u.startsWith('?')) u = B.origin + B.pathname + u; else if (u.startsWith('#') || u === '') u = B.href.split('#')[0] + u; else u = B.origin + B.pathname.replace(/[^\/]*$/, '') + u;
            m = /^([a-z][a-z0-9+.-]*):(?:\/\/(?:([^\/?#@]*)@)?([^\/?#:]*)(?::(\d*))?)?([^?#]*)(\?[^#]*)?(#.*)?$/i.exec(u);
            if (!m) throw new TypeError('Invalid URL');
        }
        this.protocol = m[1].toLowerCase() + ':'; this.username = m[2] || ''; this.password = ''; this.hostname = (m[3] || '').toLowerCase(); this.port = m[4] && m[4] !== { 'http:': '80', 'https:': '443' }[this.protocol] ? m[4] : '';
        const web = /^(https?|ftp|file):$/.test(this.protocol), out = [];
        if (web) { for (const s of (m[5] || '/').split('/')) if (s === '..') { if (out.length > 1) out.pop(); } else if (s !== '.') out.push(s); if (/\/\.{1,2}$/.test(m[5] || '')) out.push(''); }
        this.pathname = web ? out.join('/') || '/' : m[5]; this.search = m[6] === '?' ? '' : m[6] || ''; this.hash = m[7] === '#' ? '' : m[7] || '';
        const p = new URLSearchParams(this.search); def(p, { [ST]: () => { const s = p.toString(); this.search = s ? '?' + s : ''; } }); def(this, { searchParams: p });
    }
    get host() { return this.hostname + (this.port ? ':' + this.port : ''); } get origin() { return /^(https?|ftp):$/.test(this.protocol) ? this.protocol + '//' + this.host : 'null'; }
    get href() { return this.protocol + (/^(https?|ftp|file):$/.test(this.protocol) ? '//' + this.host : '') + this.pathname + this.search + this.hash; } set href(v) { Object.assign(this, new URL(v)); }
    toString() { return this.href; } toJSON() { return this.href; } static canParse(u, b) { try { new URL(u, b); return true; } catch (e) { return false; } } static createObjectURL() { return 'about:blank'; } static revokeObjectURL() {}
}
def(G, { URL, URLSearchParams });
const cur = () => { try { return new URL($.info('url')); } catch (e) { return new URL('about:blank'); } };
const location = { assign(u) { $.cmd('nav', String(u)); }, replace(u) { $.cmd('nav', String(u)); }, reload() { $.cmd('reload'); }, toString() { return this.href; }, get ancestorOrigins() { return []; } };
for (const k of ['href', 'protocol', 'host', 'hostname', 'port', 'pathname', 'search', 'hash', 'origin']) Object.defineProperty(location, k, { get: () => cur()[k], set(v) { if (k === 'href') $.cmd('nav', String(v)); else if (k === 'hash') $.cmd('nav', '#' + String(v).replace(/^#/, '')); else { const u = cur(); u[k] = v; $.cmd('nav', u.href); } }, enumerable: true });
Object.defineProperty(G, 'location', { get: () => location, set: v => { $.cmd('nav', String(v)); }, configurable: true });
G.history = { length: 1, state: null, scrollRestoration: 'auto', back() { $.cmd('back'); }, forward() {}, go(n) { if (n < 0) $.cmd('back'); else if (!n) $.cmd('reload'); }, pushState(s, t, u) { this.state = s; if (u) $.cmd('url', absUrl(String(u))); }, replaceState(s, t, u) { this.state = s; if (u) $.cmd('url', absUrl(String(u))); } };

// ---------- сховище, вікно, браузер ----------
const store = () => { const m = new Map(), o = {}; return def(o, { getItem: k => m.has(String(k)) ? m.get(String(k)) : null, setItem(k, v) { m.set(String(k), String(v)); }, removeItem(k) { m.delete(String(k)); }, clear() { m.clear(); }, key: i => [...m.keys()][i] || null, get length() { return m.size; } }); };
G.localStorage = store(); G.sessionStorage = store();
G.navigator = { userAgent: 'Mozilla/5.0 (FreedomOS; x86_64) FreedomOS/1.5', appName: 'Netscape', appVersion: '5.0', product: 'Gecko', platform: 'FreedomOS', vendor: '', language: 'uk', languages: ['uk', 'en'], onLine: true, cookieEnabled: false, hardwareConcurrency: 1, maxTouchPoints: 0, doNotTrack: '1', plugins: [], mimeTypes: [], javaEnabled: () => false, sendBeacon: () => true, clipboard: { writeText: () => Promise.reject(new Error('NotAllowedError')), readText: () => Promise.reject(new Error('NotAllowedError')) }, permissions: { query: () => Promise.resolve({ state: 'denied', addEventListener() {} }) } };
const view = i => () => ($.cmd('view') || [800, 600, 0, 0])[i];
for (const [k, i] of [['innerWidth', 0], ['innerHeight', 1], ['outerWidth', 0], ['outerHeight', 1], ['scrollY', 2], ['pageYOffset', 2]]) Object.defineProperty(G, k, { get: view(i), configurable: true });
def(G, { scrollX: 0, pageXOffset: 0, screenX: 0, screenY: 0, devicePixelRatio: 1 });
G.screen = { get width() { return Math.max(1024, G.innerWidth); }, get height() { return Math.max(768, G.innerHeight); }, get availWidth() { return this.width; }, get availHeight() { return this.height; }, availLeft: 0, availTop: 0, colorDepth: 24, pixelDepth: 24, orientation: { type: 'landscape-primary', angle: 0 } };
G.scrollTo = G.scroll = (x, y) => { if (isObj(x)) y = x.top; if (y !== undefined) $.cmd('scroll', String(Math.max(0, Math.round(y)))); }; G.scrollBy = (x, y) => G.scrollTo(0, G.scrollY + (isObj(x) ? x.top || 0 : y));
G.alert = (m = '') => { $.cmd('alert', String(m)); }; G.confirm = m => { $.cmd('alert', String(m)); return true; }; G.prompt = (m, d = null) => { $.cmd('alert', String(m)); return d; };
G.open = u => { if (u) $.cmd('nav', String(u)); return null; }; G.close = G.print = G.stop = G.focus = G.blur = G.postMessage = G.moveTo = G.resizeTo = () => {};
G.getSelection = () => ({ rangeCount: 0, isCollapsed: true, toString: () => '', removeAllRanges() {}, addRange() {}, getRangeAt: () => null });
class ComputedStyle {                                         // властивості - геттери на прототипі: сторінки викликають getComputedStyle тисячами
    constructor(n) { def(this, { [D]: n }); }
    getPropertyValue(k) { const n = this[D]; k = String(k); if (!k.startsWith('--')) k = kebab(k); return $.computed(n, k) || (n.hasAttribute('style') ? n.style.getPropertyValue(k) : '') || (k === 'width' || k === 'height' ? rect(n)[k] + 'px' : k === 'opacity' ? '1' : ''); }
    getPropertyPriority() { return ''; } setProperty() {} removeProperty() { return ''; } get length() { return PROPS.length; } item(i) { return PROPS[i] || ''; } get cssText() { return ''; } get cssFloat() { return this.getPropertyValue('float'); }
}
for (const p of PROPS) for (const k of new Set([p, camel(p)])) Object.defineProperty(ComputedStyle.prototype, k, { get() { return this.getPropertyValue(p); }, enumerable: k === camel(p), configurable: true });
G.getComputedStyle = n => new ComputedStyle(n);
G.matchMedia = q => ({ media: q, matches: !!$.cmd('media', String(q)), onchange: null, addListener() {}, removeListener() {}, addEventListener() {}, removeEventListener() {} });
class Observer { constructor(f) { def(this, { [D]: f }); } observe() {} unobserve() {} disconnect() {} takeRecords() { return []; } }
G.MutationObserver = class MutationObserver extends Observer {}; G.PerformanceObserver = class PerformanceObserver extends Observer {}; G.ReportingObserver = class ReportingObserver extends Observer {};
G.ResizeObserver = class ResizeObserver extends Observer { observe(n) { setTimeout(() => this[D]([{ target: n, contentRect: rect(n) }], this), 0); } };
G.IntersectionObserver = class IntersectionObserver extends Observer { observe(n) { setTimeout(() => this[D]([{ target: n, isIntersecting: true, intersectionRatio: 1, boundingClientRect: rect(n), time: $.ms() }], this), 0); } };      // усе одразу "видно": ледачі картинки мають завантажитись
G.performance = { now: () => $.ms(), timeOrigin: $.now() - $.ms(), mark() {}, measure() {}, clearMarks() {}, clearMeasures() {}, getEntriesByType: () => [], getEntriesByName: () => [], getEntries: () => [], timing: { navigationStart: $.now() } };
// style.sheet: правила, додані скриптом (styled-components, emotion), переписуємо в текст елемента <style> одним разом наприкінці задачі
const splitRules = t => { const r = []; let d = 0, at = 0, q = ''; t = t.replace(/\/\*[^]*?\*\//g, ''); for (let i = 0; i < t.length; i++) { const c = t[i]; if (q) { if (c === '\\') i++; else if (c === q) q = ''; } else if (c === '"' || c === "'") q = c; else if (c === '{') d++; else if ((c === '}' && --d <= 0) || (c === ';' && !d)) { const s = t.slice(at, i + 1).trim(); if (s) r.push(s); at = i + 1; d = 0; } } return r; };
class CSSStyleSheet {
    constructor(k, n) { const own = k === D ? n : null; def(this, { [D]: { r: (own ? splitRules($.text(own)) : []).map(rule), n: own, wait: false } }); this.ownerNode = own; this.disabled = false; this.type = 'text/css'; this.href = null; this.title = null; this.media = { mediaText: '', length: 0 }; }
    get cssRules() { return listOf(this[D].r); } get rules() { return this.cssRules; }
    insertRule(t, i = 0) { const m = this[D]; if (i > m.r.length) throw new DOMException('The index is not in the allowed range', 'IndexSizeError'); m.r.splice(i, 0, rule(String(t))); touch(m); return i; } deleteRule(i) { this[D].r.splice(i, 1); touch(this[D]); }
    addRule(s, t, i) { this.insertRule(s + '{' + t + '}', i === undefined ? this[D].r.length : i); return -1; } removeRule(i = 0) { this.deleteRule(i); } replaceSync(t) { this[D].r = splitRules(String(t)).map(rule); touch(this[D]); } replace(t) { this.replaceSync(t); return Promise.resolve(this); }
}
const rule = t => ({ cssText: t, type: t[0] === '@' ? (/^@media/.test(t) ? 4 : /^@keyframes/.test(t) ? 7 : /^@font-face/.test(t) ? 5 : 3) : 1, selectorText: t.slice(0, Math.max(0, t.indexOf('{'))).trim(), style: { cssText: t.slice(t.indexOf('{') + 1, -1).trim() } });
const touch = m => { if (m.n && !m.wait) { m.wait = true; later.push(() => { m.wait = false; $.setText(m.n, m.r.map(x => x.cssText).join('\n')); }); } };
G.CSSStyleSheet = CSSStyleSheet;
G.CSS = { supports: () => true, escape: s => String(s).replace(/[^\w-]/g, c => '\\' + c) };
def(G, { ' import': () => Promise.reject(new TypeError('Modules are not supported')) });
G.customElements = { define() {}, get() {}, whenDefined: () => new Promise(() => {}), upgrade() {} };
G.DOMParser = class DOMParser { parseFromString(s) { const f = $.frag(s, 'body'), b = $.create('body'); $.insert(b, f); return { body: b, documentElement: b, querySelector: q => b.querySelector(q), querySelectorAll: q => b.querySelectorAll(q), getElementById: i => b.querySelector('#' + i), getElementsByTagName: t => b.getElementsByTagName(t) }; } };
G.XMLSerializer = class XMLSerializer { serializeToString(n) { return $.outer(n); } };
class FormData { constructor(f) { const l = []; if (f) for (const e of f.elements) { const t = e.type; if (!e.name || e.disabled || t === 'submit' || t === 'button' || t === 'reset' || e.localName === 'button' || ((t === 'checkbox' || t === 'radio') && !e.checked)) continue; l.push([e.name, e.value]); } def(this, { [D]: l }); } }
for (const k of ['get', 'getAll', 'has', 'set', 'append', 'delete', 'forEach', 'entries', 'keys', 'values', I]) FormData.prototype[k] = URLSearchParams.prototype[k];
G.FormData = FormData; G.Blob = class Blob { constructor(p = [], o = {}) { this[D] = p.join(''); this.size = this[D].length; this.type = o.type || ''; } text() { return Promise.resolve(this[D]); } }; G.File = class File extends G.Blob {}; G.FileReader = class FileReader extends EventTarget {};
G.Worker = G.SharedWorker = G.WebSocket = G.EventSource = G.BroadcastChannel = function () { throw new Error('Not supported'); }; G.MessageChannel = function () { const a = new EventTarget(), b = new EventTarget(), link = (x, y) => { x.postMessage = d => { setTimeout(() => { const e = new MessageEvent('message', { data: d }); if (isFn(y.onmessage)) y.onmessage(e); y.dispatchEvent(e); }, 0); }; x.start = x.close = () => {}; }; link(a, b); link(b, a); this.port1 = a; this.port2 = b; };
def(G, { onload: null, onerror: null, onresize: null, onscroll: null, onpopstate: null, onhashchange: null, onbeforeunload: null, onunload: null, onmessage: null, onunhandledrejection: null, event: undefined, isSecureContext: true, get origin() { return G.location.origin; } });
G.reportError = fail; G.find = () => false;
G.visualViewport = Object.assign(new EventTarget(), { scale: 1, offsetLeft: 0, offsetTop: 0, pageLeft: 0 }); for (const [k, i] of [['width', 0], ['height', 1], ['pageTop', 2]]) Object.defineProperty(G.visualViewport, k, { get: view(i), enumerable: true });
// Класи, про які питають через typeof, instanceof або prototype; справжні об'єкти отримують ці прототипи
for (const [n, o] of [['History', G.history], ['Location', G.location], ['Navigator', G.navigator], ['Screen', G.screen], ['Performance', G.performance], ['Crypto', G.crypto], ['CustomElementRegistry', G.customElements], ['Storage', G.localStorage], ['Storage', G.sessionStorage]]) {
    if (!G[n]) { const C = class {}; Object.defineProperty(C, 'name', { value: n }); G[n] = C; }
    if (Object.getPrototypeOf(o) === Object.prototype) Object.setPrototypeOf(o, G[n].prototype);
}
G.Window = class Window {}; Object.defineProperty(G.Window, Symbol.hasInstance, { value: x => x === G });
class DOMRectReadOnly { constructor(x = 0, y = 0, w = 0, h = 0) { Object.assign(this, { x, y, width: w, height: h }); } get left() { return Math.min(this.x, this.x + this.width); } get top() { return Math.min(this.y, this.y + this.height); } get right() { return Math.max(this.x, this.x + this.width); } get bottom() { return Math.max(this.y, this.y + this.height); }
    toJSON() { return { x: this.x, y: this.y, width: this.width, height: this.height }; } static fromRect(r = {}) { return new this(r.x, r.y, r.width, r.height); } }
class DOMPoint { constructor(x = 0, y = 0, z = 0, w = 1) { Object.assign(this, { x, y, z, w }); } static fromPoint(p = {}) { return new DOMPoint(p.x, p.y, p.z, p.w); } }
def(G, { DOMRectReadOnly, DOMRect: class DOMRect extends DOMRectReadOnly {}, DOMPoint, DOMPointReadOnly: DOMPoint, HTMLFormControlsCollection: Array, HTMLOptionsCollection: Array, FileList: Array, StyleSheetList: Array, CSSRuleList: Array });
for (const n of ['Attr', 'NamedNodeMap', 'DOMStringMap', 'DocumentType', 'CDATASection', 'ProcessingInstruction', 'Range', 'Selection', 'StyleSheet', 'CSSRule', 'CSSStyleRule', 'MediaQueryList', 'MutationRecord', 'IntersectionObserverEntry', 'PerformanceEntry', 'MessagePort', 'SVGAnimatedString', 'XMLHttpRequestUpload', 'XMLHttpRequestEventTarget', 'EvalError']) if (!G[n]) { const C = class {}; Object.defineProperty(C, 'name', { value: n }); G[n] = C; }
if (!G.AggregateError) G.AggregateError = class AggregateError extends Error { constructor(e, m) { super(m); this.name = 'AggregateError'; this.errors = [...e]; } };

// ---------- мережа: GET - куди дозволяє сервер (той самий сайт або CORS), POST - лише на свій сайт ----------
const waiting = new Map(); let rid = 0;
const request = (u, cb, body, type) => { const id = ++rid; waiting.set(id, cb); $.cmd('fetch', id + ' ' + absUrl(String(u)) + (body === undefined ? '' : '\n' + type + '\n' + body)); return id; };
const encode = (b, h) => {                                    // тіло запиту -> [текст, тип]
    const t = h && h.get('content-type');
    if (b === null || b === undefined) return ['', t || 'text/plain'];
    if (b instanceof FormData) return [String(new URLSearchParams([...b])), 'application/x-www-form-urlencoded'];
    if (b instanceof URLSearchParams) return [String(b), t || 'application/x-www-form-urlencoded'];
    return [String(b), t || 'text/plain;charset=UTF-8'];
};
$.reply = (id, st, body, url) => { const f = waiting.get(id); waiting.delete(id); if (f) f(st, body, url); };
class Headers { constructor(h = {}) { def(this, { [D]: new Map((isFn(h[I]) ? [...h] : Object.entries(h)).map(([k, v]) => [k.toLowerCase(), String(v)])) }); } get(k) { const v = this[D].get(k.toLowerCase()); return v === undefined ? null : v; } set(k, v) { this[D].set(k.toLowerCase(), String(v)); } append(k, v) { this.set(k, v); } has(k) { return this[D].has(k.toLowerCase()); } delete(k) { this[D].delete(k.toLowerCase()); } forEach(f) { this[D].forEach(f); } [I]() { return this[D][I](); } }
class Response { constructor(b = '', o = {}) { this.status = o.status === undefined ? 200 : o.status; this.ok = this.status >= 200 && this.status < 300; this.statusText = o.statusText || ''; this.url = o.url || ''; this.headers = new Headers(o.headers); this.redirected = false; this.type = 'basic'; this.bodyUsed = false; def(this, { [D]: String(b) }); } text() { this.bodyUsed = true; return Promise.resolve(this[D]); } json() { return this.text().then(JSON.parse); } arrayBuffer() { return this.text().then(t => Object.assign(new ArrayBuffer(0), new Uint8Array(utf8(t)))); } blob() { return this.text().then(t => new Blob([t])); } clone() { return new Response(this[D], this); } }
class Request { constructor(u, o = {}) { this.url = absUrl(isObj(u) ? u.url || String(u) : u); this.method = (o.method || 'GET').toUpperCase(); this.headers = new Headers(o.headers); this.body = o.body; } }
def(G, { Headers, Response, Request });
G.fetch = (u, o = {}) => new Promise((r, j) => { const q = new Request(u, o); const get = q.method === 'GET' || q.method === 'HEAD'; if (!get && q.method !== 'POST') return j(new TypeError('Method is not supported')); request(q.url, (st, b, url) => st > 0 ? r(new Response(b, { status: st, url })) : j(new TypeError('Failed to fetch')), ...(get ? [] : encode(q.body, q.headers))); });
G.XMLHttpRequest = class XMLHttpRequest extends EventTarget {
    constructor() { super(); this.readyState = 0; this.status = 0; this.statusText = ''; this.responseText = ''; this.response = ''; this.responseURL = ''; this.responseType = ''; this.upload = new EventTarget(); this.withCredentials = false; }
    open(m, u) { def(this, { [D]: [String(m).toUpperCase(), u, new Headers()] }); this.readyState = 1; ev(this, 'readystatechange'); } setRequestHeader(k, v) { this[D][2].set(k, v); } getResponseHeader() { return null; } getAllResponseHeaders() { return ''; } overrideMimeType() {} abort() { this[ST] = true; }
    send(body) {
        const [m, u, h] = this[D], end = (st, b, url) => { if (this[ST]) return; this.status = Math.max(st, 0); this.statusText = st === 200 ? 'OK' : ''; this.responseText = b; this.responseURL = url; this.readyState = 4; try { this.response = this.responseType === 'json' ? JSON.parse(b) : b; } catch (e) { this.response = null; } ev(this, 'readystatechange'); ev(this, st > 0 ? 'load' : 'error'); ev(this, 'loadend'); };
        if (m !== 'GET' && m !== 'POST') setTimeout(() => end(0, '', ''), 0); else request(u, end, ...(m === 'POST' ? encode(body, h) : []));
    }
};
const ev = (o, t) => o.dispatchEvent(new Event(t));
return undefined;
})
