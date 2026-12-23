#!/usr/bin/env python3
"""Test client for the web gateway: plays the part of the LC.

    testclient.py [host] [command ...]      e.g.  testclient.py 127.0.0.1 "GO en.wikipedia.org" "SCROLL 200"

Connects, sends HELLO and the commands one after the other (each after the page has been quiet
for a moment), applies the frames to a picture as the LC would, prints what arrived and
saves the picture as testclient-N.png after each command.
"""
import socket
import struct
import sys
import time

import lz4.block
from PIL import Image

W, H = 492, 315


def palette():
    lv = [255, 204, 153, 102, 51, 0]
    pal = [(r, g, b) for r in lv for g in lv for b in lv][:215]
    ramp = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
    pal += [(v, 0, 0) for v in ramp] + [(0, v, 0) for v in ramp]
    pal += [(0, 0, v) for v in ramp] + [(v, v, v) for v in ramp] + [(0, 0, 0)]
    return [c for rgb in pal for c in rgb]


class Lc:
    def __init__(self, host):
        self.sock = socket.create_connection((host, 6802), timeout=30)
        self.buf = b""
        self.pix = bytearray(3 * W * H)      # three screens, like the Mac: the middle one is shown at first
        self.view = H
        self.by = {}
        self.scrolls = 0
        self.frames = self.packed = 0
        self.send("HELLO %d %d" % (W, H))

    def send(self, line):
        self.sock.sendall(line.encode("mac_roman") + b"\n")

    def need(self, n):
        while len(self.buf) < n:
            data = self.sock.recv(65536)
            if not data:
                raise SystemExit("gateway closed the connection")
            self.buf += data
        out, self.buf = self.buf[:n], self.buf[n:]
        return out

    def move(self, dy, centre=False):
        """The Mac's rule (set_view in web.c)."""
        view = self.view + dy
        if centre or view < 0 or view > 2 * H:
            d, total = view - H, 3 * H
            if abs(d) >= total:
                self.pix[:] = bytes(total * W)
            elif d > 0:
                self.pix[:] = self.pix[d * W:] + bytes(d * W)
            elif d < 0:
                self.pix[:] = bytes(-d * W) + self.pix[:d * W]
            view = H
        self.view = view
        self.scrolls = (self.scrolls + 1) & 0xFFFF
        self.by[self.scrolls] = dy

    def scroll(self, dy):
        self.move(dy)
        self.send("SCROLL %d" % dy)

    def centre(self):
        self.move(0, True)
        self.send("CENTER")

    def message(self, t0):
        kind = self.need(2)
        if kind == b"WT":
            ul, tl = struct.unpack(">BB", self.need(2))
            url, title = self.need(ul), self.need(tl)
            print("  %6.2fs  title %r  url %r" % (time.time() - t0, title.decode("mac_roman"), url.decode("mac_roman")))
            return
        if kind != b"WF":
            raise SystemExit("unexpected message %r" % kind)
        seq, scroll, height, flags, scrolls, nrect, rawlen, packedlen = struct.unpack(">IIIBHHII", self.need(25))
        rects = [struct.unpack(">HhHH", self.need(8)) for _ in range(nrect)]
        packed = self.need(packedlen)
        raw = lz4.block.decompress(packed, uncompressed_size=rawlen) if rawlen else b""
        # Scrolls done here that the gateway had not seen: its rows are moved by as much.
        shift, n = 0, scrolls
        while n != self.scrolls:
            n = (n + 1) & 0xFFFF
            shift += self.by[n]
        if flags & 8:
            keep0, keep1 = max(0, self.view - shift), min(3 * H, self.view - shift + H)
            self.pix[:keep0 * W] = bytes(keep0 * W)
            self.pix[keep1 * W:] = bytes((3 * H - keep1) * W)
        pos = 0
        for x, y, w, h in rects:
            for r in range(h):
                row = self.view + y - shift + r
                if 0 <= row < 3 * H:
                    self.pix[row * W + x:row * W + x + w] = raw[pos:pos + w]
                pos += w
        self.frames += 1
        self.packed += packedlen
        area = sum(w * h for _, _, w, h in rects)
        ahead = sum(w * h for _, y, w, h in rects if y < 0 or y >= H)
        print("  %6.2fs  frame %d: %d rects, %d%% of the screen, %d bytes packed, scroll %d/%d, flags %d%s%s"
              % (time.time() - t0, seq, nrect, area * 100 // (W * H), packedlen, scroll, height, flags,
                 "  (read ahead)" if ahead else "",
                 "" if scrolls == self.scrolls else "  (stale: scrolls %d, mine %d)" % (scrolls, self.scrolls)))
        self.send("ACK %d" % seq)

    def run(self, quiet=1.5, limit=20):
        """Reads messages until nothing has come for `quiet` seconds."""
        t0 = time.time()
        self.sock.settimeout(quiet)
        while time.time() - t0 < limit:
            try:
                self.message(t0)
            except socket.timeout:
                if not self.buf:
                    break
        self.sock.settimeout(30)

    def save(self, name):
        img = Image.frombytes("P", (W, H), bytes(self.pix[self.view * W:(self.view + H) * W]))
        img.putpalette(palette())
        img.save(name)


if __name__ == "__main__":
    args = sys.argv[1:]
    host = args.pop(0) if args and not args[0].isupper() and " " not in args[0] else "127.0.0.1"
    lc = Lc(host)
    for n, cmd in enumerate(["start"] + (args or ["GO en.wikipedia.org/wiki/Macintosh_LC"])):
        print(cmd)
        if cmd.startswith("SCROLL "):
            lc.scroll(int(cmd.split()[1]))
        elif cmd == "CENTER":
            lc.centre()
        elif cmd != "start":
            lc.send(cmd)
        lc.run()
        lc.save("testclient-%d.png" % n)
    print("%d frames, %d KB packed in all" % (lc.frames, lc.packed // 1024))
