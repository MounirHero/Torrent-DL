# ppweb — PS Play's own browser engine (replaces Northstar)

A fresh browser engine built from parts PS Play can ship and control:
- **litehtml** — HTML + CSS layout (to be vendored into `litehtml/`; MIT).
- **QuickJS** — JavaScript + the DOM bridge (already in the pacbrew sysroot, used by YouTube too).
- **PS Play's OpenGL renderer** — pages are rastered to an RGBA surface the UI draws as a texture. (NOT Vulkan: the whole
  app renders in OpenGL via the ps5-opengl SDK; a second Vulkan context in-process is avoided. The "Vulkan backend" idea
  is noted in PLAN.md as a possible later path, behind Mesa/RADV like MirrorPSX, but OpenGL is what PS Play uses.)

## The interface it keeps (so the UI does not change)
PS Play's browser UI talks to the engine through the 25 `nsb_*` functions in `src/psplay/ns_bridge.h` (open, pump, the
locked RGBA frame, status, click, scroll, key, eval, downloads...). ppweb implements the SAME names in
`src/ppweb_bridge.c`, so every page, tab, bookmark and download path in psplay.cpp keeps working while the engine behind
them changes.

## Status (Fase 1)
- Northstar removed; the `nsb_*` ABI now resolves to ppweb's bridge.
- The bridge builds and runs, draws the Chrome-dark start surface, and loads a page's text; **full HTML/CSS layout and
  the DOM are Fase 2** (litehtml port + QuickJS DOM). Until then the engine renders a readable fallback (title, url, and
  the page's extracted text), so the browser opens and is navigable, but complex sites are not laid out yet.

## Build (Fase 2, once litehtml is vendored)
`git clone --depth 1 https://github.com/litehtml/litehtml tools/ppweb/litehtml`  (MIT)
`PS5_PAYLOAD_SDK=… bash tools/ppweb/build.sh /tmp/ppweb_build`
Links QuickJS + litehtml + freetype (all in the pacbrew sysroot except litehtml).
