# layout oracle: border boxes (fractional) of every element with an id, plus every element by path
import sys, json, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
doc=open(sys.argv[1]).read()
JS=r"""(() => { const out={}; const path=(el)=>{const p=[];for(let e=el;e&&e.nodeType===1;e=e.parentElement){let i=1,s=e;while((s=s.previousElementSibling))if(s.tagName===e.tagName)i++;p.unshift(e.tagName.toLowerCase()+(i>1?'['+i+']':''));}return p.join('>');};
 for (const el of document.querySelectorAll('*')) { if (['HEAD','SCRIPT','STYLE','META','LINK','TITLE'].includes(el.tagName)) continue; const cs=getComputedStyle(el); if (cs.display==='none') continue;
   const r=el.getBoundingClientRect(); const k = el.id ? '#'+el.id : path(el); out[k]=[+(r.left+scrollX).toFixed(3), +(r.top+scrollY).toFixed(3), +r.width.toFixed(3), +r.height.toFixed(3)]; }
 return JSON.stringify(out); })()"""
win=Gtk.OffscreenWindow(); win.set_default_size(1280,720); v=WebKit2.WebView(); v.set_size_request(1280,720); win.add(v); win.show_all(); res={}
def done(w,r,_): res['o']=json.loads(w.evaluate_javascript_finish(r).to_string()); Gtk.main_quit()
v.connect('load-changed', lambda w,e: e==WebKit2.LoadEvent.FINISHED and GLib.timeout_add(300, lambda:(w.evaluate_javascript(JS,-1,None,None,None,done,None),False)[1]))
v.load_html(doc,'http://localhost/'); Gtk.main()
print(json.dumps(res['o']))
