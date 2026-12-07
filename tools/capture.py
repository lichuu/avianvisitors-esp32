"""Capture tiles and name labels from upstream's real frontend.

Upstream draws each bird's name along its silhouette with browser type and a
long label-placement routine. Rather than reimplement that on a microcontroller,
this renders pages of birds in headless Chromium, exactly as upstream's frame
does, and records where each label landed relative to its bird and what it
looks like. The board then only has to place bitmaps.
"""
from __future__ import annotations

import io
import json
import os
import re
import sys
import urllib.parse

from PIL import Image
from playwright.sync_api import sync_playwright

UPSTREAM = os.environ.get("AVIAN_DIR", "/opt/AvianVisitors")
sys.path.insert(0, os.path.join(UPSTREAM, "frame"))
import shoot  # noqa: E402  (upstream)

FRONTEND = os.path.join(UPSTREAM, "avian", "frontend")
ART = os.path.join(UPSTREAM, "avian", "assets", "illustrations")
VW, VH, DSF = 600, 800, 3
# The tunables upstream's BirdWeather frame shoots with (shoot.shoot defaults,
# plus shoot_birdweather's overrides). The board's packer must use the same.
LOOK = dict(xbias=1.0, ybias=1.2, count_exp=1.0, pad=1, label_min_px=11, small_floor=0.04,
            headline_px=39, eyebrow_px=17, mat=0.04, collage_vh=52)

TILES_JS = """() => {
  const rect = e => { const r = e.getBoundingClientRect(); return [r.x, r.y, r.width, r.height]; };
  const c = document.getElementById('collage');
  return {
    collage: rect(c), client: [c.clientWidth, c.clientHeight],
    head: [...document.querySelectorAll('.static-head')].map(rect),
    empty: [...document.querySelectorAll('.empty-nest')].map(rect),
    tiles: [...c.querySelectorAll('.gtile')].map(t => {
      const img = t.querySelector('img'), svg = t.querySelector('.gtile-label');
      return {sci: t.getAttribute('data-sci'), src: img.currentSrc || img.src, img: rect(img),
              label: svg ? rect(svg) : null};
    }),
  };
}"""


def slugify(sci):
    return re.sub(r"[^a-z0-9]+", "-", sci.lower()).strip("-")


class Capturer:
    def __init__(self, tables=None, art=None):
        """`tables` is (dims, masks) to lay out with in place of the frontend's
        own, and `art` maps a slug to its PNG: for a pack that takes birds from
        a downloaded bundle. Without them the page uses upstream's files."""
        self._tables = tables and [json.dumps(t) for t in tables]
        self._art = art
        self._pw = sync_playwright().start()
        self.browser = self._pw.chromium.launch(args=["--force-color-profile=srgb", "--disable-dev-shm-usage"])
        _httpd, port = shoot._serve_frontend(FRONTEND)
        self.url = f"http://127.0.0.1:{port}/"

    def close(self):
        self.browser.close()
        self._pw.stop()

    def _cutout(self, route):
        """cutout.php for a pack with its own art: the slug's file, or nothing."""
        query = urllib.parse.parse_qs(urllib.parse.urlparse(route.request.url).query)
        slug = slugify((query.get("sci") or [""])[0])
        if (query.get("pose") or ["1"])[0] == "2":
            slug += "-2"
        path = self._art.get(slug)
        if path:
            return route.fulfill(path=path)
        return route.fulfill(status=404, content_type="text/plain", body="no illustration")

    def page(self, species, *, flight=False, names=True, title="Avian Visitors",
             subtitle="Heard Today", empty_text="no recent detections"):
        """Render `species` ([{sci, com, n}]) and return (layout, art-less RGBA screenshot)."""
        ctx = self.browser.new_context(viewport={"width": VW, "height": VH},
                                       device_scale_factor=DSF, color_scheme="light")
        page = ctx.new_page()
        misses = []
        page.route("**/birdnet-api.php**", shoot._make_api_handler(LOOK["small_floor"], None, None, species, {}))
        page.route("**/apt.js*", shoot._make_js_handler(LOOK["xbias"], LOOK["ybias"], LOOK["count_exp"],
                                                        LOOK["pad"], LOOK["label_min_px"], None, misses))
        page.route("**/avian/frontend/fonts/Caveat.ttf*",
                   lambda route: route.fulfill(path=os.path.join(FRONTEND, "fonts", "Caveat.ttf")))
        page.route("**/cutout.php*", self._cutout if self._art else
                   shoot._make_cutout_handler(shoot.RAW_ILLUSTRATIONS, ART))
        if self._tables:
            # With no bundle endpoint the frontend falls back to these two files.
            dims, masks = self._tables
            page.route("**/dims.json*", lambda route: route.fulfill(content_type="application/json", body=dims))
            page.route("**/masks.json*", lambda route: route.fulfill(content_type="application/json", body=masks))
        mat = LOOK["mat"]
        css = shoot.HIDE_CSS + shoot._frame_css(LOOK["headline_px"], LOOK["eyebrow_px"], False,
                                                int(VH * mat * 0.92), int(VW * mat), int(VH * mat),
                                                LOOK["collage_vh"])
        css += "html,body{background:transparent!important}"
        # The page rolls Math.random() < 0.15 for a flight pose; pin the roll.
        page.add_init_script(
            f"Math.random=()=>{0.0 if flight else 0.99};window.__avianFrameCapture=true;"
            "document.addEventListener('DOMContentLoaded',function(){var s=document.createElement('style');"
            "s.textContent=" + json.dumps(css) + ";document.head.appendChild(s);});")
        page.goto(shoot._frame_url(self.url, names), wait_until="domcontentloaded")
        if names:
            page.wait_for_function(
                "async () => { const f = await document.fonts.load('600 16px Hand'); await document.fonts.ready;"
                " return f.length > 0 && document.fonts.check('600 16px Hand'); }")
        page.wait_for_function(shoot.FRAME_READY)
        if misses:
            raise RuntimeError("apt.js tunables not found; upstream changed")
        page.evaluate("t=>{const e=document.querySelector('.static-head .pre'); if(e)e.textContent=t;}", title)
        page.evaluate("s=>{const e=document.querySelector('.static-head h1'); if(e)e.textContent=s;}", subtitle)
        page.evaluate("t=>{const e=document.querySelector('.empty'); if(e)e.textContent=t;}", empty_text)
        page.wait_for_function(shoot.FRAME_STABLE)
        layout = page.evaluate(TILES_JS)
        shot = Image.open(io.BytesIO(page.screenshot(omit_background=True))).convert("RGBA")
        ctx.close()
        return layout, shot

