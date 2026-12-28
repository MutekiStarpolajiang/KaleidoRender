#!/usr/bin/env python3
"""PPM(P6) -> PNG，使用 Pillow（pip install pillow）。"""
import sys
from PIL import Image
if len(sys.argv) != 3:
    sys.exit("usage: ppm_to_png.py in.ppm out.png")
Image.open(sys.argv[1]).save(sys.argv[2])
print("saved", sys.argv[2])
