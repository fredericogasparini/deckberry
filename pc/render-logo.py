#!/usr/bin/env python3
"""render-logo.py -- draw assets/logo.svg into handoff/logo/, the two sizes the player uses, and write the README's
assets/logo-banner.svg: the same logo with a black margin around it (PC only).

  python3 pc/render-logo.py

Run it after changing the SVG, then pc/make-about-art.py (the About window), then commit what it wrote: the Pi only needs python3-pil to use them (handoff/replace-logo.py).
The logo is drawn on black, centred, as wide as in the firmware's own images: edge to edge in the 492x70 one, and with
its margins in the 560x92 one. Needs python3-gi, python3-gi-cairo and gir1.2-rsvg-2.0.
"""
import os
import cairo
import gi
gi.require_version('Rsvg', '2.0')
from gi.repository import Rsvg

BASE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIZES = ((492, 70, 492, 70), (560, 92, 366, 52))         # image width, height; the box the logo fits in

handle = Rsvg.Handle.new_from_file(BASE + '/assets/logo.svg')
for width, height, box_w, box_h in SIZES:
    surface = cairo.ImageSurface(cairo.FORMAT_RGB24, width, height)
    area = Rsvg.Rectangle()
    area.x, area.y, area.width, area.height = (width - box_w) / 2, (height - box_h) / 2, box_w, box_h
    handle.render_document(cairo.Context(surface), area)
    surface.write_to_png('%s/handoff/logo/logo-%dx%d.png' % (BASE, width, height))

with open(BASE + '/assets/logo.svg') as f:
    head, body = f.read().split('>', 1)
assert 'viewBox="0 0 492 70"' in head, 'logo.svg is not 492x70'
with open(BASE + '/assets/logo-banner.svg', 'w') as f:
    f.write('<svg width="620" height="150" viewBox="-64 -40 620 150" fill="none" xmlns="http://www.w3.org/2000/svg">'
            '<rect x="-64" y="-40" width="620" height="150" rx="12" fill="#000000"/>' + body)
