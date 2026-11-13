# Inlines logo/icons into src/index.html -> dist/index.html (single self-contained file)
import json, os
here = os.path.dirname(os.path.abspath(__file__))
data = json.load(open(os.path.join(here, "assets", "inline.json")))
html = open(os.path.join(here, "src", "index.html"), encoding="utf-8").read()
for k, v in data.items(): html = html.replace("{{" + k + "}}", v)
assert "{{" not in html.split("<script>")[0], "unreplaced placeholder"
os.makedirs(os.path.join(here, "dist"), exist_ok=True)
open(os.path.join(here, "dist", "index.html"), "w", encoding="utf-8").write(html)
print("dist/index.html", len(html) // 1024, "KB")
