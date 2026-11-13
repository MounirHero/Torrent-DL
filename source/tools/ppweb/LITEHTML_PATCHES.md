# Local changes to the vendored litehtml (MIT)
- `document::append_children_from_string`: no crash when the parent has no render item yet (null check).
- `document::restyle_and_rebuild()` (new, public): refresh + compute styles and rebuild the render tree from the element
  tree, used after scripts change the DOM (innerHTML, appendChild, class / style changes).
- `encodings.cpp`: the encoding prescan's throw / catch replaced by setjmp / longjmp, so litehtml builds with
  `-fno-exceptions` like the rest of PS Play.
- `html_tag.cpp` / `render_item.cpp`: the one dynamic_cast (a parent is always an html_tag) and a typeid in dump() replaced, so it builds with `-fno-rtti`.
- `html_tag::get_own_custom_property()` (new): a custom property of this element only (no inheritance).
- `render_item::draw_children()`: a child with `--pp-tx` / `--pp-ty` (written by the container's CSS rewrite of
  `transform: translate*()`) is drawn moved by that amount (px / em / % of its own box), its subtree with it.
- `render_item::draw_children()` also: `--pp-op` opens an opacity layer (ppweb_alpha_push / pop) around the child and
  its subtree; `--pp-sh` draws the child's box-shadow (ppweb_shadow) right before the child, in the pass that draws it.
- `line_box::finish()`: right-to-left lines (`--pp-dir: rtl`, from dir="rtl" / direction:rtl): the items are mirrored
  inside the used width and start alignment means the right edge (HarfBuzz already orders the letters in each word).
- `render_item::draw_children()` also: a child (not an <img>) with `--pp-rot` / `--pp-sc` is drawn into a transform
  layer over its border box (ppweb_layer_push / pop): the layer is composited turned / scaled around its centre.
- `render_item::draw_children()` also: `--pp-flt` (filter) and `--pp-clip` (clip-path) open a layer too (pictures
  included) and are applied when it is composited; `--pp-bdf` (backdrop-filter) filters what is under the box first.
- `document::finalize_from_external_root()`: the parsed + sorted selectors of the page's sheets are cached (6 sets,
  keyed by the sheets' text / base url / media) and reused by the next document; media lists registered again
  (css::set_selectors added). Every re-layout used to parse all the CSS again (~60 ms on PyPI's project page).
