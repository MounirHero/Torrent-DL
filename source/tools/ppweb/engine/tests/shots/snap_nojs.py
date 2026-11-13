# the reference's rendering of a page (full document), as PNG
import sys, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
doc = open(sys.argv[1]).read()
win = Gtk.OffscreenWindow(); win.set_default_size(1280, 720); v = WebKit2.WebView(); v.set_size_request(1280, 720); st = v.get_settings(); st.set_enable_javascript(False); st.set_default_font_family('DejaVu Serif'); st.set_serif_font_family('DejaVu Serif'); st.set_sans_serif_font_family('DejaVu Sans'); st.set_monospace_font_family('DejaVu Sans Mono'); st.set_default_monospace_font_size(16); win.add(v); win.show_all()
def got(w, r, _):
    surf = w.get_snapshot_finish(r); surf.write_to_png(sys.argv[2]); Gtk.main_quit()
v.connect('load-changed', lambda w, e: e == WebKit2.LoadEvent.FINISHED and GLib.timeout_add(400, lambda: (w.get_snapshot(WebKit2.SnapshotRegion.FULL_DOCUMENT, WebKit2.SnapshotOptions.NONE, None, got, None), False)[1]))
v.load_html(doc, 'http://localhost/'); Gtk.main()
