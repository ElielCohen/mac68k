import sys, glob
from PIL import Image
lv = [255, 204, 153, 102, 51, 0]
pal = [(r, g, b) for r in lv for g in lv for b in lv][:215]
ramp = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
pal += [(v, 0, 0) for v in ramp] + [(0, v, 0) for v in ramp] + [(0, 0, v) for v in ramp] + [(v, v, v) for v in ramp] + [(0, 0, 0)]
flat = [c for rgb in pal for c in rgb]
ims = []
for f in sorted(glob.glob("f*.pgm")):
    im = Image.open(f).convert("L"); p = Image.frombytes("P", im.size, im.tobytes()); p.putpalette(flat); ims.append(p.convert("RGB"))
w, h = ims[0].size; cols = int(sys.argv[1]) if len(sys.argv) > 1 else 2
sheet = Image.new("RGB", (cols * (w + 4), ((len(ims) + cols - 1) // cols) * (h + 4)), "black")
for i, im in enumerate(ims): sheet.paste(im, ((i % cols) * (w + 4), (i // cols) * (h + 4)))
sheet = sheet.resize((sheet.width * 2, sheet.height * 2), Image.NEAREST) if sheet.width < 900 else sheet
sheet.save("sheet.png")
