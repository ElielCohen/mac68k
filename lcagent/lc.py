#!/usr/bin/env python3
"""Client for LCAgent, the remote-control agent running on the Macintosh LC.

Usage: lc.py [--host 10.0.0.240] <command> [args]

  ping | info | vols | procs
  ls <mac path>                     e.g. "Logiciels:Jeux:"
  get <mac path> <local file>       data fork (add --rsrc for the resource fork)
  put <local file> <mac path>       a MacBinary .bin is unpacked into both forks
  rm | mkdir <mac path>             rename <mac path> <new name>
  launch <mac path>                 start an application
  shot [out.png]                    screenshot to PNG
  click <x> <y> [count]             move <x> <y>
  key <char> [mods]                 mods: c=command s=shift o=option k=control
  type <text>
  quitapp <4-char signature>        ask an application to quit
  front <4-char signature>
  restart | shutdown                at once, through the Shutdown Manager: open documents are not saved
  icon <mac path>                   enter an application's icons in the desktop database (put does it too)
  slots | mv <mac path> <mac folder> | tone [n] [m] | vol [level] | bless <folder> | startup <disk>
  update <LCAgent.bin> [mac folder] upload a new agent, switch to it, keep the name LCAgent
"""
import argparse
import socket
import struct
import sys
import time
import zlib

PORT = 6800


class Agent:
    def __init__(self, host, timeout=60):
        self.sock = socket.create_connection((host, PORT), timeout=timeout)
        self.buf = b""

    def close(self):
        self.sock.close()

    def _fill(self):
        chunk = self.sock.recv(65536)
        if not chunk:
            raise ConnectionError("agent closed the connection")
        self.buf += chunk

    def read_line(self):
        while b"\n" not in self.buf:
            self._fill()
        line, self.buf = self.buf.split(b"\n", 1)
        return line

    def read_exact(self, n):
        while len(self.buf) < n:
            self._fill()
        data, self.buf = self.buf[:n], self.buf[n:]
        return data

    def send(self, *fields, payload=b""):
        parts = [f if isinstance(f, bytes) else str(f).encode("mac_roman") for f in fields]
        self.sock.sendall(b"\t".join(parts) + b"\n" + payload)

    def reply(self):
        line = self.read_line()
        if not line.startswith(b"OK"):
            raise RuntimeError(line.decode("mac_roman"))
        return line[2:].strip().split()

    def call(self, *fields, payload=b""):
        self.send(*fields, payload=payload)
        return self.reply()

    def lines(self, *fields):
        self.call(*fields)
        out = []
        while True:
            line = self.read_line()
            if line == b".":
                return out
            out.append(line.decode("mac_roman"))

    # ---- files ----
    def get(self, path, fork="d"):
        size = int(self.call("GET", path, fork)[0])
        return self.read_exact(size)

    def put(self, path, data, fork="d", ftype=0, creator=0):
        self.call("PUT", path, fork, len(data), hex(ftype), hex(creator), payload=data)

    def put_macbinary(self, path, blob):
        name_len = blob[1]
        if blob[0] != 0 or blob[74] != 0 or not 1 <= name_len <= 63:
            raise ValueError("not a MacBinary file")
        ftype, creator = struct.unpack(">II", blob[65:73])
        dlen, rlen = struct.unpack(">II", blob[83:91])
        data = blob[128:128 + dlen]
        roff = 128 + ((dlen + 127) // 128) * 128
        rsrc = blob[roff:roff + rlen]
        self.put(path, data, "d", ftype, creator)
        self.put(path, rsrc, "r", ftype, creator)
        return ftype, creator, dlen, rlen

    # ---- screen ----
    def shot(self):
        w, rows, depth, rowbytes, colors, _y0 = map(int, self.call("SHOT", 0, 0))
        palette = self.read_exact(colors * 3)
        raw = []
        for _ in range(rows):
            (n,) = struct.unpack(">H", self.read_exact(2))
            raw.append(unpackbits(self.read_exact(n), rowbytes))
        return w, rows, depth, palette, raw


def unpackbits(data, expected):
    out = bytearray()
    i = 0
    while i < len(data):
        n = data[i]
        i += 1
        if n < 128:
            out += data[i:i + n + 1]
            i += n + 1
        elif n > 128:
            out += bytes([data[i]]) * (257 - n)
            i += 1
    return bytes(out[:expected]).ljust(expected, b"\0")


def to_rgb_rows(w, depth, palette, raw):
    rows = []
    for line in raw:
        px = bytearray()
        if depth <= 8:
            per = 8 // depth
            mask = (1 << depth) - 1
            for x in range(w):
                byte = line[x // per]
                idx = (byte >> (8 - depth * (x % per + 1))) & mask
                if palette:
                    px += palette[idx * 3:idx * 3 + 3]
                else:
                    v = 0 if idx else 255
                    px += bytes((v, v, v))
        elif depth == 16:
            for x in range(w):
                (v,) = struct.unpack(">H", line[x * 2:x * 2 + 2])
                px += bytes((((v >> 10) & 31) << 3, ((v >> 5) & 31) << 3, (v & 31) << 3))
        else:
            for x in range(w):
                px += line[x * 4 + 1:x * 4 + 4]
        rows.append(bytes(px))
    return rows


def write_png(path, w, rows):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    raw = b"".join(b"\0" + r for r in rows)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, len(rows), 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def sig(text):
    return hex(struct.unpack(">I", text.encode("mac_roman").ljust(4)[:4])[0])


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", default="10.0.0.240")
    ap.add_argument("--rsrc", action="store_true")
    ap.add_argument("cmd")
    ap.add_argument("args", nargs="*")
    o = ap.parse_args()
    a = Agent(o.host)
    c, args = o.cmd, o.args
    t0 = time.time()
    if c == "ping":
        print(" ".join(x.decode() for x in a.call("PING")))
    elif c in ("info", "vols", "procs", "slots"):
        print("\n".join(a.lines(c.upper())))
    elif c == "ls":
        print("\n".join(a.lines("LIST", args[0])))
    elif c == "get":
        data = a.get(args[0], "r" if o.rsrc else "d")
        open(args[1], "wb").write(data)
        print(f"{len(data)} bytes")
    elif c == "put":
        blob = open(args[0], "rb").read()
        if args[0].endswith(".bin"):
            print("MacBinary type/creator/data/rsrc:", a.put_macbinary(args[1], blob))
        else:
            a.put(args[1], blob, "r" if o.rsrc else "d")
            print(f"{len(blob)} bytes")
    elif c == "rm":
        a.call("DEL", args[0])
    elif c == "mv":
        a.call("MVFILE", args[0], args[1])
    elif c == "tone":
        a.sock.settimeout(200)
        a.call("TONE", args[0] if args else 10, args[1] if len(args) > 1 else 0)
    elif c == "vol":
        print(" ".join(x.decode() for x in a.call("VOL", *args)))
    elif c in ("bless", "startup"):
        print(" ".join(x.decode() for x in a.call(c.upper(), *args)))
    elif c == "icon":
        print(" ".join(x.decode() for x in a.call("ICON", args[0])))
    elif c == "mkdir":
        a.call("MKDIR", args[0])
    elif c == "rename":
        a.call("RENAME", args[0], args[1])
    elif c == "launch":
        a.call("LAUNCH", args[0])
    elif c == "shot":
        w, rows, depth, palette, raw = a.shot()
        out = args[0] if args else "lc-screen.png"
        write_png(out, w, to_rgb_rows(w, depth, palette, raw))
        print(f"{out}: {w}x{rows} depth {depth}")
    elif c == "click":
        a.call("CLICK", args[0], args[1], args[2] if len(args) > 2 else 1)
    elif c == "move":
        a.call("MOVE", args[0], args[1])
    elif c == "key":
        mods = sum({"c": 1, "s": 2, "o": 4, "k": 8}[m] for m in (args[1] if len(args) > 1 else ""))
        ch = {"return": 13, "esc": 27, "tab": 9, "space": 32, "delete": 8}.get(args[0])
        a.call("KEY", ch if ch is not None else args[0].encode("mac_roman")[0], 0, mods)
    elif c == "type":
        a.call("TYPE", args[0])
    elif c == "quitapp":
        a.call("AEVT", sig(args[0]), sig("aevt"), sig("quit"))
    elif c == "front":
        a.call("FRONT", sig(args[0]))
    elif c == "restart":
        a.call("REBOOT")
    elif c == "shutdown":
        a.call("REBOOT", "off")
    elif c == "update":
        # One copy only, always named LCAgent: upload beside it, switch, then swap names.
        home = args[1] if len(args) > 1 else "MACINTOSH LC:System Folder:Startup Items:"
        try:
            a.call("DEL", home + "LCAgent.new")
        except RuntimeError:
            pass
        a.put_macbinary(home + "LCAgent.new", open(args[0], "rb").read())
        a.call("RELAUNCH", home + "LCAgent.new")
        a.close()
        for _ in range(12):
            time.sleep(5)
            try:
                a = Agent(o.host, timeout=10)
                break
            except OSError:
                a = None
        if a is None:
            sys.exit("new agent did not come up; start LCAgent.new by hand on the LC")
        print("running:", " ".join(x.decode() for x in a.call("PING")))
        a.call("DEL", home + "LCAgent")
        a.call("RENAME", home + "LCAgent.new", "LCAgent")
    else:
        sys.exit(f"unknown command: {c}")
    print(f"[{time.time() - t0:.2f}s]", file=sys.stderr)
    a.close()


if __name__ == "__main__":
    main()
