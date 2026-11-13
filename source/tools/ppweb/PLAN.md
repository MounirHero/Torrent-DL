# ppweb plan

## Fase 1 (now)
- [x] Remove Northstar's engine from the build; keep Page::northstar and the UI.
- [x] New bridge `src/ppweb_bridge.c` implementing every nsb_* the UI calls, ABI-identical.
- [x] Chrome-dark chrome: tab strip, address bar, dark theme (draw_nx chrome in psplay.cpp).
- [x] The engine renders a readable fallback surface (so the browser is usable) and extracts page text over HTTP(S)
      through PS Play's existing net stack.

## Done since (b47)
- [x] litehtml vendored and ported (PS5 clang, no exceptions/rtti); FreeType text; boxes, borders, fills.
- [x] Images: PNG / JPEG / WebP (libpng, turbojpeg, libwebp), fetched after layout, cached, scaled.
- [x] QuickJS DOM: querySelector(All), textContent, get/setAttribute, value, console, window, location, navigator.
- [x] Fase 4: external <script src>, @import / <link rel=stylesheet>, setTimeout / setInterval / clearTimeout,
      requestAnimationFrame, fetch() (Promise; JSON), promise jobs; forms: inputs sized and painted, click focus,
      typing (nsb_fill), GET submit with the form's fields.
- [x] Raster on the engine thread only when the page or the scroll changed (the UI just uploads the frame).

## Fase 2 (engine, dedicated sessions)
- [ ] Vendor + port litehtml (MIT) to the PS5 clang toolchain; back it with freetype/fontconfig.
- [ ] Raster litehtml's document to the RGBA surface nsb_frame_lock returns (OpenGL-friendly, off the UI thread).
- [ ] QuickJS DOM bridge: document/window/Element/events/fetch/setTimeout wired to the litehtml tree.
- [ ] Networking (reuse PS Play's http client + cookies in ppcore/pp_browser_cookie.c), images, fonts.
- [ ] Tabs, history, back/forward, downloads, find-in-page — already have UI; connect to the engine.
- [ ] Optimisations: JS bytecode cache, incremental layout, texture reuse, raster worker, lazy images.

## Renderer note
PS Play draws in OpenGL. ppweb produces an RGBA bitmap per frame (what nsb_frame_lock already returns); the UI uploads it
as a texture. This keeps one renderer. A Vulkan path (Mesa/RADV, like MirrorPSX) could raster litehtml later, but is not
required and is not Fase 1.

## Fase 5 (done)
- [x] Events: click bubbles (listeners, onclick attributes, preventDefault keeps links shut, stopPropagation);
      DOMContentLoaded + load; element.click().
- [x] DOM edits: innerHTML / textContent set, createElement / createTextNode / appendChild / append,
      insertAdjacentHTML, classList, style.* (Proxy over the style attribute), id / className / hidden, closest,
      children / parentElement, getElementById / ByTagName / ByClassName; restyle + render-tree rebuild after changes
      (litehtml patched: LITEHTML_PATCHES.md).
- [x] document.cookie + a cookie jar (Set-Cookie in, Cookie: out, saved in /data/ps_play/browser/cookies.txt);
      form POST with a urlencoded body; the page base follows redirects.
- [x] Real linear / radial / conic gradients, rounded corners (elliptical), clip box.
- [x] localStorage / sessionStorage (per session), matchMedia / getComputedStyle stubs, innerWidth / innerHeight.

## Fase 6 (done)
- [x] Fonts: DejaVu Sans / Serif / Mono with regular, bold, oblique, bold-oblique (assets/browser_fonts, unpacked to
      appassets/browser_fonts); synthetic bold / italic when a face is missing; @font-face (TTF / OTF / WOFF; WOFF2
      skipped); full UTF-8 (accents, symbols); underline + line-through; per-font glyph cache; off-screen lines skipped.
      (Before this the engine looked for appassets/fonts/ui.ttf, which does not exist - text would have been empty.)
- [x] fetch(url, {method, body, headers}) with a Response (ok, status, json, text), Headers, XMLHttpRequest
      (sync + async, onload / onreadystatechange / addEventListener, responseType json) - cookies included.
- [x] Events: input + change when a field is filled, submit on the form (preventDefault keeps the page), keydown +
      keyup with key / keyCode (to the focused field or the document / window).

## Fase 7 (done)
- [x] Incremental scrolling: the frame is moved and only the exposed strip is painted (canvas row clip + litehtml clip);
      identical to a full paint (tested: 0 differing bytes), ~5 ms a step on a 6000 px page. Pages with position:fixed
      boxes, a width change or a jump of a whole screen paint everything.
- [x] position: fixed stays in place while scrolling (litehtml draws fixed boxes at the viewport origin).
- [x] Disk cache /data/ps_play/browser/cache: scripts, CSS, images, fonts; Cache-Control max-age, no-store / no-cache /
      private not kept, static files 1 day by default, HTML never; 150 MB cap trimmed to 120 MB (oldest first).
      Images now load through the same cached loader (with cookies).
- [x] JS bytecode cache (session, 48 MB): scripts of 4 KB+ are compiled once per content hash (same library on every page
      of a site); tested ~40% faster on a 146 KB script.

## Fase 8 (done)
- [x] <video> / <audio> / <iframe> / <embed> get a box of their own size (width / height attributes, like <img>), a
      poster when there is one, a play button and a label; Cross on a video / audio, or play() from a script, hands it
      to PS Play's player (any extension: "ppweb-media:"); a YouTube embed (youtube.com / youtube-nocookie.com/embed/ID)
      opens in PS Play's YouTube tile ("ppweb-youtube:"); another <iframe> opens its page as a link.

## Not done (by choice / later)
- position: sticky - litehtml has no sticky; such boxes stay where they are in the flow (readable, not pinned).
- overflow:auto/scroll boxes scrolling on their own - the page scrolls as a whole.
- Tiles: not needed today - the page is laid out once and only the visible frame is painted (incrementally).
- <iframe> as a live nested document (it opens as a page instead).

## Optimisation round (b47, last one before the build)
- Network: before layout every stylesheet and external script of the page is fetched 6 at a time into a per-page memory
  map (litehtml and the DOM still ask in order, but get it at once); images after layout 6 at a time (cap 60 / page).
  Before: one sequential HTTPS round trip each.
- The UI never waits for the engine: nsb_frame_lock is a trylock - while the engine paints, the last frame stays.
  The prefetch runs with no lock held.
- Re-layouts driven by timers are coalesced to ~12 a second (clicks / keys still answer at once); an animation that
  touched a style every 16 ms used to re-lay out the whole page 60 times a second.
- Paint: opaque pixels are stored, not blended; plain rectangles are filled by rows (memcpy); solid backgrounds without
  rounded corners skip the per-pixel path; images use a column map and paint only rows inside the window / strip.
  Host test: a scroll step on a 6000 px page ~1.3 ms, a full re-layout + paint ~45 ms, output identical.
- Memory: pictures wider than 1600 px are box-downscaled after decoding (layout keeps their natural size); the page
  source is a heap buffer of any size (was a 1 MB buffer that cut big pages); the 64 KB text-fallback buffer is gone.

## b49: closer to the real site
- SVG: <img>/CSS backgrounds/data: URIs and INLINE <svg> (turned into data:image/svg+xml images) drawn by nanosvg
  (zlib licence, tools/ppweb/src/nanosvg*.h); layout at the SVG's own size, rastered at least 64 px for sharp icons.
- data: URIs (base64 / percent) for every picture.
- Lazy pictures: data-src / data-lazy-src / data-original / srcset when src is missing or a placeholder.
- CSS grid -> wrapping flex (in <style>, style="" and fetched sheets).
- Icon fonts that cannot be loaded (WOFF2: no brotli here) draw nothing instead of their ligature words.
- Still missing: WOFF2 fonts (brotli + woff2), CSS grid placement, SVG <text>, and above all a DOM complete enough
  for React / SPA sites (YouTube, X, Instagram build the whole page in JS: they stay mostly empty).

## ppweb v2 (b51): a complete DOM in QuickJS
- The page lives in JS: linkedom (ISC; a full standard DOM in JavaScript, bundled by esbuild) + js/runtime.js (window,
  location, history with pushState / popstate, localStorage on disk per origin, async fetch / XHR, FormData, Headers,
  AbortController, Intersection/Resize/MutationObserver, URL / URLSearchParams (js/url.js), TextEncoder, atob, crypto,
  matchMedia, getComputedStyle, rAF, idle callbacks, postMessage...). Classic, defer / async, module (ES imports
  fetched and compiled on demand) and inserted scripts run; DOMContentLoaded / load / readystatechange fire.
- Input: litehtml's hit test -> data-ppid -> the same node in JS: pointer / mouse / focus / click events with the default
  actions (links, javascript: urls, #anchors, downloads, labels, checkboxes, radios, submit buttons, Enter in a field,
  <details>, media). Typing: value + beforeinput / input / change; forms submit GET / POST like a browser.
- Every DOM change marks the page dirty; the engine lays the new snapshot out (~12 a second, at once after an input).
- Back / forward: first the page's pushState entries, then the list of pages (64). Watchdog: a script stops after 3-6 s.
- litehtml side: overflow:hidden / clip honoured (visually hidden text disappears), form fields are replaced boxes
  with an intrinsic size (a site's text field no longer collapses), <button> content drawn once.
- Build: tools/ppweb/js/build_runtime.sh -> assets/ppweb/runtime.js (503 KB), then tools/ppweb/build.sh.
- Tested on the host: a framework-style page (fetch, pushState, typing, buttons, back) and real pages (GitHub's HTML:
  2,092 elements, scripts 0.9 s; PyPI with its real CSS and images: layout like the site).
- b51 (2): frameworks - React 18 (render, fetch, click, controlled input filtering while typing, pushState, back) and
  Vue 3 (template compiler, v-model, @click, computed) run on the host test. Needed: on<event> properties on document /
  window / elements (React chose IE's attachEvent path without 'oninput' in document), input.type defaulting to
  "text", typed values set through the prototype setter (React's value tracker), getSelection, the reflected form
  properties (name, disabled, form, checked, selectionStart, select.value / options, form.elements, anchor parts...).
- Speed: stylesheets kept per session in the container (each re-layout re-created the document and fetched / parsed
  every sheet again): PyPI re-layout ~500 ms -> 80-100 ms (optimised build); snapshots drop script / template code.
- b51 (3): real geometry - after every layout litehtml's place of each element goes to JS (ppweb_geometry ->
  __pp.setGeom): getBoundingClientRect, offset* / client* / scroll* sizes, document scrollHeight; the scroll position
  and viewport too (__pp.setScroll): window.scrollY / innerHeight, 'scroll' events, scrollTo / scrollBy /
  scrollIntoView / scrollTop driving the real scroll; IntersectionObserver against the real viewport (rootMargin,
  threshold). Host test: an infinite list loads 20 more each time the bottom comes into view while scrolling.
- b51 (4): fonts - WOFF2 web fonts decoded (google/woff2 decoder + brotli decoder, MIT, tools/ppweb/woff2 + brotli) and
  text shaped by HarfBuzz (already linked by the app): kerning, ligatures (ffi / fl), and icon fonts that work by
  ligature - Material Icons "search" / "home" / "shopping_cart" draw their icons. Shaped word widths and glyphs (by
  glyph index) are cached per font. Tested on the host with the real material-icons.woff2.
- b51 (5): CSS grid columns - each rule with display:grid + grid-template-columns gets a rule for its children inside
  the same <style> / sheet: repeat(N) or N tracks -> N per row (percentage widths, a little room for gaps);
  repeat(auto-fill / auto-fit, minmax(W, 1fr)) -> children >= W px sharing the row; grid-column 1 / -1 -> full row.
- b51 (6): compatibility - document.write / writeln (the HTML goes right after the running script, its scripts run;
  later: appended to the body), <base href> for every resolved link / request, GIF pictures (first frame: colour
  tables, LZW, interlace, transparency - tested), <select> opens a list of its options in the page under the field
  (positioned from the layout); a pick sets selectedIndex / value and fires input + change; a click elsewhere closes it.
- b51 (7): real-site fixes from PyPI's project page - the snapshot is our own serializer (ids written into the HTML,
  the DOM untouched: setting data-ppid on every element made linkedom notify observers each time, >5 s and the
  watchdog on a big page -> 0.2 s); web fonts honour unicode-range (the Latin file of a family split per script wins,
  "Source Sans\ 3" escapes undone) and a word the web font cannot draw falls back to DejaVu instead of boxes;
  screen-reader-only classes hidden. The page now looks like the real one (fonts, code colours, tabs, sidebar).
- b51 (8): Font Awesome-style icons (::before content + a WOFF2 icon font) verified; page scripts of 16 KB+ keep their
  compiled bytecode in memory (96 MB) and on disk (/data/ps_play/browser/jscache, 64 MB, oldest first): the next
  visit - also after a restart - skips parse + compile (React's 143 KB bundle: the app behaves the same from the cache).
- b51 (9): object-fit / object-position for <img> (cover / contain / none / scale-down; object-fit rewritten into a
  custom property litehtml keeps, read by el_img when it draws; the box clips) - tested, all five modes right.
  Pad navigation: the arrows move between links / buttons / fields / role=button / tabindex (nearest in that
  direction: distance + 2 x sideways offset, within ~1.5 screens; the page scrolls to show it), a blue frame on it,
  Cross clicks it; nothing there = the arrows scroll as before; the stick takes the pointer back.
- b51 (10): WebSocket - a thread per socket on libcurl 8.18 (CONNECT_ONLY=2, curl_ws_send / recv; Origin + cookies;
  ping -> pong; fragmented messages joined; close codes), events queued to the engine thread; the JS WebSocket class
  (text / binary as ArrayBuffer or Blob, onopen / onmessage / onclose / onerror + listeners, readyState). Tested
  against a real echo server (open, text, echo, binary, clean close 1000) and in the runtime.
  IndexedDB in JS (js/idb.js): versions + upgradeneeded, stores (keyPath, autoIncrement), indexes (unique,
  multiEntry), transactions, requests, cursors, IDBKeyRange; saved per origin on disk. idb-keyval and Dexie 4 work
  (bulkAdd, where / equals / sortBy, above().count(), startsWith().modify(), get by index); data survive a reload.
- b51 (10): WebSocket - one thread per socket on libcurl 8.18 (CONNECT_ONLY=2, curl_ws_send / recv; cookies + Origin;
  ping -> pong; fragments joined; close codes), messages queued to the engine thread; the JS class has text + binary
  (ArrayBuffer / Blob), on* + addEventListener, readyState; the old page's sockets close on navigation. Tested against
  a real echo server (open, text, binary, clean close 1000). IndexedDB (js/idb.js): versions + upgradeneeded, stores
  (keyPath, autoIncrement), indexes (unique, multiEntry), transactions, requests, cursors, IDBKeyRange, saved per
  origin on disk - tested with idb-keyval and Dexie (where / equals / sortBy / above / count / startsWith / modify) and
  across a reload.
- b51 (11): Canvas 2D - js/canvas.js (CanvasRenderingContext2D: styles, CSS colours, linear / radial gradients, line
  width / cap / join / dash, globalAlpha, composite ops, font / align / baseline, save / restore, transforms, paths,
  arc / ellipse / bezier / quadratic / roundRect, Path2D, fill / stroke / clip, fillRect / strokeRect / clearRect,
  fillText / strokeText / measureText, drawImage from <img> or another canvas, getImageData / putImageData) drawing in
  src/ppweb_canvas.cpp on Cairo (text through cairo-ft on the DejaVu faces: no fontconfig on the console); the pixels
  become the picture "ppweb-canvas:<id>" of the <canvas> box (sized by its width / height). A chart test renders
  like a browser. WebGL: none (getContext('webgl') = null).
- b51 (12): transform / opacity that hide (litehtml draws neither): off-screen translate (+-100%, 3d), scale(0),
  opacity:0 -> visibility:hidden; none / translate(0) / scale(1) / opacity>0 -> visible (an off-canvas drawer no longer
  covers the page and appears when the page opens it); blocks with an animation are left alone; sheets, <style> and
  style="" (scripts' inline changes) all rewritten. text-transform implemented (upper / lower / capitalize: ASCII,
  Latin-1, Latin Extended-A, Greek, Cyrillic) - it was a no-op.
- b51 (13): new tabs - target=_blank (anything but _self / _parent / _top) and window.open ask the UI for a tab
  ("ppweb-newtab:<url>", up to 5; then this tab). Partial transforms - translate / translateX / translateY / translate3d
  -> --pp-tx / --pp-ty, drawn by the litehtml patch (the element and its subtree move; % of its own box, px, em; the
  layout unchanged, as in a browser): translate(-50%, -50%) centres a modal exactly. Rotations / scales other than 0
  are not drawn (the element stays unrotated, readable).
- b51 (14): crypto.subtle on OpenSSL (js/subtle.js + natives): digest SHA-1/256/384/512, HMAC sign / verify, AES-GCM /
  AES-CBC encrypt / decrypt (128/192/256), PBKDF2 deriveBits / deriveKey, importKey / exportKey (raw, jwk oct),
  generateKey. Checked against the RFC vectors (SHA-256 "abc", HMAC fox, PBKDF2 RFC 6070, PKCE RFC 7636) and an
  AES-GCM round trip. Not there: RSA / ECDSA (sign-in with passkeys / WebAuthn needs much more anyway).
- b51 (15): partial opacity and box-shadow - opacity 0 < o < 1 -> --pp-op, the litehtml patch opens an opacity layer for
  the element + its subtree (the canvas multiplies every pixel it writes); box-shadow -> --pp-sh (the first non-inset
  shadow: offsets, blur, spread, rgba / #hex colour) drawn behind the element's border box, rounded like it, the blur
  as rings of falling alpha - once, in the pass that draws the element. Tested: cards, a glowing button, 45% / 60%.
- b51 (16): position:sticky (-> relative for litehtml, painted above the flow; --pp-sticky: drawn at max(its place,
  scroll + top) inside its parent; the scroll repaints the whole frame then); boxes that scroll on their own grow
  (height auto / max-height none) or wrap (flex-wrap / white-space) - html / body excepted, overflow kept for floats;
  rotate() on pictures and icons (--pp-rot, own or a container's; any angle, around the box centre); iframes rendered
  (a second litehtml document, no scripts, its pictures, 8 a page, width / height attributes as inline style);
  <input type=file>: a picker in the page (PS Play downloads, USB, M.2, /data; accept= filters), real File / FileList /
  Blob / FileReader, multipart/form-data for forms (navBin) and fetch / XHR with FormData (binary bodies with a
  length through pp_http_set_body_len).
- b51 (17): the rest of the browser - colour emoji (Noto Color Emoji, CBDT through FreeType + HarfBuzz: ZWJ, skin
  tones, flags), Chinese / Japanese (Noto Sans SC) and Korean (Noto Sans KR): a per-character font chain (page font ->
  DejaVu -> SC -> KR -> emoji); right-to-left lines (litehtml line_box patch, --pp-dir from dir= / direction);
  the zoom reflows (the layout width follows the UI viewport: 1920 / 1536 / 1280); rotate / scale of any box and its
  subtree (transform layers: drawn into transparent pixels, composited turned / scaled); filter (grayscale,
  brightness, contrast, invert, sepia, saturate, hue-rotate, opacity, blur), clip-path (circle, ellipse, inset,
  polygon), backdrop-filter; @keyframes show their final state; the clipboard (navigator.clipboard, execCommand copy of
  a selected field -> PS Play's clipboard, the next empty field starts with it); saved logins (per origin, filled on
  the next visit; browser menu "Forget the saved logins"); iframes with their own JavaScript (a QuickJS context each,
  4 a page; requests / sockets / timers routed by context; redrawn when their DOM changes).
- b51 (18): limit 1 - crypto.subtle RSA / EC (src/ppweb_pk.cpp on OpenSSL 3): generateKey (RSA, P-256/384/521),
  RSASSA-PKCS1-v1_5, RSA-PSS, ECDSA (raw r||s), RSA-OAEP, ECDH deriveBits / deriveKey, import / export spki, pkcs8, jwk,
  raw EC points. Cross-checked with Python's cryptography both ways.
- b51 (19): limit 2 - Cache API (js/cachesw.js: open / match / matchAll / put / add / addAll / delete / keys / has, on
  disk per origin, bytes kept exactly) and navigator.serviceWorker (register / ready / getRegistration(s): an active
  registration, no request interception; push denied). Response holds bytes (text() / json() decode UTF-8).
- b51 (20): limit 3 - WebAssembly on wasm3 (tools/ppweb/wasm3, MIT; src/ppweb_wasm.cpp + js/wasm.js): Module /
  Instance / instantiate / compile / validate / *Streaming, exported functions (i32 / f32 / f64, i64 as BigInt),
  memory (an ArrayBuffer over the linear memory, no copy), globals, function imports from JS through a trampoline,
  CompileError / LinkError / RuntimeError. Memory imports are not linked. Tested with a wabt-built module (host
  calls, recursion, memory written by wasm and read by JS, traps); fib(27) in 8 ms on the host. Also fixed:
  TextDecoder / request bodies used a view's whole buffer instead of its own bytes.
- b51 (21): limit 4 - WebGL 1 (src/ppweb_webgl.cpp + js/webgl.js, both generated from js/gen_webgl.py's one op table):
  an EGL context per canvas on the engine thread (OpenGL ES 3/2 when the driver has it, else desktop core 3.3: a
  default VAO, GLSL ES 1.00 -> 3.30 translation, LUMINANCE / ALPHA as swizzled RED / RG), an offscreen FBO (RGBA8 +
  depth/stencil), the frame read back after each layout into the canvas picture. ~120 calls, 309 constants,
  getParameter by kind, extensions OES_vertex_array_object / ANGLE_instanced_arrays / OES_element_index_uint /
  OES_standard_derivatives / OES_texture_float / EXT_blend_minmax. Textures from script-loaded <img>, ImageData, 2D
  canvases. Also: pictures a script loads (new Image(), img.src = ...) are fetched, decoded (natural size) and fire
  load / error - galleries and lazy loaders that wait for onload work now. Host test (Mesa llvmpipe): a coloured
  triangle + a textured quad, checked by pixel colour.
- b51 (22): limit 5 - <video> / <audio> in the page (src/ppweb_media.cpp + js/media.js): libavformat / libavcodec
  (the app's FFmpeg: H.264 / HEVC / VP8 / VP9 / AV1, AAC / Opus / MP3), progressive files streamed with libcurl into a
  growing byte stream, Media Source Extensions (MediaSource / SourceBuffer appendBuffer / buffered / endOfStream,
  isTypeSupported, URL.createObjectURL); one decode thread per source, frames -> RGBA handed to the page by the
  engine thread (ppmedia_pump: the frame repainted, no layout), audio -> 48 kHz stereo float in a ring PS Play's
  mixer drains on a new slot 4 (mixer kStreams 5); the clock is the audio heard (a muted player: the wall clock).
  HTMLMediaElement on each <video> / <audio> (linkedom has no media classes): play / pause / currentTime (seek) /
  duration / volume / muted / loop / buffered / events. A click plays / pauses in the page; HLS (.m3u8) still goes
  to PS Play's player. General fixes found here: fetch / XHR bodies arrive as bytes (an ArrayBuffer) - binary
  answers were broken by a UTF-8 read; TextDecoder is a real UTF-8 decoder.
- b51 (23): limit 6 - speed (no JIT is possible for QuickJS; the rest): measured with PPWEB_PROFILE=1 (each phase of a
  layout on stderr). On PyPI's project page a re-layout went ~480 -> ~290 ms: the snapshot serializer 2.2x faster
  (escape only when needed, attributes read once: 76 -> 34 ms), the page's parsed + sorted CSS selectors cached by
  litehtml across documents (~60 ms a layout), pictures decoded (and shrunk) on the download threads in parallel
  (the engine only installs them; the SVG natural size is per thread), layouts paced by their cost (at least 1.5 x
  the last one, 80 ms - 2 s: a heavy page animating no longer starves the input), the engine sleeps until the
  next timer instead of waking every 16 ms.
- b51 (24): limit 7 - captchas / Google sign-in: no fingerprint faking and no automatic solving (anti-abuse controls;
  wrong to defeat and fragile anyway). What is legitimate: interactive iframes, so a person can solve a captcha /
  use a widget themselves - the frames' litehtml documents are kept for hit tests (ppweb_frame_box / ppweb_frame_hit),
  a click inside an iframe with its own JS goes to that context in its coordinates (focus, typing and keys follow the
  focused frame), a link / form / location in a frame loads the new page into the frame (ppjs_frame_take_nav ->
  ppjs_frame_reload), the frame redrawn at once after input. Google's sign-in will most likely refuse the engine: the
  realistic ways are PS Play's YouTube tile and device-code / QR sign-in where a service offers it.
- b51 (fix, from console log 79): JS_FreeRuntime asserted "list_empty(&rt->gc_obj_list)" at browser teardown (live JS
  objects). Added ppjs_shutdown (frees frames, timers, routes, wasm instances via ppwasm_free_all, then context then
  runtime) and registered it with atexit in ppjs_init; host tests now exit 0 (no assert), suite 41/41.
- b51 (fix): the per-thread "attivi" counter climbed forever (79 "avvio bck_resolve", 0 "fine" in the log) because a
  detached thread's thread_local destructor did not always run - plog.cpp now ends the count + logs "fine" via a
  pthread_key destructor (reliable for detached threads), so a real thread leak would show again.
- b51 (fix): Chromecast mDNS could not bind 5353 (ppcast's AirPlay responder owns it) - the Cast responder now sets
  SO_REUSEPORT to share the socket, falls back to an ephemeral port if it still can't, and re-announces
  _googlecast._tcp every 20 s so senders list PS Play even when shared-socket queries go to the AirPlay responder.
