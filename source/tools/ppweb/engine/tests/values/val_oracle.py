import sys, json, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
ex=[l for l in open(sys.argv[1]).read().split('\n') if l]
JS=("(() => { const d=document.getElementById('t'); const o={};"
    " for (const e of %s) { d.style.width=''; d.style.width=e; o[e] = d.style.width === '' ? 'invalid' : getComputedStyle(d).width; }"
    " return JSON.stringify(o); })()") % json.dumps(ex)
win=Gtk.OffscreenWindow(); win.set_default_size(1280,720); v=WebKit2.WebView(); v.set_size_request(1280,720); win.add(v); win.show_all(); res={}
def done(w,r,_): res['o']=json.loads(w.evaluate_javascript_finish(r).to_string()); Gtk.main_quit()
v.connect('load-changed', lambda w,e: e==WebKit2.LoadEvent.FINISHED and GLib.timeout_add(200, lambda:(w.evaluate_javascript(JS,-1,None,None,None,done,None),False)[1]))
v.load_html('<!DOCTYPE html><html><body style="margin:0"><div style="display:none"><div id=t style="font-size:20px"></div></div></body></html>','http://localhost/'); Gtk.main()
print(json.dumps(res['o']))
