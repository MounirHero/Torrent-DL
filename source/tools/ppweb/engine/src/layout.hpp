// ppengine - layout: the box tree (CSS Display 3 / CSS2 9.2), block formatting (CSS2 10.3 / 10.6, margin collapsing 8.3.1)
// and inline formatting (CSS Text 3 white space and line breaking, CSS2 10.8 line boxes).
#pragma once
#include "css_cascade.hpp"
#include "font.hpp"
#include "resources.hpp"
#include <map>
#include <functional>
#include <memory>

namespace ppe { namespace layout {

struct Rect { double x = 0, y = 0, w = 0, h = 0; };
struct Box {
    enum Kind : uint8_t { Block, Inline, Text, InlineBlock, Replaced, AnonBlock, LineBreak } kind = Block;
    const Element *el = nullptr;
    const css::ComputedStyle *style = nullptr;
    std::string text;                 // Text
    std::vector<Box *> kids;
    Box *parent = nullptr;
    // used geometry: the border box in page coordinates, and the used margins / borders / paddings
    Rect rect;
    double m[4] = {0, 0, 0, 0}, b[4] = {0, 0, 0, 0}, p[4] = {0, 0, 0, 0};   // top right bottom left
    std::vector<Rect> frags;          // inline boxes: one border-box fragment per line
    struct TextRun { double x, y; std::string text; const Box *owner; };   // y: the baseline
    std::vector<TextRun> runs;        // a block container's text, as laid out (for painting)
    double intrinsic_w = 0, intrinsic_h = 0;   // replaced elements
    ImagePtr image;                   // a decoded <img> / <input type=image>
    double ratio = 0;                 // intrinsic ratio (h / w) when only that is known (an <svg> with just a viewBox)
    double baseline = -1;             // inline-block / replaced: distance from the border-box top to the baseline
    bool establishes_bfc = false;
    double rel_dx = 0, rel_dy = 0;    // position: relative offset (applied after the flow)
    bool flex = false;                // a flex container (CSS Flexbox)
    bool flex_item = false;
    bool grid = false;                // a grid container (CSS Grid)
    bool grid_item = false;
    bool table = false;
    bool bover = false; double bo[4] = {0, 0, 0, 0}; bool nopad = false;   // collapsed table borders: used border widths decided by the table               // a table (CSS 2.1 17): its rows, row groups and cells are laid out by it
    double sx = 0, sy = 0;            // absolutely positioned: the static position (moved with its ancestors)
    bool abspos = false, floated = false;
    double force_w = -1, force_h = -1;   // a flex container's decision on an item's content-box size (-1: none)
};
struct LayoutTree {
    std::vector<std::unique_ptr<Box>> boxes;
    std::map<const Element *, std::unique_ptr<css::ComputedStyle>> styles;
    std::vector<std::unique_ptr<css::ComputedStyle>> pseudo_styles;   // ::before / ::after
    Box *root = nullptr;
    double viewport_w = 1280, viewport_h = 720;
    // getBoundingClientRect-style rect of an element (union of its fragments)
    bool element_rect(const Element *e, Rect &out) const;
    std::map<const Element *, Box *> box_of;
    // the page's image loader answers this (no loader: no image is available)
    std::function<ImagePtr(const Element *)> image_for;          // an <img>'s decoded image (nullptr: not available)
    std::function<ImagePtr(const std::string &url)> image_url;   // a CSS image (background-image, list-style-image)
    bool image_available(const Element *e) const { return image_for && image_for(e) != nullptr; }
};
void build_and_layout(Document *doc, const css::StyleContext &sctx, double vw, double vh, LayoutTree &out);

}} // namespace ppe::layout
