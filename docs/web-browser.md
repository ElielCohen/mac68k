# Web: a web browser for the Mac

"Web" is a System 7 application that browses the modern web from the Macintosh. The page
is not rendered on the Mac. A **gateway** on a modern computer (port 6802) runs a headless
Chromium through Playwright, which does the TLS, JavaScript and layout. The Mac keeps one
connection open. Each time the page's picture changes, the gateway sends the rectangles
that changed, as 8-bit pixels in the Mac's system colours, and the Mac sends back clicks,
typing and scrolling. Nothing is polled: a typed letter appears as soon as the page shows
it, and nothing is sent while nothing moves.

```
Mac: Web app --TCP 6802--> gateway.py --> headless Chromium --> the web
```

| Part | File |
|---|---|
| Mac application (C, Retro68) | `lcagent/src/web.c`, toolbar icons in `lcagent/src/web_icons.h` |
| Its 68020 assembly routines (LZ4 unpacking, row copying) | `lcagent/src/webfast.c` |
| Its resources: `SIZE`, gateway address | `lcagent/src/web.r` |
| Prebuilt application (MacBinary) | `dist/Web.bin` |
| Gateway | `lcweb/gateway.py` |
| Test client for a modern computer | `lcweb/testclient.py` |
| Container with the gateway and the chat relay | `lcserver/` |

## What it needs

On the Mac:

- A 68020 or later processor: the application is compiled with `-m68020`
  (`lcagent/src/CMakeLists.txt`).
- System 7 with MacTCP working ([zuluscsi-setup.md](zuluscsi-setup.md)).
- A memory partition of 1216 KB preferred, 960 KB minimum (`web.r`). The application
  keeps three screens of the page (the one shown, one above and one below, about 155 KB
  each for 492 x 315), a buffer of one more screen for arriving data, and a 48 KB receive
  buffer. Creator code `LCWb`.
- Best with the screen at 256 colours using the standard system palette: the application
  then copies the picture to the screen without translating colours.

On the server:

- Python 3 with `playwright` (pinned to 1.66.1), Pillow, numpy and lz4
  (`requirements.txt`), and Playwright's Chromium.
- Memory: the gateway container uses about 500 MB of RAM with a page open.
  `docker-compose.yml` limits the container to 1.5 GB and gives it 512 MB of shared memory.

## Install

### The Mac application

Build it with the other Mac applications (see [lcagent.md](lcagent.md#build) or
[building.md](building.md)); the result is `lcagent/build/Web.bin`. A prebuilt copy is
`dist/Web.bin`. With [LCAgent](lcagent.md) running, copy it over the network:

```sh
python3 lcagent/lc.py put dist/Web.bin "MACINTOSH LC:Web"
```

The disk name `MACINTOSH LC` is an example; use your own.

**Gateway address.** The application connects to the IPv4 address in its `'STR '`
resource 128, currently `10.0.0.110`, an example to change. If the resource is missing, or
shorter than 7 or longer than 59 characters, it uses `DEFAULT_HOST` in `web.c`, also
`10.0.0.110`. Host names are not resolved. To change it, either edit `web.r` (and
`DEFAULT_HOST`) and rebuild, or open the application with ResEdit and edit `STR ` 128.

### The gateway

**In the container** (recommended): the gateway and the chat relay run together in one
container built from `lcserver/Dockerfile`; see [nas-install.md](nas-install.md).

```sh
docker build -f lcserver/Dockerfile -t lcserver .
```

**Directly on a computer**, from the repository root:

```sh
python3 -m venv venv && venv/bin/pip install -r requirements.txt && venv/bin/playwright install chromium
venv/bin/python lcweb/gateway.py
```

It prints `web gateway listening on port 6802`. Without `LC_DATA` it keeps the browser
profile in `lcweb/profile/` and the zoom level in `lcweb/zoom.txt` (both ignored by git).

### Test without the Mac

`lcweb/testclient.py` plays the Mac's part: it connects, sends commands one after the
other, prints every message it receives and saves the picture after each command as
`testclient-N.png` in the current folder. Run it from an address in `LC_ALLOWED` (by
default the server itself, `127.0.0.1`), with the Python environment above. Connecting
replaces the Mac's connection, if there is one.

```sh
venv/bin/python lcweb/testclient.py "GO en.wikipedia.org" "SCROLL 285" "CENTER" "SCROLL 285"
venv/bin/python lcweb/testclient.py 10.0.0.110 "GO example.com"
```

A first argument that is not a command is the gateway address (default `127.0.0.1`).

## Use

The window fills the screen below the menu bar. On a 512 x 384 screen the page area is
492 x 315 pixels (the width is kept a multiple of 12 and the height a multiple of 3). At the top are seven buttons and the address field; the scroll bar is on
the right. The window title shows the page title.

When it opens, Web shows the gateway's start page, with links to a few sites.

| Control | Effect |
|---|---|
| Back button, File > Back (Command-[) | Previous page. |
| Forward button, File > Forward (Command-]) | Next page. |
| Reload button, File > Reload (Command-R) | Reload the page. |
| Stop button, Command-period | Stops the page loading. |
| Home button, File > Start Page (Command-H) | The start page. |
| Zoom out button, File > Zoom Out (Command-minus) | Smaller text, more of the page. |
| Zoom in button, File > Zoom In (Command-=) | Larger text. |
| File > Open Location (Command-L), or a click in the address field | Edit the address. |
| Return or Enter in the address field | Go to the address, or search for the words typed (up to 380 characters). |
| Click in the page | Clicks at that point in the page. |
| Typing while the address field is not active | Typed into the page at once, key by key. Delete, Escape, Tab, Return and the arrow keys are sent too. |
| Up Arrow / Down Arrow (no text field focused on the page) | Scroll 45 pixels. |
| Page Up / Page Down | Scroll by the page height minus 30 pixels. |
| Space (no text field focused on the page) | Scroll down a page; Shift-Space scrolls up. With a text field focused, Option-Space scrolls and Space types a space. |
| Scroll bar | Scroll. The arrows move 45 pixels and the grey area a page, again and again while the mouse is held; the box jumps to a position when released. |
| Edit > Cut, Copy, Paste, Clear | Work in the address field when it is active, through the system clipboard. |
| File > Quit (Command-Q), or the close box | Quit. |
| Caps Lock down | The title shows, for each frame, the ticks spent receiving, unpacking and drawing, and the bytes received. |

Scrolling moves the picture on the Mac at once. The rows one screen above and one screen
below the window are read ahead while the page is at rest, so a scroll usually shows the
real page straight away; rows that have not arrived yet are white until they do.

Messages in the window title:

| Title | Meaning |
|---|---|
| `Connecting to the gateway` | A connection is being opened. |
| `Cannot reach the gateway on the other computer` | The connection to port 6802 failed. The application tries again every 3 seconds. |
| `Connection to the gateway lost` | The connection closed or a message was not valid. A connection refused by `LC_ALLOWED` shows this too. The application reconnects by itself. |
| `MacTCP could not be opened` | MacTCP is missing or failed. |
| `Not enough memory` | The page buffers could not be allocated. Give the application more memory. |

### What you type in the address field

| Input | The gateway opens |
|---|---|
| Empty, or `about:start` | The start page. |
| Text containing `://` | That URL if it is `http://` or `https://`; a blank page for any other scheme. |
| Text containing a space, or no dot | A DuckDuckGo search for the text. |
| Anything else, for example `en.wikipedia.org` | `https://` followed by the text. |

If a page cannot be opened, the gateway shows a page titled "This page could not be
opened" with the URL and the reason.

### Zoom

Zoom is the number of picture pixels per page pixel: 0.5, 0.6, 0.75 (the default) or
1.0. The gateway lays the page out in a viewport of the picture size divided by the zoom,
so at 0.5 a 492-pixel-wide picture shows a page 984 pixels wide. The level is saved in
`zoom.txt` in the data folder and survives restarts.

## How it works

### One connection

The Mac opens one TCP connection to port 6802 and keeps it. It sends text lines; the
gateway sends binary messages. A new connection replaces the previous one. The gateway is
a single loop: it handles one Mac.

### Mac to gateway

One line each, MacRoman, ending with a line feed:

| Line | Meaning |
|---|---|
| `HELLO <width> <height>` | Start, or start again: the gateway forgets what the Mac holds. The gateway rounds the width down to a multiple of 12 (72..504) and the height to a multiple of 3 (63..342); the Mac does the same before it asks. |
| `GO <text>` | Open an address or search (see [What you type in the address field](#what-you-type-in-the-address-field)). The gateway returns as soon as the answer starts arriving, at most 20 seconds. |
| `CLICK <x> <y>` | Click at that point of the picture; the gateway divides by the zoom. |
| `KEY <characters>` | Type into the page. CR and ETX become Enter; BS Backspace; TAB Tab; ESC Escape; 0x1C to 0x1F the arrow keys Left, Right, Up, Down; DEL Delete. Other control characters are dropped. |
| `SCROLL <dy>` | The Mac **has already moved** its picture by `dy` rows (negative is up); the page follows. Always a multiple of 3. |
| `CENTER` | The Mac has put the shown screen back in the middle of its three-screen buffer. |
| `SCROLLTO <y>` | Scroll the page to `y` picture pixels from the top. |
| `BACK`, `FORWARD`, `RELOAD`, `STOP` | History, reload, stop loading. |
| `ZOOM <1 or -1>` | One zoom step up or down. |
| `ACK <frame number> [ticks...]` | That frame is on the screen. The optional numbers are the ticks the Mac spent receiving, unpacking and drawing it; the gateway logs them when `LC_DEBUG` is set. |

### Gateway to Mac

All numbers are big-endian. Two kinds of message:

**Title**: `W` `T`, address length (1 byte, at most 255), title length (1 byte, at most
60), the address, the title. Both are MacRoman: curly apostrophes and dashes become
ASCII, other characters MacRoman lacks become `?`. The address is empty for the start
page.

**Frame**: `W` `F`, then:

| Size | Field |
|---|---|
| 4 | Frame number. |
| 4 | Scroll position, in picture pixels. |
| 4 | Page height, in picture pixels (at least the window height). |
| 1 | Flags: 1 = the page is still loading; 2 = a text field on the page has the focus; 4 = the rectangles are whole rows that follow one another; 8 = blank the rows read ahead (a new page). |
| 2 | How many `SCROLL` and `CENTER` lines the gateway had taken into account when it made the frame, modulo 65536. |
| 2 | Number of rectangles (at most 200). |
| 4 | Length of the pixels once unpacked. |
| 4 | Length of the LZ4 block. |
| 8 each | The rectangles: x, y (signed), width, height. `y` counts from the top row of the window: negative above it, the window height or more below it. |
| | The rectangles' pixels, one rectangle after the other, packed as one raw LZ4 block (no frame, no stored size). |

Each pixel is one byte, an index into the standard Macintosh 8-bit system colour table
(`clut` 72; `mac_palette()` in `gateway.py` builds the same table).

### Sending only what changed

- Chromium's **screencast** tells the gateway whenever the page's picture changes. The
  gateway reduces it to the window size, turns it into system colours and compares it
  with a model of what the Mac holds. Changed rows are grouped into bands of at most 24
  rows, each narrowed to the columns that differ. A blinking cursor costs a few dozen
  bytes.
- **Flow control.** At most two frames are unacknowledged at a time. While the Mac is
  busy the page keeps changing on the gateway, and the next frame carries the latest
  state, never a backlog. A large change is cut into pieces of about 36,000 pixels, top
  first, so the page appears as it arrives.
- **Idle.** After 4 seconds without a change the screencast is stopped and the page is
  looked at once a second; any command wakes it.
- **Light on the server.** At most 15 pictures a second are taken from the page, however
  fast it animates. Two minutes after the Mac disconnects, the page is replaced by the
  start page, so that nothing keeps running. `docker-compose.yml` gives the container a
  quarter of the normal processor priority when the server is busy, and 1.5 GB of memory.
- A Mac that does not acknowledge a frame for 20 seconds is disconnected.
- **Watchdog.** If the gateway's loop stops coming round for 90 seconds (a browser call
  that never returns), the process logs where it was stuck and ends. In the container the
  start script then stops and Docker's restart policy starts everything again; the Mac
  reconnects by itself.

### Scrolling and reading ahead

The Mac holds three screens of the page in one buffer: the screen shown and, normally,
one above and one below. The gateway keeps a model of the same buffer.

- **Scrolling is local.** The Mac shows another part of its buffer at once and sends
  `SCROLL dy`. No bytes move while the shown part stays inside the buffer; when it would
  leave it, the contents are moved so that the shown part is in the middle again and the
  rows that come in are blank. Half a second after the last scroll the Mac re-centres
  anyway and says `CENTER`. The gateway applies the same rule to its model
  (`Client.scroll` in `gateway.py`, `set_view` in `web.c`), so it always knows which rows
  the Mac has.
- **Frames in flight.** A frame made before the gateway saw a scroll carries an older
  count; the Mac adds up the scrolls done since (it remembers the last 32) and moves the
  frame's rectangles by as much.
- **Reading ahead.** When the page has finished loading, the screen is right and nothing
  has moved for 0.3 second, the gateway captures the rows the Mac lacks below the window,
  then above it, without scrolling the page (`Page.captureScreenshot` beyond the
  viewport), and sends them like any other rows. Screen changes always go first.
- Sizes are multiples of 12 x 3 and scroll steps multiples of 3 rows, because the zooms
  reduce the page by exact ratios (3:4, 3:5, 1:2): rows moved by a multiple of 3 are then
  the very same rows after the move, and rows read ahead match what the page shows once it
  has scrolled there. Pages that change their layout when scrolled (a header that
  shrinks) are corrected by an ordinary frame after the scroll.
- When the address changes, the gateway forgets the rows read ahead and sets flag 8, so
  that the Mac blanks them: a scroll never shows rows of the previous page.

### On the Mac

- Receiving is asynchronous (`TCPRcv` with a 48 KB buffer); packed pixels are received
  straight to the end of the work buffer and unpacked at its start.
- `lz4_unpack` and `copy_rows` are written in 68020 assembly (`webfast.c`, with C
  versions for other processors). The unpacker checks every length against the output:
  damaged data cannot write outside the buffer.
- Frames made of whole rows (flag 4) are unpacked straight into the picture.
- When the window is in front, fully visible, and the screen is in 256 colours with the
  standard palette, pixels are copied straight into screen memory; otherwise through
  `CopyBits`.

### Making the picture

1. The screencast gives the window at full size; the gateway reduces it to the picture
   size (Lanczos) and sharpens it lightly, which keeps small text crisp.
2. Picture areas (images, video, canvases, `<picture>`, and elements with a CSS background
   image, at least 24 x 24 pixels, at most 200 areas) get a 4 x 4 ordered dither. The
   pattern is fixed to the page rather than the screen, so a scrolled picture keeps the
   same dots and its rows still match.
3. The whole image is mapped to the nearest system colour without dithering, so text stays
   sharp.
4. The ten intermediate greys of the system palette are folded onto the six main ones,
   which makes frames about a third smaller.

### The browser

- Chromium runs headless with a persistent profile in `LC_DATA/profile` (cookies and
  sign-ins are kept across restarts), locale `en-US`, and a 15-second default timeout.
- **User agent.** A headless Chromium announces itself as `HeadlessChrome`, and some
  sites then refuse to serve images. The gateway therefore sends Chromium's own user agent
  string with `HeadlessChrome` replaced by `Chrome`. It does nothing else to hide that it
  is automated.
- JavaScript dialogs (alert, confirm, prompt) are accepted automatically.
- A link that opens a new tab or window replaces the page shown. When the shown page
  closes, the most recent remaining page is shown.

## Configuration

| Variable | Used by | Default | Effect |
|---|---|---|---|
| `LC_ALLOWED` | `gateway.py` | `10.0.0.240,127.0.0.1` | Comma-separated client addresses allowed to connect, compared exactly. Others are logged as `refused` and disconnected. The default is the example Mac address plus the local host. |
| `LC_DATA` | `gateway.py` | the `lcweb/` folder | Where the browser profile (`profile/`) and `zoom.txt` are kept. `/data` in the container. |
| `LC_DEBUG` | `gateway.py` | unset | When set, the log also shows which rows each frame carries and how long the Mac took to show it. |
| `LC_HOST`, `LC_CLAUDE` | | | Not used by the gateway; they configure the chat (see [claude-chat.md](claude-chat.md)). |

The port (6802) is a constant in `gateway.py` and `web.c`. The Mac's gateway address is
the `STR ` 128 resource described above. The start page is the `START_PAGE` string in
`gateway.py`.

## Security

- The gateway has no password. Any address in `LC_ALLOWED` can drive the browser. Keep
  that list to the Mac's address and `127.0.0.1`, and use it on a trusted home network
  only. In the container, host networking lets the gateway see the Mac's real address.
- The gateway opens only `http://` and `https://` addresses typed in the address bar; other
  schemes such as `file://` are replaced by a blank page. It does not otherwise restrict
  what it opens: an allowed client can reach any web address the server can reach,
  including devices and admin pages on the local network.
- The profile keeps cookies and sign-ins. Anyone allowed to connect uses those sessions,
  and anyone who can read the data folder can read them.
- Between the Mac and the gateway everything is unencrypted on the local network: page
  pictures, URLs and typed text, passwords included. The gateway's own connections to
  websites use TLS as usual.
- The gateway log records every command with its argument (URLs included), but for `KEY`
  only the number of keys.

## Limits and troubleshooting

- On a Macintosh LC a small change (a typed letter, a cursor) shows in about 0.1 to 0.2
  second; a full screen of new text takes about a second and arrives top first. The
  link carries about 60 KB per second.
- Pages are pictures in 256 colours. Text on the page cannot be selected or copied.
- Only clicks, typing and vertical scrolling reach the page: no hover, right-click, drag,
  mouse wheel or horizontal scrolling. Command-key combinations go to the Mac's menus, not
  to the page.
- There is no code for downloading or uploading files.
- One page at a time; new tabs replace it.
- The title shown is at most 60 characters, the URL at most 255.

| Symptom | Cause and remedy |
|---|---|
| `Cannot reach the gateway on the other computer` | Check the address in `STR ` 128, that the gateway is running (`web gateway listening on port 6802` in its log), and that port 6802 is reachable from the Mac. |
| `Connection to the gateway lost` again and again, and `refused <address>` in the log | The Mac's address is not in `LC_ALLOWED`, or the gateway sees another address (Docker bridge networking instead of host networking). |
| The title stays at `Connecting to the gateway` | The gateway accepted the connection but sends nothing: it is stuck. It restarts by itself after 90 seconds (`stuck for 90 s in: ...` in the log); otherwise restart the container. |
| `frame failed:` or `command failed:` in the log | Chromium failed on that step; the gateway carries on. Try the action again. |
| `Not enough memory` | Raise the application's memory in its Get Info window, or quit other applications. |
| Slow drawing | Set the screen to 256 colours with the standard palette, so the picture is copied without colour translation. Hold Caps Lock to see where the time goes. |
| A page stays incomplete | Press Reload. |
| An application icon is the plain one after copying with LCAgent | The Finder shows new icons after a restart; see [lcagent.md](lcagent.md). |
| Images missing on some sites | See the user-agent note under [The browser](#the-browser). |
