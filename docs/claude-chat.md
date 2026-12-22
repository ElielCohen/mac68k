# Claude chat: a Claude client for the Mac

"Claude" is a System 7 application that lets you chat with Claude from the Macintosh. The
Mac cannot do modern TLS, so it does not talk to Anthropic directly: it sends each message
over plain TCP to a **relay** on a modern computer (port 6801). The relay runs the Claude
Code command line (`claude -p`) and streams the answer back. The model also gets a few
tools that look at the Mac through [LCAgent](lcagent.md) and can show a picture in a
window on the Mac.

```
Mac: Claude app --TCP 6801--> relay.py --> claude -p --> Anthropic
                                             |
                                             +--> lc_mcp.py --TCP 6800--> Mac: LCAgent
```

| Part | File |
|---|---|
| Mac application (C, Retro68) | `lcagent/src/claude.c` |
| Its resources: `SIZE`, relay address | `lcagent/src/claude.r` |
| Prebuilt application (MacBinary) | `dist/Claude.bin` |
| Relay | `lcchat/relay.py` |
| Tools given to the model (MCP server over stdio) | `lcchat/lc_mcp.py` |
| Background given to the model | gathered live by `lcchat/relay.py`; optional owner's notes in `lc-notes.md` (template: `lcchat/lc-notes.example.md`) |
| Container with the relay and the web gateway | `lcserver/` |

## What it needs

On the Mac:

- System 7 with MacTCP working ([zuluscsi-setup.md](zuluscsi-setup.md)).
- A memory partition of 560 KB preferred, 400 KB minimum (`claude.r`). Creator code
  `Clde`.
- [LCAgent](lcagent.md) running, for the model's tools only. The chat itself works
  without it; the tools then report that LCAgent is not answering.

On the server (the computer running the relay):

- Python 3 with Pillow (pictures).
- The Claude Code command line, signed in through the environment:
  `CLAUDE_CODE_OAUTH_TOKEN` (a token made with `claude setup-token`) or
  `ANTHROPIC_API_KEY`. On a Mac the relay can also use an already logged-in `claude` at
  `~/.local/bin/claude`.
- To show SVG drawings: `rsvg-convert` (Linux, included in the container) or `sips`
  (macOS). Other picture formats are read by Pillow.
- A network path to the Mac in both directions: the Mac connects to port 6801 on the
  server, and the tools connect to port 6800 on the Mac.

## Install

### The Mac application

Build it with the other Mac applications (see [lcagent.md](lcagent.md#build) or
[building.md](building.md)); the result is `lcagent/build/Claude.bin`. A prebuilt copy is
`dist/Claude.bin`. With LCAgent running, copy it over the network:

```sh
python3 lcagent/lc.py put dist/Claude.bin "MACINTOSH LC:Claude"
```

The disk name `MACINTOSH LC` is an example; use your own.

**Relay address.** The application connects to the IPv4 address in its `'STR '` resource
128, currently `10.0.0.110`, an example to change. If the resource is missing, or shorter
than 7 or longer than 59 characters, it uses `DEFAULT_HOST` in `claude.c`, also
`10.0.0.110`. Host names are not resolved: it must be a dotted address. To change it,
either edit `claude.r` (and `DEFAULT_HOST`) and rebuild, or open the application with
ResEdit and edit `STR ` 128.

### The relay

**In the container** (recommended): the relay and the web gateway run together in one
container built from `lcserver/Dockerfile`. Installing it on a NAS or any Docker host is
described in [nas-install.md](nas-install.md). In short:

```sh
docker build -f lcserver/Dockerfile -t lcserver .
cp lcserver/env.example lcserver/.env      # then put the token or API key in .env
```

and start it with `lcserver/docker-compose.yml`. The container starts as root only to make
the data folder writable, then runs both helpers as the user `lc`. If either helper stops,
the container stops and the restart policy starts it again. At start it prints a warning
if neither `CLAUDE_CODE_OAUTH_TOKEN` nor `ANTHROPIC_API_KEY` is set.

**Directly on a computer**, from the repository root:

```sh
python3 -m venv venv && venv/bin/pip install -r requirements.txt && venv/bin/playwright install chromium
venv/bin/python lcchat/relay.py
```

It prints `relay listening on port 6801`. Without `LC_DATA` it keeps its state in
`lcchat/` (`session.txt`, `pictures/`, `outbox/`, all ignored by git).

## Use

Start "Claude" on the Mac. The window shows the relay address it uses, then the
transcript above a two-line input field. Type a message and press Return.

| Control | Effect |
|---|---|
| Return or Enter | Sends the input field (up to 1000 characters). |
| Command-period | Stops the reply being received (shows `[stopped]`), or stops a picture download. |
| Command-Up Arrow / Command-Down Arrow | Scrolls the transcript 8 lines. |
| Page Up / Page Down | Scrolls the transcript 16 lines. |
| Scroll bar | Scrolls the transcript. |
| File > New Conversation (Command-N) | Sends `/new`: the relay forgets the conversation and replies `Started a new conversation.` |
| File > Show Last Picture (Command-P) | Shows the last picture again. |
| File > Quit (Command-Q), or the window's close box | Quits. |
| Edit > Cut, Copy, Paste, Clear | Work in the input field, through the system clipboard. Undo works only in desk accessories. |
| Click in the picture window, or any key without Command | Closes the picture window. |

While waiting for the first words of a reply, a dot appears every second (60 at most).
Lines like `[looking at the screen...]` show the model using a tool. After each reply the
application asks the relay whether a new picture is waiting, and if so opens it in a
centred window named "Picture", drawn as it arrives.

The transcript keeps about the last 24,000 to 28,000 characters; older text is removed.

Messages in the transcript:

| Message | Meaning |
|---|---|
| `[cannot reach the relay on the other computer - is it running?]` | The connection to port 6801 failed (wrong address, relay not running, or the relay host unreachable). |
| `[no reply]` | The relay closed the connection without sending anything. This includes a refused connection from an address not in `LC_ALLOWED`. |
| `[relay error] ...` | The `claude` command produced no answer; the text is the start of its error output. A sign-in problem appears here. |
| `[send failed]` | The message could not be sent. |
| `[stopped]` | Command-period was pressed. |
| `[MacTCP could not be opened]`, `[MacTCP is not available]` | MacTCP is missing or failed at start. |
| `[there is no picture to show]`, `[could not get the picture]` | Show Last Picture found nothing, or the transfer failed. |
| `[not enough memory for the picture]` | The picture does not fit in the application's memory. |
| `[picture stopped]` | The picture download was interrupted. |

## What the model can see and do

The relay runs `claude` with all built-in tools switched off (`--tools ""`), only its own
MCP server (`--strict-mcp-config`), and only these seven tools allowed. They are
implemented in `lcchat/lc_mcp.py`, which runs on the relay host with the relay's Python.

| Tool | What it does | How |
|---|---|---|
| `lc_info` | System facts: system version, processor, RAM, free memory, screen size and depth. | LCAgent `INFO` |
| `lc_processes` | Running programs and which one is in front. | LCAgent `PROCS` |
| `lc_volumes` | Mounted disks and free space. | LCAgent `VOLS` |
| `lc_list_folder` | Lists a folder on the Mac (path with colons, ending with a colon). | LCAgent `LIST` |
| `lc_screenshot` | Returns the Mac's screen as a PNG image. | LCAgent `SHOT` |
| `lc_list_pictures` | Lists the files in the server's pictures folder. | reads `LC_DATA/pictures` |
| `lc_show_picture` | Shows a picture on the Mac when the reply ends: an SVG document the model writes (`kind: svg`), or a file from the pictures folder (`kind: file`). Only the last picture of a reply is shown. | writes `LC_DATA/outbox` |

Each LCAgent tool opens its own connection to `LC_HOST` port 6800, retrying up to 8
times 1.5 seconds apart, and reports `LCAgent on the Macintosh is not answering` if none
succeeds.

The model **cannot**:

- read or write files on the server, or run commands there (no built-in tools);
- browse the web or search;
- change anything on the Mac: no file writes, no launching, clicking or typing. The tools
  use only LCAgent's reading commands, even though LCAgent itself accepts more.

It **can** see the Mac's screen, process list, disks and any folder listing, and it can
make a picture file in the outbox. For `kind: file` only a plain file name inside the
pictures folder is accepted (the directory part is stripped; hidden files are refused).

Every message, the notes, and every tool result, screenshots included, are sent to
Anthropic as part of the conversation.

### Instructions and notes given to the model

The relay appends a fixed instruction to the system prompt: the user is on a 1990
Macintosh LC with a 512 x 384 screen; reply in plain text without Markdown, tables, code
fences or emoji; keep replies short; use the tools for questions about the Mac's current
state; use `lc_show_picture` to draw or show something.

It then appends background gathered when the question arrives, so that nothing has to be
written down and kept up to date:

| Block | Source | Contents |
|---|---|---|
| The Macintosh now | LCAgent (`INFO`, `VOLS`, `PROCS`), reused for 2 minutes | Model, processor and floating-point unit, system version, memory installed and free, screen, network address, each disk with its size and free space, running programs and which is in front |
| The relay | The machine it runs on | Host name, operating system and processor type, whether it is in a Docker container, the address and port the Mac reaches it at, the Claude Code version, the date and time |
| Owner's notes | `lc-notes.md` in the data folder (`LC_DATA`), if present | Only what cannot be detected: repairs, quirks, what is on which disk, preferences. Start from `lcchat/lc-notes.example.md` |

If LCAgent does not answer, the model is told so instead of being given stale values. The
notes file is read again for every message, so edits apply at once; in the container it is
`data/lc-notes.md` next to the compose file and needs no rebuild.

## How it works

### Asking: `ASK`

Each message uses its own TCP connection to port 6801.

1. The Mac sends `ASK <length>\n` (length in decimal, ASCII), then `<length>` bytes of
   text in MacRoman.
2. The relay reads at most 4000 bytes of it, turns CR into LF and trims spaces.
3. If the text is `/new`, the relay deletes `session.txt` and replies
   `Started a new conversation.`
4. Otherwise it runs, in the data folder:

   ```
   claude -p <text> --output-format stream-json --verbose --include-partial-messages
          --tools "" --mcp-config <lc server> --strict-mcp-config
          --allowedTools <the seven tools> --append-system-prompt <instruction + notes>
          [--resume <session id>]
   ```

5. Text deltas from the stream are sent to the Mac as they arrive. When a tool call
   starts, the relay sends a line such as `[checking running programs...]`. When text
   follows a tool call, a line break is inserted first.
6. The reply is MacRoman with CR line ends. Arrows become `->` and `<-`; other characters
   MacRoman cannot encode become `?`.
7. The relay closes the connection; that is the end of the reply.
8. The session ID from the final result is saved in `session.txt`, and the next question
   is sent with `--resume`, so the conversation continues until `/new`.

If no text was streamed, the relay sends the final result text instead, or
`[relay error]` followed by the first 400 characters of the command's error output.

There is one conversation per relay, shared by every allowed client.

### Pictures: `IMG`

After every reply (and after `/new`) the Mac opens a new connection and sends `IMG 0\n`;
File > Show Last Picture sends `IMG 1\n`.

| Request | Relay answer |
|---|---|
| `IMG 0` | The picture in `outbox/picture.bin` if `outbox/pending` exists, then deletes `pending`; otherwise 4 zero bytes. |
| `IMG 1` | `outbox/picture.bin` whether or not it was already shown; 4 zero bytes if there is none. |

Picture format:

| Bytes | Content |
|---|---|
| 2 | Width, big-endian. Even, 1 to 512. |
| 2 | Height, big-endian. 1 to 342. |
| width × height | One byte per pixel, row by row: an index into the standard Macintosh 8-bit system colour table (`clut` 72). |

The Mac treats a zero, odd or too large size as "no picture".

`lc_show_picture` produces this file: it renders SVG with `rsvg-convert` or `sips`,
otherwise opens the file with Pillow; flattens transparency onto white; reduces the
picture to fit 480 x 300; makes the width even; maps it to the system palette with
Floyd-Steinberg dithering; writes `picture.bin` and creates `pending`.

## Configuration

| Variable | Used by | Default | Effect |
|---|---|---|---|
| `LC_ALLOWED` | `relay.py` | `10.0.0.240,127.0.0.1` | Comma-separated client addresses allowed to connect, compared exactly. Others are logged as `refused` and disconnected. The default is the example Mac address plus the local host. |
| `LC_DATA` | `relay.py`, `lc_mcp.py` | the `lcchat/` folder | Where `session.txt`, `pictures/` and `outbox/` are kept. `/data` in the container. |
| `LC_CLAUDE` | `relay.py` | `~/.local/bin/claude` | Path of the `claude` command. `/usr/local/bin/claude` in the container. |
| `LC_HOST` | `lc_mcp.py` | `10.0.0.240` | Address of the Mac, where the tools reach LCAgent. |
| `CLAUDE_CODE_OAUTH_TOKEN` or `ANTHROPIC_API_KEY` | `claude` | none | Sign-in. In the container they come from `lcserver/.env` (see `lcserver/env.example`). Keep that file out of git. |

The relay's port (6801) is a constant in `relay.py` and `claude.c`. The Mac's relay
address is the `STR ` 128 resource described above.

## Security

- The relay has no password. Any address in `LC_ALLOWED` can send messages, which are
  answered with your Claude subscription or API key, and can read the shared conversation
  by continuing it. Keep `LC_ALLOWED` to the Mac's address and `127.0.0.1`, and use it on a
  trusted home network only.
- The address check needs the relay to see the Mac's real address. In the container this
  is why `docker-compose.yml` uses host networking.
- Traffic between the Mac and the relay is plain text on the local network.
- What the model can and cannot do is listed under
  [What the model can see and do](#what-the-model-can-see-and-do). Its view of the Mac
  depends on LCAgent, which itself has no protection (see
  [lcagent.md](lcagent.md#security)).
- Do not commit `.env`, `session.txt`, or the `pictures/` and `outbox/` folders; the
  repository's `.gitignore` already excludes them.

## Limits and troubleshooting

| Symptom | Cause and remedy |
|---|---|
| `[cannot reach the relay ...]` | Check the address in `STR ` 128, that the relay is running (`relay listening on port 6801` in its log), and that port 6801 is reachable from the Mac. |
| `[no reply]` and `refused <address>` in the relay log | The Mac's address is not in `LC_ALLOWED`, or the relay sees another address (for example through Docker's bridge network instead of host networking). |
| `[relay error]` mentioning sign-in or authentication | Set `CLAUDE_CODE_OAUTH_TOKEN` or `ANTHROPIC_API_KEY`, or check `LC_CLAUDE` points at a signed-in `claude`. |
| The model says LCAgent is not answering | LCAgent is not running on the Mac, `LC_HOST` is wrong, or another client holds LCAgent's single connection. |
| A long message is cut | The application sends at most 1000 characters; the relay reads at most 4000 bytes. |
| No picture appears | Only the last picture of a reply is shown, after the reply ends. Use File > Show Last Picture to see it again. |
| An SVG cannot be shown | Neither `rsvg-convert` nor `sips` is installed on the relay host. |
| Command-period does not end the work on the server | Stopping closes the connection; the relay logs `client went away` but does not stop the `claude` process itself. |
