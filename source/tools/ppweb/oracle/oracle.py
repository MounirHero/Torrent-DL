#!/usr/bin/env python3
# ppweb layout oracle (host only, never shipped): renders a page with WebKitGTK at a fixed viewport and prints the
# border box of every element as JSON, keyed by a stable DOM path ("html>body>div[2]>p[1]"). The layout engine is
# measured against this: a component is done when its boxes match the reference.
import sys, json, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib

W, H = 1280, 800
JS = r"""
(() => {
  const out = {};
  const path = (el) => { const parts = []; for (let e = el; e && e.nodeType === 1; e = e.parentElement) {
      let i = 1, s = e; while ((s = s.previousElementSibling)) if (s.tagName === e.tagName) i++;
      parts.unshift(e.tagName.toLowerCase() + (i > 1 ? '[' + i + ']' : '')); } return parts.join('>'); };
  for (const el of document.querySelectorAll('*')) {
    if (['HEAD','SCRIPT','STYLE','META','LINK','TITLE','NOSCRIPT','TEMPLATE'].includes(el.tagName)) continue;
    const cs = getComputedStyle(el); if (cs.display === 'none') continue;
    const r = el.getBoundingClientRect();
    out[path(el)] = [Math.round(r.left + scrollX), Math.round(r.top + scrollY), Math.round(r.width), Math.round(r.height)];
  }
  return JSON.stringify(out);
})()
"""
def main():
    html_path = sys.argv[1]
    html = open(html_path, encoding='utf-8', errors='replace').read()
    win = Gtk.OffscreenWindow(); win.set_default_size(W, H)
    view = WebKit2.WebView(); view.set_size_request(W, H)
    s = view.get_settings(); s.set_enable_javascript(True)
    win.add(view); win.show_all()
    result = {}
    def done(v, res, _):
        try:
            val = v.evaluate_javascript_finish(res)
            result['boxes'] = json.loads(val.to_string())
        except Exception as e:
            result['error'] = str(e)
        Gtk.main_quit()
    def loaded(v, ev):
        if ev == WebKit2.LoadEvent.FINISHED:
            GLib.timeout_add(300, lambda: (v.evaluate_javascript(JS, -1, None, None, None, done, None), False)[1])
    view.connect('load-changed', loaded)
    GLib.timeout_add(20000, lambda: (result.setdefault('error', 'timeout'), Gtk.main_quit())[1] and False)
    view.load_html(html, sys.argv[2] if len(sys.argv) > 2 else 'http://localhost/')
    Gtk.main()
    print(json.dumps(result))
main()
