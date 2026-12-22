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
import platform
import socket
import socketserver
import subprocess
import sys
import time

PORT = 6801
# Settings come from the environment when this runs in the container (see ../lcserver);
# the defaults suit running it directly on a computer.
ALLOWED = set(os.environ.get("LC_ALLOWED", "10.0.0.240,127.0.0.1").split(","))
HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.environ.get("LC_DATA", HERE)          # session, pictures, outbox
SESSION_FILE = os.path.join(DATA, "session.txt")
CLAUDE = os.environ.get("LC_CLAUDE", os.path.expanduser("~/.local/bin/claude"))
LC_HOST = os.environ.get("LC_HOST", "10.0.0.240")     # the Macintosh, for the live facts

sys.path.insert(0, os.path.join(HERE, "..", "lcagent"))
import lc  # noqa: E402
STYLE = (
    "The user is typing on a 1990 Macintosh LC with a 512x384 screen, through a small "
    "chat program. Reply in plain text only: no Markdown, no tables, no code fences, "
    "no emoji. Keep replies short unless asked for detail. You have tools that look at "
    "that Macintosh live (system information, running programs, disks, folder listings, "
    "a screenshot); use them when the question is about its current state. You can also "
    "show a picture in a popup window on that Macintosh with lc_show_picture: a drawing "
    "you write as SVG, or a file the user put in the pictures folder beside this relay. Use "
    "it when asked to draw or show something, or when a diagram explains better than text."
)


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


def session_id():
    try:
        return open(SESSION_FILE).read().strip() or None
    except OSError:
        return None


MACHINES = {4: "Macintosh Plus", 5: "Macintosh SE", 6: "Macintosh II", 7: "Macintosh IIx", 8: "Macintosh IIcx",
            9: "Macintosh SE/30", 10: "Macintosh Portable", 11: "Macintosh IIci", 13: "Macintosh IIfx",
            17: "Macintosh Classic", 18: "Macintosh IIsi", 19: "Macintosh LC", 20: "Quadra 900",
            21: "PowerBook 170", 22: "Quadra 700", 23: "Classic II", 24: "PowerBook 100", 25: "PowerBook 140",
            26: "Quadra 950", 27: "Macintosh LC III", 37: "Macintosh LC II"}
PROCESSORS = {1: "68000", 2: "68010", 3: "68020", 4: "68030", 5: "68040"}
FACTS_FOR = 120                 # seconds a reading of the Macintosh is reused
_facts = (0.0, "")
_claude_version = None


def mb(n):
    return "%.1f MB" % (n / 1048576.0)


def mac_facts():
    """What the Macintosh says about itself right now, asked through LCAgent."""
    a = lc.Agent(LC_HOST, timeout=8)
    try:
        info = dict(line.split("=", 1) for line in a.lines("INFO") if "=" in line)
        vols = [v.split("\t") for v in a.lines("VOLS")]
        procs = [p.split("\t") for p in a.lines("PROCS")]
    finally:
        a.close()

    def num(key):
        try:
            return int(info.get(key, ""), 0)
        except ValueError:
            return None

    out = []
    mach, proc, sysv = num("mach"), num("proc"), num("sysv")
    if mach is not None:
        out.append("Model: %s" % MACHINES.get(mach, "machine type %d (Gestalt 'mach')" % mach))
    if proc is not None:
        out.append("Processor: %s, %s" % (PROCESSORS.get(proc, "type %d" % proc),
                                          "with a floating-point unit" if num("fpu") else "no floating-point unit"))
    if sysv is not None:
        out.append("System software: %d.%d.%d" % (sysv >> 8, (sysv >> 4) & 15, sysv & 15))
    if num("ram"):
        out.append("Memory: %s installed, %s free for programs now%s" % (
            mb(num("ram")), mb(num("tempfree") or 0), ", virtual memory on" if num("vm") else ""))
    if num("width"):
        out.append("Screen: %d x %d, %d-bit colour" % (num("width"), num("height") or 0, num("depth") or 0))
    ip = num("ip")
    if ip:
        out.append("Network: address %d.%d.%d.%d, %s" % (ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255,
                                                       "MacTCP" if num("mtcp") else "no MacTCP reported"))
    for v in vols:
        if len(v) >= 5:
            try:
                size, free = int(v[2]) * int(v[3]), int(v[2]) * int(v[4])
            except ValueError:
                continue
            out.append("Disk \"%s\": %s, %s free" % (v[0], mb(size), mb(free)))
    names = [p[0] + (" (in front)" if p[-1] == "1" else "") for p in procs if p and p[0]]
    if names:
        out.append("Running programs: " + ", ".join(names))
    return out


def relay_facts():
    """Where this relay runs: the model is often asked."""
    global _claude_version
    where = "%s %s (%s)" % (platform.system(), platform.release(), platform.machine())
    if os.path.exists("/.dockerenv"):
        where += ", inside a Docker container"
    out = ["This relay runs on a machine named \"%s\": %s" % (socket.gethostname(), where)]
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect((LC_HOST, 9))                      # no packet is sent: this only picks the route
        out.append("The Macintosh reaches it at %s, port %d" % (s.getsockname()[0], PORT))
        s.close()
    except OSError:
        pass
    if _claude_version is None:
        try:
            _claude_version = subprocess.run([CLAUDE, "--version"], capture_output=True, text=True,
                                             timeout=20).stdout.strip()
        except (OSError, subprocess.SubprocessError):
            _claude_version = ""
    if _claude_version:
        out.append("Answers come from the Claude Code command line, version " + _claude_version)
    out.append("Date and time here: " + time.strftime("%A %d %B %Y, %H:%M"))
    return out


def knowledge():
    """Background for the model, gathered when the question arrives instead of written down
    once: the Macintosh's own account of itself, and where this relay runs. A file lc-notes.md
    in the data folder adds what cannot be detected (repairs, quirks, preferences)."""
    global _facts
    now = time.time()
    if now - _facts[0] > FACTS_FOR:
        try:
            mac = "Read from the Macintosh just now, through LCAgent:\n- " + "\n- ".join(mac_facts())
        except Exception as e:  # the chat must go on without them
            mac = ("The Macintosh did not answer LCAgent just now (%s), so nothing is known about its "
                   "current state. LCAgent has to be running there for the tools to work." % e)
            log("live facts failed:", repr(e))
        _facts = (now, mac)
    text = "\n\n" + _facts[1] + "\n\nAbout this relay:\n- " + "\n- ".join(relay_facts())
    try:
        text += "\n\nNotes written by the owner:\n" + open(os.path.join(DATA, "lc-notes.md")).read()
    except OSError:
        pass
    return text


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
