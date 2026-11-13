#!/bin/bash
# ppweb v2 - the final host test: every suite, PASS / FAIL
cd /tmp/lhtest
# the local servers the tests use: pictures / fonts over HTTP, and a WebSocket echo server
curl -s -o /dev/null --max-time 2 http://127.0.0.1:8099/wide.svg || { (cd /tmp/reacttest/node_modules/material-icons/iconfont && setsid nohup python3 -m http.server 8099 --bind 127.0.0.1 > /tmp/http.log 2>&1 < /dev/null &); sleep 2; }
python3 -c "import socket; s=socket.socket(); s.settimeout(1); s.connect(('127.0.0.1', 8765))" 2>/dev/null || { (setsid nohup python3 /tmp/wsecho.py > /tmp/wsecho.log 2>&1 < /dev/null &); sleep 2; }
pass=0; fail=0
check() { local name="$1" out="$2" want="$3"; if echo "$out" | grep -qE "$want"; then echo "PASS  $name"; pass=$((pass+1)); else echo "FAIL  $name"; echo "$out" | tail -3 | sed 's/^/      /'; fail=$((fail+1)); fi; }
Q=/tmp/lhtest/qjs/qjs; D=/tmp/dombuild; J=/home/claude/src46/tools/ppweb/js
bundle() { (head -1 $D/harness.js; echo "globalThis.__PP_TEST_ROOTS = [['Test folder', '/tmp/fstest']];"; tail -n +2 $D/harness.js; cat $D/shim.js $J/url.js $J/idb.js $J/canvas.js $J/subtle.js $J/cachesw.js $J/wasm.js $J/webgl.js $J/media.js $D/linkedom.bundle.js $J/runtime.js $1) > /tmp/t.mjs; timeout 40 $Q /tmp/t.mjs 2>&1; }
# --- JavaScript runtime (QuickJS + linkedom)
check "DOM basics (create, events, classList, MutationObserver)" "$(cat $D/h1.js $D/shim.js $D/linkedom.bundle.js $D/t1.js > /tmp/t1.mjs; sed -i 's/^print(/PR(/; s/ print(/ PR(/g' /tmp/t1.mjs; timeout 20 $Q /tmp/t1.mjs 2>&1)" "clicked=1.*item 2.*added"
check "framework page (fetch, pushState, popstate, typing, form submit)" "$(bundle $D/page.js)" "NAV 0 https://site.test/search\?q=ps5\+homebrew"
check "React 18 controlled input (onChange while typing)" "$(bundle $D/reactdbg2.js)" "count now: 1 of 5"
check "Vue 3 (template, v-model, @click, computed)" "$(bundle $D/vuetest.js)" "1 games \| Vue clicks: 1"
check "select list, document.write, base href" "$(bundle $D/selt.js)" "chosen fr \| select value fr \| list closed true"
check "WebSocket class (open, text, binary, close)" "$(bundle $D/wsjs.js)" "open \| text:welcome \| bin:7,8,9 \| close:1000:3"
check "IndexedDB (idb-keyval, Dexie, reload)" "$(bundle $D/idbt.js)" "after reload, games: 3"
check "Canvas 2D calls" "$(bundle $D/cvt.js)" "ops: 32"
check "file picker + multipart upload" "$(bundle $D/upt2.js)" "hasNul.:true,.hasName.:true"
check "clipboard copy + saved logins" "$(bundle $D/clipt.js)" "next visit filled: mario / s3cret"
check "Cache API + service worker registration" "$(bundle $D/cachet.js | tr '\n' ' ')" "sw activated.*match json città.*after reload: .*città"
# --- the whole engine (JS + litehtml + container)
check "shop page end to end (click, type, button, SPA, back)" "$(timeout 60 ./bin_e2e 2>&1)" "back handled in page: 1"
check "React app end to end (render, fetch, filter, pushState, back)" "$(timeout 60 ./bin_e2e_react 2>&1)" "r3_filter.*height=264"
check "real geometry + infinite scroll" "$(timeout 60 ./bin_geo 2>&1)" "loaded up to 100"
check "crypto.subtle (RFC vectors, AES-GCM)" "$(timeout 30 ./bin_subt 2>&1)" "aes-gcm ok: true"
check "WebAssembly (wasm3: exports, imports, i64, memory, traps)" "$(timeout 60 ./bin_wasm 2>&1 | tr '\n' ' ')" "add 42, fib.20. 6765, mul64 123456789864197523.*after upper .CIAO DA WEBASSEMBLY.*trap -> RuntimeError.*missing import -> LinkError"
check "crypto.subtle RSA / ECDSA / OAEP / ECDH / JWK (python vectors)" "$(timeout 60 ./bin_pk 2>&1 | tr '\n' ' ')" "python ECDSA verified: true.*python RSA verified: true.*tampered: false.*ECDH P-384 same secret: true.*re-imported verifies: true"
check "sticky header" "$(timeout 30 ./bin_stk 2>&1; echo done)" "done"
check "iframe rendered" "$(timeout 30 ./bin_frt 2>&1)" "frames: 7"
check "interactive iframe (checkbox, typing, button, link inside the frame)" "$(timeout 60 ./bin_ifr 2>&1 | tr '\n' ' ')" "checkbox click: ok.*field focus: .*editable.*true.*button: ok -> .sent: X7K2.*link inside the frame: ok -> .Step 2"
check "iframe with its own JavaScript (fetch, timer, isolation)" "$(timeout 30 ./bin_jsf 2>&1 | tr '\n' ' ')" "timer ran 1.*isolated: yes"
for p in "pypi:/tmp/pypi.html:https://pypi.org/" "pypi project:/tmp/pyreq.html:https://pypi.org/project/requests/" "github html:/tmp/dombuild/gh.html:https://github.com/" \
         "icons woff2:/tmp/icons.html:http://127.0.0.1:8099/icons.html" "font awesome:/tmp/fa.html:http://127.0.0.1:8099/fa.html" "grid:/tmp/grid.html:http://127.0.0.1:8099/grid.html" \
         "object-fit:/tmp/of.html:http://127.0.0.1:8099/of.html" "hidden transforms:/tmp/tf.html:http://127.0.0.1:8099/tf.html" "translate:/tmp/tr.html:http://127.0.0.1:8099/tr.html" \
         "shadows + opacity:/tmp/sh.html:http://127.0.0.1:8099/sh.html" "overflow boxes:/tmp/ov.html:http://127.0.0.1:8099/ov.html" "rotations:/tmp/rot.html:http://127.0.0.1:8099/rot.html" "canvas chart:/tmp/cv.html:http://127.0.0.1:8099/cv.html" \
         "emoji + CJK:/tmp/intl.html:http://127.0.0.1:8099/intl.html" "right to left:/tmp/rtl.html:http://127.0.0.1:8099/rtl.html" \
         "rotate + scale boxes:/tmp/tr2.html:http://127.0.0.1:8099/tr2.html" "filters + clip-path + backdrop:/tmp/fx.html:http://127.0.0.1:8099/fx.html"; do
  IFS=: read -r name file url1 url2 <<< "$p"; url="$url1:$url2"
  out=$(timeout 120 ./bin_real "$file" "$url" 2>&1)
  check "page: $name" "$out" "layout\+paint [0-9]+ ms \| page [1-9][0-9]+ px"
  cp /tmp/lhtest/real.ppm "/tmp/lhtest/final_$(echo $name | tr ' +' '__').ppm"
done
# --- WebGL: the frame's pixels (a colour-interpolated triangle, a textured quad from a script-loaded picture)
timeout 60 ./bin_real /tmp/gl.html http://127.0.0.1:8099/gl.html > /dev/null 2>&1
check "WebGL (shaders, buffers, texture from new Image(), frame -> page)" "$(python3 -c "
from PIL import Image
im = Image.open('/tmp/lhtest/real.ppm').convert('RGB')
tri = im.getpixel((140, 200)); quad = im.getpixel((394, 175)); corner = im.getpixel((330, 140)); bg = im.getpixel((60, 80))
ok = tri[0] > 60 and tri[1] > 60 and quad[0] > 180 and quad[1] < 120 and corner[2] > 180 and bg[2] > bg[0]
print('pixels', tri, quad, corner, bg, 'OK' if ok else 'BAD')
")" " OK$"
# --- <video> in the page: a progressive MP4 and Media Source (fMP4 video + audio SourceBuffers), frames + audio clock
check "video in the page (progressive + MSE, audio clock)" "$(timeout 60 ./bin_vid 2>&1 | tr '\n' ' ')" "prog playing.*mse appended 25945.50650.*mse meta 320x180.*prog t=(0\.[7-9]|1\.[0-6]).*mse t=(0\.[7-9]|1\.[0-6]).*paused false/false.*mixer took: [0-9]{5,}"
# --- native WebSocket against a real server
check "WebSocket native (libcurl, echo server)" "$(timeout 10 ./wst 2>&1)" "kind=4 len=0 code=1000"
echo "--------------------------------"; echo "PASS $pass   FAIL $fail"
