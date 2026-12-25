// The launcher's language. The pages are written in English; for another language this file swaps
// the text on screen, using a catalog keyed by the English (lang/*.js). A MutationObserver covers
// text the scripts write later and messages from the Rust side, before they are painted. Text with
// no translation stays in English.
//
// i18n.set(code) switches the page at once. t(text) translates a string that never reaches the
// page: a system dialog's, say.
//
// Catalog keys may hold placeholders: {0} is any text, {0#} a number or size. In the translation
// {0*} puts the value in translated. Sentences and parts joined with " · " are looked up one by one
// when the whole is not in the catalog.
(() => {
  const NAMES = { en: "English", ja: "日本語" };
  const ATTRS = ["title", "placeholder", "aria-label", "data-caption"]; // data-caption: text drawn by CSS
  // what players and addon authors wrote, and an account provider's own window
  const SKIP = "[translate=no], script, style, .addon-desc, .wz-path, #acct-label, #portrait-acct, #wallpaper-acct, #xi-provider-root";
  const catalogs = {};
  const texts = new WeakMap(); // text node -> { src, out }
  const attrs = new WeakMap(); // element -> { attribute: { src, out } }
  let lang = "en";
  let exact = null; // the current catalog, or null for English
  let patterns = [];
  let cache = new Map();

  const escape = (s) => s.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  const VALUE = /\{(\d)([#*]?)\}/g;
  function compile(key, out) {
    const order = [];
    let re = "", at = 0, literal = 0;
    for (const m of key.matchAll(VALUE)) {
      const text = key.slice(at, m.index);
      literal += text.length;
      re += escape(text) + (m[2] === "#" ? "(\\d[\\d.,]*(?: ?[KMGT]B)?|\\?)" : "([\\s\\S]+?)");
      order.push(m[1]);
      at = m.index + m[0].length;
    }
    return { re: new RegExp(`^${re}${escape(key.slice(at))}$`), order, out, literal: literal + key.length - at };
  }

  const known = (s) => (Object.hasOwn(exact, s) ? exact[s] : undefined);
  function matched(s) {
    for (const p of patterns) {
      const m = p.re.exec(s);
      if (m) return p.out.replace(VALUE, (_, n, mode) => {
        const v = m[p.order.indexOf(n) + 1];
        return mode === "*" ? (find(v) ?? v) : v;
      });
    }
  }
  // Each sentence, or the longest run of them the catalog has; undefined unless all are known.
  function sentences(s) {
    const parts = s.split(/(?<=[.?!…])\s+/);
    if (parts.length < 2 || parts.length > 12) return;
    let out = "";
    for (let i = 0; i < parts.length; ) {
      let hit, j = parts.length;
      for (; j > i && hit === undefined; j--) {
        const run = parts.slice(i, j).join(" ");
        hit = known(run) ?? (j === i + 1 ? matched(run) : undefined);
      }
      if (hit === undefined) return;
      out += hit;
      i = j + 1;
    }
    return out;
  }
  function find(s) {
    if (cache.has(s)) return cache.get(s);
    let out = known(s.replace(/\s+/g, " "));
    if (out === undefined && s.includes(" · ")) {
      const parts = s.split(" · ");
      const done = parts.map((p) => find(p.trim()));
      if (done.some((p) => p !== undefined)) out = parts.map((p, i) => done[i] ?? p).join(" · ");
    }
    out ??= sentences(s) ?? matched(s);
    if (cache.size > 4000) cache = new Map();
    cache.set(s, out);
    return out;
  }
  function t(text) {
    if (!exact) return text;
    const s = String(text ?? "");
    const core = s.trim();
    if (!core) return text;
    const out = find(core);
    if (out === undefined) return text;
    const at = s.indexOf(core);
    return s.slice(0, at) + out + s.slice(at + core.length);
  }

  // Our own writes come back to the observer: a value equal to `out` is one of them.
  function swap(rec, now, write) {
    if (rec && rec.out === now) return rec;
    const out = t(now);
    if (out === now) return null;
    write(out);
    return { src: now, out };
  }
  function doText(node) {
    if (node.parentElement?.closest(SKIP)) return;
    const rec = swap(texts.get(node), node.data, (v) => (node.data = v));
    rec ? texts.set(node, rec) : texts.delete(node);
  }
  function doAttr(el, name) {
    if (el.closest("[translate=no]")) return;
    const now = el.getAttribute(name);
    const recs = attrs.get(el) ?? {};
    const rec = now ? swap(recs[name], now, (v) => el.setAttribute(name, v)) : null;
    rec ? (recs[name] = rec) : delete recs[name];
    attrs.set(el, recs);
  }
  function each(root, onText, onAttr) {
    if (root.nodeType === Node.TEXT_NODE) return onText(root);
    if (root.nodeType !== Node.ELEMENT_NODE) return;
    const walk = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
    for (let n = walk.nextNode(); n; n = walk.nextNode()) onText(n);
    const sel = ATTRS.map((a) => `[${a}]`).join();
    for (const el of [root, ...root.querySelectorAll(sel)]) for (const a of ATTRS) if (el.hasAttribute(a)) onAttr(el, a);
  }
  const observer = new MutationObserver((changes) => {
    for (const c of changes) {
      if (c.type === "characterData") doText(c.target);
      else if (c.type === "attributes") doAttr(c.target, c.attributeName);
      else for (const n of c.addedNodes) each(n, doText, doAttr);
    }
  });

  function restore() {
    each(document.body, (n) => {
      const r = texts.get(n);
      if (r && r.out === n.data) n.data = r.src;
      texts.delete(n);
    }, (el, a) => {
      const r = attrs.get(el)?.[a];
      if (r && r.out === el.getAttribute(a)) el.setAttribute(a, r.src);
      if (r) delete attrs.get(el)[a];
    });
  }

  function set(code) {
    const next = catalogs[code] ? code : "en";
    if (next === lang) return;
    observer.disconnect();
    if (exact) restore();
    lang = next;
    document.documentElement.lang = lang;
    cache = new Map();
    exact = catalogs[lang] ?? null;
    if (!exact) return;
    patterns = Object.entries(exact).filter(([k]) => k.search(VALUE) >= 0).map(([k, v]) => compile(k, v)).sort((a, b) => b.literal - a.literal);
    each(document.body, doText, doAttr);
    observer.observe(document.body, { subtree: true, childList: true, characterData: true, attributes: true, attributeFilter: ATTRS });
  }

  window.t = t;
  window.i18n = {
    t, set, NAMES,
    add: (code, catalog) => (catalogs[code] = catalog),
    get lang() { return lang; },
    // for toLocaleTimeString and the like: English keeps the system's own format
    get locale() { return lang === "en" ? [] : lang; },
  };
})();
