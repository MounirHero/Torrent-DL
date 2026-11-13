# for a document and a list of selectors: the reference's querySelectorAll results (element indices) or "invalid"
import sys, json, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
doc = open(sys.argv[1], encoding='utf-8').read(); sels = [l for l in open(sys.argv[2], encoding='utf-8').read().split('\n') if l != '']
JS = "(() => { const all = Array.from(document.getElementsByTagName('*')); const S = %s; const o = {};" \
     " for (const s of S) { try { o[s] = Array.from(document.querySelectorAll(s)).map(e => all.indexOf(e)); } catch (e) { o[s] = 'invalid'; } }" \
     " o['__count'] = all.length; o['__mode'] = document.compatMode; return JSON.stringify(o); })()" % json.dumps(sels)
win = Gtk.OffscreenWindow(); view = WebKit2.WebView(); win.add(view); win.show_all(); res = {}
def done(v, r, _):
    try: res['out'] = json.loads(v.evaluate_javascript_finish(r).to_string())
    except Exception as e: res['err'] = str(e)
    Gtk.main_quit()
view.connect('load-changed', lambda v, ev: ev == WebKit2.LoadEvent.FINISHED and GLib.timeout_add(200, lambda: (v.evaluate_javascript(JS, -1, None, None, None, done, None), False)[1]))
GLib.timeout_add(20000, lambda: (res.setdefault('err', 'timeout'), Gtk.main_quit())[1] and False)
view.load_html(doc, 'http://localhost/')
Gtk.main()
print(json.dumps(res.get('out', res)))
