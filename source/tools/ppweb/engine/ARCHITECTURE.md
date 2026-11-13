# ppengine - PS Play's own web engine (A to Z)

No external browser is ported. Every component below is written for PS Play, in C++17, and each one is DONE only
when it matches a reference measurably: the HTML parser against the html5lib conformance tests, layout against a
reference renderer (WebKitGTK on the host, tools/ppweb/oracle - never shipped) box by box, within 1 px.

Baseline (before ppengine, litehtml): flex + grid test page 0/11 boxes match.

## The pipeline
  network (pp_http, cookies, cache)                         - existing, kept
   -> 1. HTML tokenizer + tree builder (WHATWG)            - src/html_*         test: html5lib tokenizer + tree tests
   -> 2. native DOM (Document, Element, Text, ...)         - src/dom.*          one tree for scripts AND layout
   -> 3. CSS syntax parser (CSS Syntax 3), @media/@supports/@import/@font-face/@keyframes - src/css_*
   -> 4. selectors L4 (combinators, attributes, :is :where :not :has :nth-*), specificity
   -> 5. cascade + computed style (origins, !important, inheritance, initial, var(), calc(), units, media queries)
   -> 6. box tree (display, anonymous boxes, ::before/::after, list markers)
   -> 7. layout: block formatting context, inline formatting context (HarfBuzz shaping, line breaking, bidi),
         floats, positioning (relative/absolute/fixed/sticky), flexbox (full algorithm), CSS grid (templates, areas,
         fr, minmax, repeat auto-fill/fit, auto-placement, spans), tables, overflow/scroll containers,
         replaced elements (img, video, canvas, iframe), forms
   -> 8. paint: stacking contexts, z-index, display list (backgrounds, borders, radii, shadows, text, images,
         transforms, opacity, clip, filters), scroll layers -> RGBA (the PS Play texture)
   -> 9. JavaScript: QuickJS bound DIRECTLY to the native DOM (replaces linkedom + the HTML snapshot that was
         serialized and re-parsed on every change); events, timers, Web APIs (the ppweb v2 runtime's APIs move over)
   -> 10. incremental updates: style/layout invalidation by subtree (no full re-layout per DOM change)
   -> 11. JIT for QuickJS / WebAssembly on Sony's JIT shared memory (probe: works on the console)

## Order of work (each step measured before the next)
  1-2 parser + DOM  ->  3-5 CSS + style  ->  7 block/inline  ->  flex  ->  grid  ->  positioned/floats  ->  tables
  ->  8 paint  ->  9 JS bindings  ->  integration in PS Play (ppweb v2 stays as the fallback until ppengine passes)
  ->  10 incremental  ->  11 JIT

## Tests
  tests/html5lib        the WHATWG conformance suite (github.com/html5lib/html5lib-tests)
  tests/layout/*.html   pages scored by tools/ppweb/oracle (reference boxes) vs ppengine boxes

## Progress (measured)
| component | test suite | result |
|---|---|---|
| 1 HTML tokenizer | html5lib tokenizer tests | 7046 / 7046 |
| 2 tree construction + native DOM | WPT html/syntax/parsing (.dat) | 1967 / 1973 - the 6 left are "scripted" (scripts run during parsing: component 9) |
| 3a CSS syntax (tokenizer + parser) | css-parsing-tests (Simon Sapin) | 139 / 149 - the 10 left are the suite's older spec, by design: 2 expect the removed match tokens (~= |= ^= $= *= ||, now two delims), 8 in one_declaration expect the value to keep its surrounding whitespace and the ';' - the current draft trims it and makes trailing input a syntax error |
| 3b An+B microsyntax | css-parsing-tests An+B.json | 128 / 128 |
| 3c Selectors 4 (parse + match) | reference querySelectorAll (WebKitGTK) on tests/selectors: 198 selectors x 2 pages (standards + quirks) | 391 / 398 - the 7 left are the reference's gaps: the attribute 's' flag (Selectors 4; this WebKit rejects it), :optional on <button> (HTML lists input / select / textarea only) |
| 3d specificity | the Selectors 4 spec examples | 19 / 19 |
| 4a colors: parsing + serialization (CSS Color 4 / 5) | css-parsing-tests color_*.json | 8061 / 8061 (the suite's serializer adds 1e-7 before rounding to 6 decimals; the test driver does the same, the engine does not) |
| 4b colors: conversion to sRGB for painting | reference canvas pixels, 242 colors from every color space | in-gamut 74 / 74 within +-1 of 255; out-of-gamut colors follow the CSS Color 4 gamut mapping (13.2.2: OKLCH chroma reduction, deltaEOK < 0.02), which the reference does not implement (it clips) |
| 4c values: units, calc(), min/max/clamp/round/mod/rem/abs/sign/trig/pow/sqrt/hypot | reference getComputedStyle (width) for 60 expressions | 59 / 60 (float32 rounding in the reference tolerated); the 1 left is ex, which needs the real font's x-height (layout) |
| 4d cascade + computed styles (UA sheet from the HTML spec, presentational hints, nesting, @layer, @media, @supports, var(), logical properties, shorthands, blockification) | reference getComputedStyle, 65 properties, page1 (standards, 63 elements) + page2 (quirks + legacy attributes, 29 elements) | page1 4078 / 4095, page2 1885 / 1885. The 17 left: form controls styled like Chromium (ua-forms.css) where the reference is WebKitGTK; "display: inline list-item" (valid CSS Display 3, the reference lacks it); input "overflow: clip" (HTML spec rule) |
| 5a fonts (FreeType + HarfBuzz; CSS Fonts 4 matching: stretch, style, weight) | reference text widths and content-area heights, 4 font / size pairs | 4 / 4 exact (hinted advances; ascent / descent rounded separately as the reference does) |
| 5b block + inline layout: box tree, anonymous blocks, widths / auto margins / min-max / box-sizing / percentages, margin collapsing (siblings, parent-child, through empty boxes, BFC), line boxes with baseline alignment, every vertical-align value, text-align incl. justify, white-space modes, letter / word spacing, text-indent, inline boxes across lines, inline-block / replaced baselines, br, relative positioning | reference getBoundingClientRect, tests/layout block1 (44 boxes) + inline1 (43 boxes) | 44 / 44 and 43 / 43 within 1 px |
| 5c flexbox (CSS Flexbox 9: base / hypothetical sizes, automatic minimum size, lines, resolving flexible lengths with freezing, cross sizes, stretch, baseline, align-content, justify-content, auto margins, gap, reverse, order, anonymous items, inline-flex, nesting) | reference getBoundingClientRect, tests/layout flex1 (96 boxes, 25 containers) | 96 / 96 within 1 px |
| 5d CSS Grid (track lists: fixed / % / fr / auto / min- / max-content / minmax / fit-content / repeat incl. auto-fill and auto-fit with collapsing; areas; named lines; placement 8.5 incl. negative lines, spans, dense, column flow; track sizing 12.4 - 12.8: intrinsic contributions single and spanning, maximize, flexible tracks, stretch auto tracks; self / content alignment) | reference getBoundingClientRect, tests/layout grid1 (82 boxes, 19 containers) | 82 / 82 within 1 px |
| baseline page (flex + grid, the page litehtml got 0 / 11 on) | reference | 11 / 11 |
| 5d grid (CSS Grid: track lists with fr / minmax / fit-content / repeat incl. auto-fill + auto-fit, named lines and areas, negative lines, implicit tracks, auto-placement row / column / dense, track sizing 12.4 - 12.7 incl. spanning items, fr with definite and indefinite space, alignment) | reference getBoundingClientRect, tests/layout grid1 (82 boxes) + grid2 (81 boxes) | 82 / 82 and 81 / 81 within 1 px |
| 5e positioning + floats (CSS2 10.3.7 / 10.6.4: absolute with every offset combination, static positions incl. block-level ones after inline content, auto-margin centering, percentages, nested containing blocks, inline containing blocks, fixed, abspos children of flex; CSS2 9.5: left / right floats with text flowing around, stacked floats, clear, BFC roots beside floats, BFCs containing floats; sticky as relative at scroll 0) | reference getBoundingClientRect, tests/layout pos1 (37 boxes) | 37 / 37 within 1 px |
| 5f tables (CSS 2.1 17 + the browsers' auto layout: slot assignment with colspan / rowspan, thead / tfoot order, captions top / bottom, col / colgroup widths, column min / max / fixed / percentage measures, spanning distribution, auto and specified widths, table-layout: fixed, row heights with rowspan excess and specified table height, vertical-align in cells, border-spacing, collapsed borders split between neighbours, nested tables, centered tables) | reference getBoundingClientRect, tests/layout table1 (99 boxes, 13 tables) | 99 / 99 within 1 px |

Spec deviations kept on purpose: CSS "consume a block's contents" returns at EOF / '}' without the pending declarations in the
draft's text; the declarations are kept (every engine does; the tests expect them).
Tests: tests/tok_test.py, tests/tree_test.py, tests/css_test.py (each builds on the *_run.cpp drivers).
