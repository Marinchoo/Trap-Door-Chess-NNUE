"""Joins the page, the engine, the network and the data into one HTML file."""
import base64
import json
import pathlib
import re
import sys

here = pathlib.Path(__file__).parent
engine = pathlib.Path(sys.argv[1]).read_text()


def b64(path):
    return base64.b64encode(path.read_bytes()).decode()


css = (here / "style.css").read_text()
css = re.sub(
    r"url\(assets/([\w-]+\.woff2)\)",
    lambda m: f"url(data:font/woff2;base64,{b64(here / 'assets' / m[1])})",
    css,
)
pieces = {
    p.stem: "data:image/svg+xml;base64," + b64(p) for p in sorted((here / "assets").glob("*.svg"))
}
data = {
    "pieces": pieces,
    "net": b64(here.parent / "networks" / "trapdoor.net"),
    "book": json.loads((here / "data" / "book.json").read_text()),
    "lines": json.loads((here / "data" / "lines.json").read_text()),
}


def script(text):
    return text.replace("</script", "<\\/script")


page = (here / "index.html").read_text()
for mark, text in {
    "/*STYLE*/": css,
    "/*ENGINE*/": script(engine),
    "/*DATA*/": script(json.dumps(data, separators=(",", ":"))),
    "/*APP*/": script((here / "app.js").read_text()),
}.items():
    assert page.count(mark) == 1, mark
    page = page.replace(mark, text)
out = here / "trapdoor-analyzer.html"
out.write_text(page)
print(out, len(page) // 1024, "KB")
