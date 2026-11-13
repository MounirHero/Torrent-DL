import gi, os
gi.require_version('Gtk', '3.0'); gi.require_version('WebKit2', '4.1')
from gi.repository import Gtk, WebKit2, GLib
win = Gtk.OffscreenWindow(); win.set_default_size(800, 450); v = WebKit2.WebView(); v.set_size_request(800, 450)
st = v.get_settings(); st.set_allow_file_access_from_file_urls(True); st.set_enable_webgl(True); st.set_hardware_acceleration_policy(WebKit2.HardwareAccelerationPolicy.ALWAYS)
win.add(v); win.show_all()
def got(wv, r, _): wv.get_snapshot_finish(r).write_to_png('/tmp/gl2/ref.png'); print('title:', wv.get_title()); Gtk.main_quit()
v.connect('load-changed', lambda wv, e: e == WebKit2.LoadEvent.FINISHED and GLib.timeout_add(6000, lambda: (wv.get_snapshot(WebKit2.SnapshotRegion.VISIBLE, WebKit2.SnapshotOptions.NONE, None, got, None), False)[1]))
GLib.timeout_add(60000, Gtk.main_quit)
v.load_uri('file:///tmp/gl2/ref.html'); Gtk.main()
