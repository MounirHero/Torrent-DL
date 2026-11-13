// b52: <template> as the HTML spec has it (ppweb build step on linkedom): the content fragment is the only holder of
// the template's nodes (moved there, not copied; template.childNodes stays empty), innerHTML reads / writes the content,
// and a deep clone clones the content. Polymer parses and edits template.content, then stamps clones of it.
const fs = require('fs');
const f = process.argv[2];
let s = fs.readFileSync(f, 'utf8');
if (s.includes('PP_TEMPLATE')) process.exit(0);
const old = /  get content\(\) \{[\s\S]*?\n  \}\n\}/;
if (!old.test(s)) { console.error('template-element.js: unexpected shape'); process.exit(1); }
s = s.replace(old, `  // PP_TEMPLATE
  get content() {
    const c = this[CONTENT];
    if (this.hasChildNodes()) for (const node of Array.from(this.childNodes)) c.appendChild(node);
    return c;
  }
  get innerHTML() {
    let out = ''; for (const n of Array.from(this.content.childNodes)) out += n.nodeType === 1 ? n.outerHTML : n.nodeType === 3 ? escapeText(n.data) : n.nodeType === 8 ? '<!--' + n.data + '-->' : '';
    return out;
  }
  set innerHTML(html) {
    const c = this.content;
    while (c.firstChild) c.removeChild(c.firstChild);
    const tmp = (c.ownerDocument || this.ownerDocument).createElement('div');
    tmp.__ppRawInnerHTML = true;   // the plain parse (the runtime's innerHTML hook would come back here: endless)
    tmp.innerHTML = html;
    while (tmp.firstChild) c.appendChild(tmp.firstChild);
    // nested templates hold their nodes in their own content at once (as the HTML parser does)
    const settle = (root) => { for (const t of Array.from(root.querySelectorAll('template'))) settle(t.content); };
    settle(c);
  }
  cloneNode(deep = false) {
    const t = this.ownerDocument.createElement('template');   // (importNode moves the clone to its document)
    for (const a of Array.from(this.attributes)) t.setAttribute(a.name, a.value);
    if (deep) { const c = t.content; for (const n of Array.from(this.content.childNodes)) c.appendChild(n.cloneNode(true)); }
    return t;
  }
}`);
s = s.replace("import {HTMLElement} from './element.js';", "import {HTMLElement} from './element.js';\nconst escapeText = (t) => String(t).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');" +
  "\n// the template contents owner document (HTML spec): an inert document of the same kind, without custom element definitions;\n// an inert document is its own\nconst PP_INERT = Symbol('inert'), PP_IS_INERT = Symbol('isInert');\n" +
  "const inertDocument = (doc) => { if (!doc || doc[PP_IS_INERT]) return doc; if (!doc[PP_INERT]) { try { const d = new doc.constructor(); d[PP_IS_INERT] = true; doc[PP_INERT] = d; } catch (e) { return doc; } } return doc[PP_INERT]; };");
// the content fragment of a new template belongs to that inert document
s = s.replace("    const content = this.ownerDocument.createDocumentFragment();", "    const content = inertDocument(this.ownerDocument).createDocumentFragment();");
fs.writeFileSync(f, s);
console.log('template-element.js patched');
// a deep clone of any element copies the content of the templates in it (linkedom rebuilds elements from its node list)
const ef = process.argv[3];
if (ef) {
  let e = fs.readFileSync(ef, 'utf8');
  if (!e.includes('_ppClone0')) {
    const head = '  cloneNode(deep = false) {\n    const {ownerDocument, localName} = this;\n    const addNext';
    if (!e.includes(head)) { console.error('element.js: unexpected shape'); process.exit(1); }
    e = e.replace(head, `  cloneNode(deep = false) {
    const c = this._ppClone0(deep);
    if (deep && this.querySelectorAll) {
      const a = Array.from(this.querySelectorAll('template')), b = Array.from(c.querySelectorAll('template'));
      for (let i = 0; i < a.length && i < b.length; i++) {
        const from = a[i].content, to = b[i].content;
        if (from && to && !to.hasChildNodes()) for (const n of Array.from(from.childNodes)) to.appendChild(n.cloneNode(true));
      }
    }
    return c;
  }
  _ppClone0(deep = false) {
    const {ownerDocument, localName} = this;
    const addNext`);
    fs.writeFileSync(ef, e);
    console.log('element.js patched (template contents in deep clones)');
  }
}
