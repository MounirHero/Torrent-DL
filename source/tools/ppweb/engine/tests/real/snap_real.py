import sys, os, gi
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
page, out, w, h = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
win = Gtk.OffscreenWindow(); win.set_default_size(w, h); v = WebKit2.WebView(); v.set_size_request(w, h)
st = v.get_settings(); st.set_enable_javascript(False); st.set_allow_file_access_from_file_urls(True)
st.set_default_font_family('DejaVu Serif'); st.set_serif_font_family('DejaVu Serif'); st.set_sans_serif_font_family('DejaVu Sans'); st.set_monospace_font_family('DejaVu Sans Mono')
win.add(v); win.show_all()
def got(wv, r, _): wv.get_snapshot_finish(r).write_to_png(out); Gtk.main_quit()
v.connect('load-changed', lambda wv, e: e == WebKit2.LoadEvent.FINISHED and GLib.timeout_add(1500, lambda: (wv.get_snapshot(WebKit2.SnapshotRegion.FULL_DOCUMENT, WebKit2.SnapshotOptions.NONE, None, got, None), False)[1]))
GLib.timeout_add(60000, Gtk.main_quit)
v.load_uri('file://' + os.path.abspath(page)); Gtk.main()
