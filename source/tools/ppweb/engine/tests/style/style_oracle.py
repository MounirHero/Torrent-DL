import sys, json, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
doc=open(sys.argv[1]).read(); props=[l for l in open(sys.argv[2]).read().split('\n') if l]
JS=("(() => { const root=document.getElementById('__t'); const els=[root, ...root.querySelectorAll('*')]; const P=%s; const o=[];"
    " for (const e of els) { const cs=getComputedStyle(e); const r={}; for (const p of P) r[p]=cs.getPropertyValue(p).trim(); o.push(r); }"
    " return JSON.stringify(o); })()") % json.dumps(props)
win=Gtk.OffscreenWindow(); win.set_default_size(1280,720); v=WebKit2.WebView(); v.set_size_request(1280,720); win.add(v); win.show_all(); res={}
def done(w,r,_): res['o']=json.loads(w.evaluate_javascript_finish(r).to_string()); Gtk.main_quit()
v.connect('load-changed', lambda w,e: e==WebKit2.LoadEvent.FINISHED and GLib.timeout_add(200, lambda:(w.evaluate_javascript(JS,-1,None,None,None,done,None),False)[1]))
v.load_html(doc.replace('<div id="__t">','<div id="__t" style="display:none">'),'http://localhost/'); Gtk.main()
print(json.dumps(res['o']))
