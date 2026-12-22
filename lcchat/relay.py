#!/usr/bin/env python3
"""Relay between the "Claude" app on the Macintosh LC and Claude Code on this Mac.

The LC app connects, sends "ASK <length>\\n" plus the text (MacRoman), and reads the
reply until the connection closes. Each question is passed to the `claude` command
line in print mode; the conversation continues across questions until "/new".

Only the address in ALLOWED may connect. Claude runs here with no built-in tools: it
cannot read files or run commands on this Mac. Its only tools are the read-only views
of the Macintosh LC in lc_mcp.py (system info, programs, disks, folders, screenshot)
and showing a picture on it: an SVG it draws, or a file from the pictures folder here.
"""
import json
import os
import socketserver
import subprocess
import sys
import time

PORT = 6801
# Settings come from the environment when this runs in the container (see ../lcserver);
# the defaults are the MacBook's.
ALLOWED = set(os.environ.get("LC_ALLOWED", "10.0.0.240,127.0.0.1").split(","))
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.environ.get("LC_DATA", HERE)          # session, pictures, outbox
SESSION_FILE = os.path.join(DATA, "session.txt")
CLAUDE = os.environ.get("LC_CLAUDE", os.path.expanduser("~/.local/bin/claude"))
STYLE = (
    "The user is typing on a 1990 Macintosh LC with a 512x384 screen, through a small "
    "chat program. Reply in plain text only: no Markdown, no tables, no code fences, "
    "no emoji. Keep replies short unless asked for detail. You have tools that look at "
    "that Macintosh live (system information, running programs, disks, folder listings, "
    "a screenshot); use them when the question is about its current state. You can also "
    "show a picture in a popup window on that Macintosh with lc_show_picture: a drawing "
    "you write as SVG, or a file the user put in the pictures folder on the MacBook. Use "
    "it when asked to draw or show something, or when a diagram explains better than text."
)


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def session_id():
    try:
        return open(SESSION_FILE).read().strip() or None
    except OSError:
        return None


def knowledge():
    """Notes about the LC, read fresh for every question so edits apply at once. A file
    in the data folder replaces the example that ships with the relay."""
    for folder in (DATA, HERE):
        try:
            return "\n\n" + open(os.path.join(folder, "lc-notes.md")).read()
        except OSError:
            pass
    return ""


LC_TOOLS = ["mcp__lc__lc_info", "mcp__lc__lc_processes", "mcp__lc__lc_volumes",
            "mcp__lc__lc_list_folder", "mcp__lc__lc_screenshot",
            "mcp__lc__lc_list_pictures", "mcp__lc__lc_show_picture"]
TOOL_NOTES = {"lc_screenshot": "looking at the screen", "lc_processes": "checking running programs",
              "lc_info": "reading system information", "lc_volumes": "checking the disks",
              "lc_list_folder": "listing a folder", "lc_list_pictures": "looking for pictures",
              "lc_show_picture": "preparing a picture"}


# The LC tools run with the same Python as this relay, wherever it is installed.
MCP_CONFIG = json.dumps({"mcpServers": {"lc": {"command": sys.executable, "args": [os.path.join(HERE, "lc_mcp.py")]}}})


def ask_claude(text, emit):
    """Runs one question and calls emit(str) with pieces of the reply as they arrive."""
    cmd = [CLAUDE, "-p", text, "--output-format", "stream-json", "--verbose",
           "--include-partial-messages", "--tools", "",
           "--mcp-config", MCP_CONFIG, "--strict-mcp-config",
           "--allowedTools", *LC_TOOLS,
           "--append-system-prompt", STYLE + knowledge()]
    sid = session_id()
    if sid:
        cmd += ["--resume", sid]
    proc = subprocess.Popen(cmd, cwd=DATA, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    sent = 0
    need_break = False
    final = None
    for line in proc.stdout:
        try:
            ev = json.loads(line)
        except ValueError:
            continue
        kind = ev.get("type")
        if kind == "stream_event":
            inner = ev.get("event", {})
            if inner.get("type") == "content_block_start":
                block = inner.get("content_block", {})
                if block.get("type") == "tool_use":
                    note = TOOL_NOTES.get(block.get("name", "").split("__")[-1], "working")
                    emit(("\n" if sent else "") + "[" + note + "...]\n")
                    sent += 1
                    need_break = False
                elif block.get("type") == "text" and sent:
                    need_break = True
            elif inner.get("type") == "content_block_delta":
                delta = inner.get("delta", {})
                if delta.get("type") == "text_delta" and delta.get("text"):
                    if need_break:
                        emit("\n")
                        need_break = False
                    emit(delta["text"])
                    sent += 1
        elif kind == "result":
            final = ev
    proc.wait(timeout=30)
    if final and final.get("session_id"):
        open(SESSION_FILE, "w").write(final["session_id"])
    if not sent:
        if final and final.get("result"):
            emit(final["result"])
        else:
            emit("[relay error] " + (proc.stderr.read().strip() or "no reply")[:400])


def to_mac(text):
    for a, b in (("→", "->"), ("←", "<-"), ("‑", "-"), (" ", " ")):
        text = text.replace(a, b)
    return text.replace("\r\n", "\n").replace("\n", "\r").encode("mac_roman", errors="replace")


class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        peer = self.client_address[0]
        if peer not in ALLOWED:
            log("refused", peer)
            return
        head = self.rfile.readline().decode("ascii", "replace").split()
        if len(head) == 2 and head[0] == "IMG":
            self.send_picture(peer, head[1] == "1")
            return
        if len(head) != 2 or head[0] != "ASK" or not head[1].isdigit():
            return
        text = self.rfile.read(min(int(head[1]), 4000)).decode("mac_roman").replace("\r", "\n").strip()
        log(peer, "asks:", text[:120])
        def emit(piece):
            self.wfile.write(to_mac(piece))
            self.wfile.flush()

        try:
            if text == "/new":
                try:
                    os.remove(SESSION_FILE)
                except OSError:
                    pass
                emit("Started a new conversation.")
            else:
                ask_claude(text, emit)
        except OSError:
            log("client went away")
        except Exception as e:
            log("error", repr(e))
        log("done")


    def send_picture(self, peer, last):
        """IMG 0: the picture not handed over yet. IMG 1: the last picture again."""
        box = os.path.join(DATA, "outbox")
        pending = os.path.join(box, "pending")
        data = b"\0\0\0\0"
        if last or os.path.exists(pending):
            try:
                data = open(os.path.join(box, "picture.bin"), "rb").read()
                log(peer, "picture sent,", len(data), "bytes")
            except OSError:
                pass
        try:
            os.remove(pending)
        except OSError:
            pass
        try:
            self.wfile.write(data)
        except OSError:
            pass


class Server(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True


if __name__ == "__main__":
    log("relay listening on port", PORT)
    Server(("0.0.0.0", PORT), Handler).serve_forever()
