# Web: a web browser for the Mac

"Web" is a System 7 application that browses the modern web from the Macintosh. The page
is not rendered on the Mac. A **gateway** on a modern computer (port 6802) runs a headless
Chromium through Playwright, which does the TLS, JavaScript and layout. The gateway sends
the visible part of the page to the Mac as an 8-bit picture in the Mac's system colours,
and the Mac sends back clicks, typing and scrolling.

```
Mac: Web app --TCP 6802--> gateway.py --> headless Chromium --> the web
```

| Part | File |
|---|---|
| Mac application (C, Retro68) | `lcagent/src/web.c`, toolbar icons in `lcagent/src/web_icons.h` |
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
- A memory partition of 800 KB preferred, 520 KB minimum (`web.r`). The page picture
  needs three buffers of width × height bytes (about 156 KB each for 494 x 317); the third
  one, for reading ahead, is optional. Creator code `LCWb`.
- Best with the screen at 256 colours using the standard system palette: the application
  then copies the picture to the screen without translating colours.

On the server:

- Python 3 with `playwright` (pinned to 1.66.1), Pillow, numpy and lz4
  (`requirements.txt`), and Playwright's Chromium.
- Memory: the gateway container uses about 500 MB of RAM with a page open.
  `docker-compose.yml` limits the container to 2 GB and gives it 512 MB of shared memory.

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

`lcweb/testclient.py` sends one command and saves the frame as a PNG. Run it from an
address in `LC_ALLOWED` (by default the server itself, `127.0.0.1`), with the Python
environment above:

```sh
venv/bin/python lcweb/testclient.py "GO en.wikipedia.org" page.png
venv/bin/python lcweb/testclient.py "SCROLL 300" page2.png 10.0.0.110
```

The third argument is the gateway address (default `127.0.0.1`). It asks for a 494 x 320
frame with frame number 0, so the whole picture is sent, and prints the time taken, the
size in bytes, the scroll position, the page height, the URL and the title.

## Use

The window fills the screen below the menu bar. On a 512 x 384 screen the page area is
494 x 317 pixels. At the top are seven buttons and the address field; the scroll bar is on
the right. The window title shows the page title.

When it opens, Web shows the gateway's start page, with links to a few sites.

| Control | Effect |
|---|---|
| Back button, File > Back (Command-[) | Previous page. |
| Forward button, File > Forward (Command-]) | Next page. |
| Reload button, File > Reload (Command-R) | Reload the page. |
| Stop button, Command-period | Stop waiting for the current frame. The gateway still finishes the command. |
| Home button, File > Start Page (Command-H) | The start page. |
| Zoom out button, File > Zoom Out (Command-minus) | Smaller text, more of the page. |
| Zoom in button, File > Zoom In (Command-=) | Larger text. |
| File > Open Location (Command-L), or a click in the address field | Edit the address. |
| Return or Enter in the address field | Go to the address, or search for the words typed (up to 380 characters). |
| Click in the page | Clicks at that point in the page. |
| Typing while the address field is not active | Typed into the page. Keys are collected and sent together after a pause of about 2/3 second, after more than 150 characters, or at once after Return, Enter or Tab. Delete, Escape and the arrow keys Left and Right are sent too. |
| Up Arrow / Down Arrow (address field not active) | Scroll 64 pixels. |
| Page Up / Page Down | Scroll by the page height minus 32 pixels. |
| Space (no keys waiting, and no text field focused on the page) | Scroll down a page; Shift-Space scrolls up. With a text field focused, Option-Space scrolls and Space types a space. |
| Scroll bar | Scroll; the new position is sent when the mouse is released. The arrows move 48 pixels, the grey area a page. |
| Edit > Cut, Copy, Paste, Clear | Work in the address field when it is active, through the system clipboard. |
| File > Quit (Command-Q), or the close box | Quit. |
| Caps Lock down | The title shows timings in ticks instead of the page title: total, receiving, unpacking, drawing. |

Messages in the window title:

| Title | Meaning |
|---|---|
| `Cannot reach the gateway on the other computer` | The connection to port 6802 failed. |
| `No answer from the gateway` | The connection closed, or the frame was not valid for this window size. A connection refused by `LC_ALLOWED` shows this too. |
| `MacTCP could not be opened`, `MacTCP is not available` | MacTCP is missing or failed. |
| `Not enough memory` | The page buffers could not be allocated. Give the application more memory. |

### What you type in the address field

| Input | The gateway opens |
|---|---|
| Empty, or `about:start` | The start page. |
| Text containing `://`, or starting with `about:` | That URL as it is. |
| Text containing a space, or no dot | A DuckDuckGo search for the text. |
| Anything else, for example `en.wikipedia.org` | `https://` followed by the text. |

If a page cannot be opened, the gateway shows a page titled "This page could not be
opened" with the URL and the reason.

### Zoom

Zoom is the number of picture pixels per page pixel: 0.5, 0.6, 0.75 (the default) or
1.0. The gateway lays the page out in a viewport of the picture size divided by the zoom,
so at 0.5 a 494-pixel-wide picture shows a page 988 pixels wide. The level is saved in
`zoom.txt` in the data folder and survives restarts.

## How it works

### Connections

Each command uses its own TCP connection to port 6802: the Mac sends one line, the gateway
sends one frame and closes. The gateway handles one request at a time, with a 30-second
socket timeout.

### Request

```
<width> <height> <last frame number> <COMMAND> [argument]\n
```

| Field | Content |
|---|---|
| width, height | The page area in pixels, decimal. The gateway forces the width to 64..512 and even, the height to 64..342. The Mac rejects a frame whose size differs from what it asked. |
| last frame number | The number of the complete frame the Mac holds, or 0 if it holds none (the Mac sets it to 0 while a frame is arriving, so an interrupted frame is followed by a complete one). |
| COMMAND, argument | See below. Everything after the command name and one space is the argument. |

The line is MacRoman, at most 2048 bytes.

| Command | Argument | Gateway action |
|---|---|---|
| `GO` | URL or search words | Opens it (see [What you type in the address field](#what-you-type-in-the-address-field)). Waits for `DOMContentLoaded`, at most 20 seconds. |
| `CLICK` | `x y` | Clicks at that point. Coordinates are picture pixels in the page area; the gateway divides them by the zoom. |
| `TYPE` | text | Types the text into the page. CR and ETX (Return, Enter) become Enter; BS Backspace; TAB Tab; ESC Escape; 0x1C to 0x1F the arrow keys Left, Right, Up, Down; DEL Delete. Other control characters are dropped. |
| `SCROLL` | `dy` | Scrolls by `dy` picture pixels (negative is up). |
| `SCROLLTO` | `y` | Scrolls to `y` picture pixels from the top. |
| `BACK`, `FORWARD`, `RELOAD` | | History and reload. |
| `ZOOM` | `1` or `-1` | One zoom step up (positive) or down. |
| `FRAME` | | Nothing: just the current frame. |
| `PEEK` | `dy` | The frame `dy` pixels further down, captured without scrolling the page. |

Before every command the gateway sets the viewport to width / zoom by height / zoom page
pixels if it differs. After a page load, click, typing or history step it waits for
`DOMContentLoaded` (at most 15 seconds) and 150 ms more, then marks the page for 3 more
frames ("come back for more"); after a scroll, for 1.

### Frame

The reply is a 29-byte header, then variable data. All numbers are big-endian.

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | Magic `WE`. |
| 2 | 2 | Width. |
| 4 | 2 | Height. |
| 6 | 4 | Scroll position, in picture pixels. |
| 10 | 4 | Page height, in picture pixels (at least the frame height). |
| 14 | 2 | URL length (at most 255; 0 for `about:` pages). |
| 16 | 2 | Title length (at most 60). |
| 18 | 2 | Shift, signed: the rows to move the Mac's previous picture by before applying the changed rows. Row `y` of the moved picture is the old row `y + shift`. Its absolute value is always less than the height. |
| 20 | 4 | Frame number. |
| 24 | 1 | Flags: bit 0 = come back for more (the page is still loading or settling); bit 1 = a text field on the page has the focus. |
| 25 | 4 | Length of the LZ4 block. |
| 29 | URL length | URL, MacRoman. |
| | title length | Title, MacRoman. |
| | height | One byte per row: 1 if the row is sent, 0 if the Mac keeps it. |
| | LZ4 length | The sent rows, top to bottom, concatenated and packed as one raw LZ4 block (no frame, no stored size). It unpacks to (rows sent × width) bytes. |

Each pixel is one byte, an index into the standard Macintosh 8-bit system colour table
(`clut` 72; `mac_palette()` in `gateway.py` builds the same table).

The URL and title are converted to MacRoman: curly apostrophes and dashes become ASCII,
other characters MacRoman lacks become `?`.

### Sending only what changed

The gateway remembers the last frame it sent and its scroll position. If the Mac's last
frame number matches, the gateway compares each new row with the old row at the scrolled
offset (`shift` is the scroll difference, unless it is a full screen or more) and sends
only rows that differ. If the number matches the read-ahead frame instead, it compares
against that. Otherwise every row is sent. When nothing changed and nothing moved, the
frame keeps the Mac's frame number, so a read-ahead stays valid.

### Polling and reading ahead (the Mac's side)

- **Polling.** When bit 0 of the flags is set, the Mac asks for `FRAME` again half a
  second later, up to 10 times per action, to pick up a page that is still loading.
- **Read-ahead.** When nothing else is pending, the Mac sends `PEEK <page height - 32>`
  a quarter second after a frame and keeps the result in its third buffer. The gateway
  answers with frame number 0 and no picture when the page is not fully loaded or there is
  nothing further down. When the user then pages down, the Mac shows the stored screen at
  once and sends the `SCROLL` quietly; the gateway answers with only the rows that differ
  from that screen. If the user clicks or types while a read-ahead is being unpacked, the
  Mac drops it.
- The Mac checks the magic, the size, the URL and title lengths, the shift and the packed
  length; a frame that fails these checks is discarded.

### Making the picture

1. Chromium captures the page area at the current scroll position through the DevTools
   protocol (`Page.captureScreenshot` with a clip, scaled by the zoom); the result is
   resized to the exact picture size if needed.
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
- The gateway log records every command with its argument (URLs included), but for `TYPE`
  only the number of keys.

## Limits and troubleshooting

- A Wikipedia page takes about 2 to 3 seconds to reach the Mac.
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
| `No answer from the gateway` and `refused <address>` in the log | The Mac's address is not in `LC_ALLOWED`, or the gateway sees another address (Docker bridge networking instead of host networking). |
| `No answer from the gateway` with `frame failed:` in the log | Chromium failed while capturing the frame, so nothing was sent; try the action again. (`command failed:` lines mean only the command failed; the current frame was still sent.) |
| `Not enough memory` | Raise the application's memory in its Get Info window, or quit other applications. |
| Slow drawing | Set the screen to 256 colours with the standard palette, so the picture is copied without colour translation. Hold Caps Lock to see where the time goes. |
| A page stays incomplete | The Mac polls at most 10 times per action. Press Reload, or scroll to request a new frame. |
| Images missing on some sites | See the user-agent note under [The browser](#the-browser). |
