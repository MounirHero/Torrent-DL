# ppweb v2 host tests (b51)
`run_all.sh` runs every suite on the build machine and prints PASS / FAIL (b51: 29 / 29).

What it needs (recreate in /tmp the way b51 did; paths are fixed in the scripts):
- /tmp/lhtest: host objects - litehtml (-O2, sequential: the 3 GB machine runs out of memory in parallel), quickjs-ng
  (qjs + objects, `hostinc/psplay/quickjs_ng.h` = the newer header), ppweb_container / ppweb_js (-DPPWEB_HOST_TEST) /
  ppweb_canvas / ppweb_dom, imgsvg.o (nanosvg decoder), wb/*.o (woff2 + brotli), then the native/*.cpp tests linked
  with freetype2 harfbuzz cairo libcrypto. wst.c needs a libcurl with WebSocket (the system one is 8.5 without it:
  build curl 8.11 into /tmp/curlh; the console's pacbrew curl is 8.18 with it).
- /tmp/dombuild: js/*.js here + shim.js + linkedom.bundle.js (tools/ppweb/js/build_runtime.sh makes it).
- /tmp/reacttest: npm react@18 react-dom@18 vue@3 dexie@4 idb-keyval material-icons @fortawesome/fontawesome-free;
  esbuild bundles apps/app.jsx -> app.js and apps/idbapp.js -> idbapp.bundle.js.
- local servers: python3 -m http.server 8099 in material-icons/iconfont (wide.svg, inner.html, fa/ copied there) and
  wsecho.py (port 8765) - run_all.sh starts them when they are not up.
- pages/*.html: the test pages (PyPI home / project page and GitHub's HTML are real pages saved from the sites).
