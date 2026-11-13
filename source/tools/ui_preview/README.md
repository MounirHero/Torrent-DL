# tools/ui_preview — the Social C and Android Link B pages, drawn on the PC

`./run.sh` (or `WORK=/some/dir ./run.sh`) compiles the **real** drawing code (`src/concepts/psplay_social_c.inc`,
`src/concepts/psplay_alink_b.inc`) with a recording `DrawList` and stand-ins for the network, then `render.py` draws every
primitive (clip and scale applied) at 2x and scales to 1920x1080. Measures and glyph sets come from the app's own
`assets/fonts/*.huifont`, so cuts, wraps and positions are the console's; a character those fonts lack (the console would
show the bare letter or "?") is marked with a **red box**. The scenes and their data are at the end of `preview.cpp`.

Needs: clang/clang++ (C++20), zlib, Python 3 with Pillow (with raqm), and the TTF faces used for the shapes:
Inter (`/usr/share/fonts/opentype/inter`, package fonts-inter), Montserrat and Bebas Neue in `~/.fonts`
(Google Fonts: ofl/montserrat/Montserrat[wght].ttf, ofl/bebasneue/BebasNeue-Regular.ttf).
Limits: icons and photos are not loaded (initials instead); the touchpad glyph is drawn as a plain circle; the game in the
Android Link session scene is `game_bg.png`.
