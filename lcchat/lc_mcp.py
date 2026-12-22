#!/usr/bin/env python3
"""MCP server (stdio) giving Claude read-only views of the Macintosh LC through LCAgent."""
import base64
import json
import os
import sys
import tempfile
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "lcagent"))
import lc  # noqa: E402

HOST = os.environ.get("LC_HOST", "10.0.0.240")

TOOLS = [
    ("lc_info", "System facts from the Macintosh LC: system version (sysv, hex-coded), processor, RAM, "
                "free memory in bytes (tempfree = free for programs), screen size and depth.", {}),
    ("lc_processes", "Programs running on the LC now. Columns: name, signature, type, memory partition "
                     "size, free bytes inside it, mode flags, 1 if frontmost.", {}),
    ("lc_volumes", "Disks mounted on the LC. Columns: name, volume ref, block size, total blocks, "
                   "free blocks, driver ref, blessed System Folder id.", {}),
    ("lc_list_folder", "List a folder on the LC. Path uses colons and ends with a colon, for example "
                       "'MACINTOSH LC:System Folder:Extensions:'. Columns: D or F, name, type, creator, "
                       "data size, resource size, modified.",
     {"path": {"type": "string", "description": "Mac path ending with a colon"}}),
    ("lc_screenshot", "Take a screenshot of the LC's screen and return it as an image.", {}),
    ("lc_list_pictures", "List the picture files the user has put in the pictures folder beside the "
                         "relay, which lc_show_picture can display.", {}),
    ("lc_show_picture", "Show a picture to the user in a popup window on the Macintosh LC, when the "
                        "reply ends. Either draw it yourself as SVG (kind 'svg': a complete <svg> "
                        "document, about 480x300, bold shapes and large text, since it is reduced to "
                        "256 colours) or show a file from the pictures folder (kind 'file', with the "
                        "file name from lc_list_pictures). Only the last picture of a reply is shown.",
     {"kind": {"type": "string", "enum": ["svg", "file"]},
      "content": {"type": "string", "description": "the SVG document, or the file name"}}),
]

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.environ.get("LC_DATA", HERE)
PICTURES = os.path.join(DATA, "pictures")
OUTBOX = os.path.join(DATA, "outbox")
MAX_W, MAX_H = 480, 300


def mac_palette():
    """The standard Macintosh 8-bit system colours, as a flat RGB list."""
    lv = [255, 204, 153, 102, 51, 0]
    pal = [(r, g, b) for r in lv for g in lv for b in lv][:215]
    ramp = [0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11]
    pal += [(v, 0, 0) for v in ramp] + [(0, v, 0) for v in ramp]
    pal += [(0, 0, v) for v in ramp] + [(v, v, v) for v in ramp] + [(0, 0, 0)]
    return [c for rgb in pal for c in rgb]


def publish_picture(path):
    """Converts an image file to the LC's format and leaves it for the relay to hand over."""
    import subprocess
    from PIL import Image
    try:
        img = Image.open(path)
        img.load()
    except Exception:
        png = os.path.join(tempfile.gettempdir(), "lc-mcp-conv-%d.png" % os.getpid())
        # What Pillow cannot read (SVG above all): rsvg-convert on Linux, sips on a Mac.
        if os.path.exists("/usr/bin/sips"):
            tool = ["/usr/bin/sips", "-s", "format", "png", path, "--out", png]
        else:
            tool = ["rsvg-convert", "-o", png, path]
        try:
            done = subprocess.run(tool, capture_output=True, text=True)
        except OSError:
            raise RuntimeError("no picture converter is installed here")
        if done.returncode != 0 or not os.path.exists(png):
            raise RuntimeError("this file cannot be read as a picture")
        img = Image.open(png)
        img.load()
        os.remove(png)
    img = img.convert("RGBA")
    flat = Image.new("RGB", img.size, (255, 255, 255))
    flat.paste(img, mask=img.split()[3])
    flat.thumbnail((MAX_W, MAX_H))
    w, h = flat.size
    if w % 2:
        w -= 1
        flat = flat.crop((0, 0, w, h))
    pal = Image.new("P", (1, 1))
    pal.putpalette(mac_palette())
    out = flat.quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG)
    os.makedirs(OUTBOX, exist_ok=True)
    tmp = os.path.join(OUTBOX, "picture.tmp")
    with open(tmp, "wb") as f:
        f.write(bytes([w >> 8, w & 255, h >> 8, h & 255]) + out.tobytes())
    os.replace(tmp, os.path.join(OUTBOX, "picture.bin"))
    open(os.path.join(OUTBOX, "pending"), "w").close()
    return "The picture (%d x %d) will open in a window on the Macintosh when this reply ends." % (w, h)


def show_picture(kind, content):
    if kind == "svg":
        if "<svg" not in content:
            raise RuntimeError("content must be a complete SVG document")
        svg = os.path.join(tempfile.gettempdir(), "lc-mcp-%d.svg" % os.getpid())
        with open(svg, "w") as f:
            f.write(content)
        try:
            return publish_picture(svg)
        finally:
            os.remove(svg)
    name = os.path.basename(content)
    path = os.path.join(PICTURES, name)
    if not name or name.startswith(".") or not os.path.isfile(path):
        raise RuntimeError("no such file in the pictures folder; use lc_list_pictures")
    return publish_picture(path)


def agent():
    last = None
    for _ in range(8):
        try:
            return lc.Agent(HOST, timeout=60)
        except OSError as e:
            last = e
            time.sleep(1.5)
    raise RuntimeError("LCAgent on the Macintosh is not answering (%s). It only runs when the Mac is on "
                       "and the front program lets other programs work." % last)


def call(name, args):
    if name == "lc_list_pictures":
        os.makedirs(PICTURES, exist_ok=True)
        names = sorted(n for n in os.listdir(PICTURES) if not n.startswith("."))
        return [{"type": "text", "text": "\n".join(names) or "(the pictures folder is empty)"}]
    if name == "lc_show_picture":
        return [{"type": "text", "text": show_picture(args.get("kind"), args.get("content", ""))}]
    a = agent()
    try:
        if name == "lc_info":
            return [{"type": "text", "text": "\n".join(a.lines("INFO"))}]
        if name == "lc_processes":
            return [{"type": "text", "text": "\n".join(a.lines("PROCS"))}]
        if name == "lc_volumes":
            return [{"type": "text", "text": "\n".join(a.lines("VOLS"))}]
        if name == "lc_list_folder":
            return [{"type": "text", "text": "\n".join(a.lines("LIST", args.get("path", ""))) or "(empty)"}]
        if name == "lc_screenshot":
            w, rows, depth, palette, raw = a.shot()
            path = os.path.join(tempfile.gettempdir(), "lc-mcp-shot-%d.png" % os.getpid())
            lc.write_png(path, w, lc.to_rgb_rows(w, depth, palette, raw))
            data = open(path, "rb").read()
            os.remove(path)
            return [{"type": "image", "data": base64.b64encode(data).decode(), "mimeType": "image/png"},
                    {"type": "text", "text": "%dx%d, %d-bit" % (w, rows, depth)}]
        raise RuntimeError("unknown tool " + name)
    finally:
        a.close()


def main():
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        msg = json.loads(line)
        mid, method = msg.get("id"), msg.get("method")
        if mid is None:
            continue
        if method == "initialize":
            result = {"protocolVersion": msg.get("params", {}).get("protocolVersion", "2024-11-05"),
                      "capabilities": {"tools": {}},
                      "serverInfo": {"name": "lc", "version": "1"}}
        elif method == "tools/list":
            result = {"tools": [{"name": n, "description": d,
                                 "inputSchema": {"type": "object", "properties": p,
                                                 "required": list(p)}} for n, d, p in TOOLS]}
        elif method == "tools/call":
            params = msg.get("params", {})
            try:
                result = {"content": call(params.get("name"), params.get("arguments") or {})}
            except Exception as e:  # reported to the model as a tool error
                result = {"content": [{"type": "text", "text": "error: %s" % e}], "isError": True}
        elif method == "ping":
            result = {}
        else:
            sys.stdout.write(json.dumps({"jsonrpc": "2.0", "id": mid,
                                         "error": {"code": -32601, "message": "unknown method"}}) + "\n")
            sys.stdout.flush()
            continue
        sys.stdout.write(json.dumps({"jsonrpc": "2.0", "id": mid, "result": result}) + "\n")
        sys.stdout.flush()


if __name__ == "__main__":
    main()
