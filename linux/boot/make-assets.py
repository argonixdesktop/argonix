#!/usr/bin/env python3
# make-assets.py - what the startup picker draws with, in one file: its letters, icons, the logo and the backdrop
# usage: make-assets.py WALLPAPER LOGO.png FONTFOLDER ICONFOLDER(png) OUT
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import pathlib, struct, sys
from PIL import Image, ImageEnhance, ImageFilter, ImageFont
wallpaper, logo, fonts, icons, out = map(pathlib.Path, sys.argv[1:])
parts = []
def add(name, kind, a, b, data): parts.append((name.encode(), kind, a, b, data))
def picture(name, im):
    im = im.convert('RGBA'); r, g, b, a = im.split()
    # what is left of a see-through edge must not shine when it is made smaller
    dark = Image.new('L', im.size); r, g, b = (Image.composite(c, dark, a) for c in (r, g, b))
    add(name, 2, im.width, im.height, Image.merge('RGBA', (b, g, r, a)).tobytes())
# the sizes for screens from 720 to 2160 lines, letters of Latin-1
for style, sizes in (('Medium', (11, 13, 15, 17, 20, 23, 27)), ('SemiBold', (12, 14, 17, 19, 22, 26, 30))):
    for px in sizes:
        f = ImageFont.truetype(str(fonts/f'Inter-{style}.otf'), px); ascent, descent = f.getmetrics()
        table, pool = b'', b''
        for code in range(32, 256):
            c = chr(code); mask, (x, y) = f.getmask2(c, 'L', anchor='ls') if c.isprintable() and code != 32 else (None, (0, 0))
            w, h = mask.size if mask else (0, 0); bits = bytes(mask) if w * h else b''
            table += struct.pack('<hhHHHHI', x, y, w, h, round(f.getlength(c) * 16) if c.isprintable() else 0, 0, len(pool)); pool += bits
        add(f'{style[0]}{px}', 1, ascent, ascent + descent, table + pool)
im = Image.open(wallpaper).convert('RGB').resize((640, 400), Image.LANCZOS).filter(ImageFilter.GaussianBlur(18))
picture('backdrop', ImageEnhance.Brightness(im).enhance(.34))
im = Image.open(logo).convert('RGBA'); im.thumbnail((320, 320), Image.LANCZOS)
# only its place and size: the startup picture draws the logo itself on black, so none may be there before it
picture('logo', Image.new('RGBA', im.size))
for f in sorted(icons.glob('*.png')): picture(f.stem, Image.open(f))
head = b'ARGPICK1' + struct.pack('<II', len(parts), 0); at = len(head) + 36 * len(parts); body = b''
for name, kind, a, b, data in parts:
    body += b'\0' * (-(at + len(body)) % 16)
    head += struct.pack('<16sIIIII', name, kind, a, b, at + len(body), len(data)); body += data
out.write_bytes(head + body)
