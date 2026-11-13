// ppweb: what QuickJS lacks and linkedom / pages expect
if (typeof globalThis.Intl === 'undefined') {
  globalThis.Intl = {
    NumberFormat: function (loc, o) { const max = (o && o.maximumFractionDigits != null) ? o.maximumFractionDigits : 3;
      return { format: (n) => { let s = Number(n).toFixed(max); if (s.indexOf('.') >= 0) s = s.replace(/0+$/, '').replace(/\.$/, ''); return s; } }; },
    DateTimeFormat: function () { return { format: (d) => new Date(d).toISOString(), resolvedOptions: () => ({ timeZone: 'UTC', locale: 'en-US' }) }; },
    Collator: function () { return { compare: (a, b) => (a < b ? -1 : a > b ? 1 : 0) }; },
    PluralRules: function () { return { select: (n) => (n === 1 ? 'one' : 'other') }; },
    RelativeTimeFormat: function () { return { format: (v, u) => v + ' ' + u }; },
    Segmenter: undefined,
    getCanonicalLocales: (l) => [].concat(l || []),
  };
}
// b52: every Intl constructor has supportedLocalesOf; instances resolvedOptions / formatToParts (YouTube's player asks)
for (const k of ['NumberFormat', 'DateTimeFormat', 'Collator', 'PluralRules', 'RelativeTimeFormat', 'ListFormat', 'DisplayNames']) {
  const C = globalThis.Intl[k];
  if (typeof C === 'function' && typeof C.supportedLocalesOf !== 'function') C.supportedLocalesOf = (l) => [].concat(l || []).map(String);
}
if (!globalThis.Intl.ListFormat) globalThis.Intl.ListFormat = function () { return { format: (l) => Array.from(l).join(', '), formatToParts: (l) => Array.from(l).map(v => ({ type: 'element', value: String(v) })) }; };
if (!globalThis.Intl.DisplayNames) globalThis.Intl.DisplayNames = function () { return { of: (c) => String(c) }; };
if (!globalThis.Intl.Locale) globalThis.Intl.Locale = function (t) { const s = String(t || 'en-US'); const [language, region] = s.split(/[-_]/); return { language, region, baseName: s, toString: () => s, maximize() { return this; }, minimize() { return this; } }; };
{ const NF = globalThis.Intl.NumberFormat; if (NF && !NF.__pp) { const W = function (loc, o) { const f = NF(loc, o); f.resolvedOptions = () => Object.assign({ locale: 'en-US', numberingSystem: 'latn', style: 'decimal' }, o || {}); f.formatToParts = (n) => [{ type: 'integer', value: f.format(n) }]; return f; };
  W.supportedLocalesOf = NF.supportedLocalesOf; W.__pp = true; globalThis.Intl.NumberFormat = W; } }
if (false) {
}
