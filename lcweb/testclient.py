"""Sends one command to the gateway and saves the frame as a PNG (for testing from the MacBook).
usage: testclient.py "<COMMAND>" out.png [host]"""
import os, socket, struct, sys, time
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lcchat"))
import lz4.block
from PIL import Image
from lc_mcp import mac_palette
cmd, out = sys.argv[1], sys.argv[2]
host = sys.argv[3] if len(sys.argv) > 3 else "127.0.0.1"
t = time.time(); s = socket.create_connection((host, 6802), timeout=60)
s.sendall(("494 320 0 " + cmd + "\n").encode("mac_roman")); d = b""
while True:
    c = s.recv(65536)
    if not c: break
    d += c
magic, w, h, sy, ph, ul, tl, shift, seq, flags, packed = struct.unpack(">2sHHIIHHhIBI", d[:29]); p = 29
url, title = d[p:p+ul], d[p+ul:p+ul+tl]; p += ul + tl
changed = d[p:p+h]; p += h
rows = lz4.block.decompress(d[p:p+packed], uncompressed_size=sum(changed) * w)
px = bytearray(w * h); k = 0
for y in range(h):
    if changed[y]: px[y*w:(y+1)*w] = rows[k*w:(k+1)*w]; k += 1
img = Image.frombytes("P", (w, h), bytes(px)); img.putpalette(mac_palette()); img.save(out)
print("%.1fs %d bytes, %dx%d scroll %d of %d, url=%s title=%s" % (time.time()-t, len(d), w, h, sy, ph, url, title))
