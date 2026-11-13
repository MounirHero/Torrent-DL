#!/usr/bin/env bash
# ppweb v2 runtime -> assets/ppweb/runtime.js (shipped in assets.pak). Needs node + npm (network to registry.npmjs.org).
#   shim.js (Intl & co. for QuickJS) + url.js (URL / URLSearchParams) + linkedom (ISC, bundled by esbuild) + runtime.js
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../../.."
W="${1:-/tmp/ppweb_js}"
mkdir -p "$W" "$ROOT/assets/ppweb"
cd "$W"
[ -f package.json ] || npm init -y >/dev/null
[ -d node_modules/linkedom ] || npm install --silent linkedom@0.18.15 esbuild
cp "$HERE/entry_linkedom.js" .
# b52: parentNode as an accessor on Node.prototype (browsers; ShadyDOM patches it for the logical tree) instead of an own
# property of every node: the value lives in an internal slot
NJS=node_modules/linkedom/esm/interface/node.js
if [ -f "$NJS" ] && ! grep -q "PP_PARENT" "$NJS"; then
  sed -i 's/^    this.parentNode = null;$/    this[PP_PARENT] = null;/' "$NJS"
  sed -i '0,/^  constructor(ownerDocument, localName, nodeType) {$/s//  get parentNode() { return this[PP_PARENT]; }\n  set parentNode(v) { this[PP_PARENT] = v; }\n  constructor(ownerDocument, localName, nodeType) {/' "$NJS"
  sed -i '1i const PP_PARENT = Symbol("parentNode");' "$NJS"
fi
# b52: <template> per the HTML spec (content holds the nodes; innerHTML / cloneNode through it)
[ -f node_modules/linkedom/esm/html/template-element.js ] && node "$HERE/patch_template.cjs" node_modules/linkedom/esm/html/template-element.js node_modules/linkedom/esm/interface/element.js
# b52: linkedom's ignoreCase(node) throws for a node without an owner document (Polymer's fresh <template>s): HTML then
for f in node_modules/linkedom/esm/shared/utils.js node_modules/linkedom/cjs/shared/utils.js; do
  [ -f "$f" ] && sed -i 's/^\(export \)\{0,1\}const ignoreCase = ({ownerDocument}) => ownerDocument\[MIME\].ignoreCase;/\1const ignoreCase = (node) => { const d = node \&\& node.ownerDocument; return d \&\& d[MIME] ? d[MIME].ignoreCase : true; };/; s/^const ignoreCase = ({ownerDocument}) => ownerDocument\[MIME\].ignoreCase;/const ignoreCase = (node) => { const d = node \&\& node.ownerDocument; return d \&\& d[MIME] ? d[MIME].ignoreCase : true; };/' "$f"
done
npx esbuild entry_linkedom.js --bundle --format=iife --target=es2020 --minify --legal-comments=eof --outfile=linkedom.bundle.js
cat "$HERE/shim.js" "$HERE/url.js" "$HERE/idb.js" "$HERE/canvas.js" "$HERE/subtle.js" "$HERE/cachesw.js" "$HERE/wasm.js" "$HERE/webgl.js" "$HERE/gameapi.js" "$HERE/media.js" linkedom.bundle.js "$HERE/runtime.js" > "$ROOT/assets/ppweb/runtime.js"
echo "ppweb runtime: $(wc -c < "$ROOT/assets/ppweb/runtime.js") bytes -> assets/ppweb/runtime.js"
