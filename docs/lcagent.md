# LCAgent: remote control of the Mac over TCP

LCAgent is a small System 7 application that runs on the Macintosh and listens on TCP
port 6800. A modern computer connects to it and sends one-line text commands: list and
copy files, launch programs, take screenshots, move the mouse, click and type, restart.
`lcagent/lc.py` is the command-line client for it.

The chat relay also uses LCAgent: the read-only tools the model gets in the "Claude" chat
(see [claude-chat.md](claude-chat.md)) are LCAgent commands sent from the server.

| Part | File |
|---|---|
| Mac application (C, Retro68) | `lcagent/src/main.c` |
| `SIZE` resource | `lcagent/src/size.r` |
| Icons and bundle | `lcagent/src/icons_agent.r` |
| Client for a modern computer (Python 3, standard library only) | `lcagent/lc.py` |
| Prebuilt application (MacBinary) | `dist/LCAgent.bin` |

## What it needs

On the Mac:

- System 7 with MacTCP configured and working (the application opens the `.IPP` driver).
  Network setup is covered in [zuluscsi-setup.md](zuluscsi-setup.md).
- A memory partition of 160 KB preferred, 128 KB minimum (`size.r`). The application is
  marked 32-bit clean and can run in the background.
- Creator code `LCAg`.

On the other computer: Python 3 for `lc.py`. It imports only the standard library.

## Install

### Build

The three Mac applications (LCAgent, Claude, Web) are built together with Retro68 in
Docker, from `lcagent/`:

```sh
cd lcagent
mkdir -p build && docker run --rm --platform linux/amd64 -v "$PWD":/work -w /work/build \
  ghcr.io/autc04/retro68:latest sh -c "cmake ../src -DCMAKE_TOOLCHAIN_FILE=/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake && make"
```

The result is `lcagent/build/LCAgent.bin` (MacBinary), next to `Claude.bin` and `Web.bin`.
Prebuilt copies are in `dist/`. See also [building.md](building.md).

### First copy

The first copy of LCAgent has to reach the Mac some other way, because there is nothing
on the Mac yet to receive it over the network. Use the SD card's shared folder and the
"BlueSCSI SD Transfer" application, as described in
[zuluscsi-setup.md](zuluscsi-setup.md). Put LCAgent in the System Folder's
**Startup Items** folder so that it starts with the Mac.

### Later copies

Once LCAgent runs, `lc.py update` replaces it over the network (see
[Updating LCAgent](#updating-lcagent)), and `lc.py put` copies any other file.

## Run

LCAgent starts by itself from Startup Items, or by double-clicking it. Its window shows:

- the status line, for example `listening on 10.0.0.240 port 6800`, `connected`,
  `MacTCP driver error <code>`, `TCPCreate error <code>`, `listen error <code>`;
- the last command received and its first argument;
- a **Sound Test** button.

| Control | Effect |
|---|---|
| Sound Test button, or File > Sound Test (Command-T) | Plays a repeating four-note square-wave pattern for 20 seconds. Pressing it again stops it. |
| File > Quit (Command-Q) | Quits LCAgent. |
| Apple menu | Desk accessories. |

## Use: the `lc.py` client

All commands are run from the repository root. The Mac's address defaults to
`10.0.0.240`; this is an example address, pass `--host` for yours.

```sh
python3 lcagent/lc.py [--host 10.0.0.240] [--rsrc] <command> [arguments]
```

Mac paths use colons and start with the volume name, for example
`"MACINTOSH LC:System Folder:"`. A folder path ends with a colon. Quote paths that
contain spaces. Each call opens one connection, runs one command, prints how long it took
on standard error, and closes.

| Command | Arguments | What it does | Agent command used |
|---|---|---|---|
| `ping` | | Prints the agent's name and version. | `PING` |
| `info` | | System facts (see [INFO](#info)). | `INFO` |
| `vols` | | Mounted volumes. | `VOLS` |
| `procs` | | Running processes. | `PROCS` |
| `slots` | | NuBus/PDS slot information. | `SLOTS` |
| `ls` | `<mac path>` | Lists a folder, or describes one file. | `LIST` |
| `get` | `<mac path> <local file>` | Copies the data fork to a local file; with `--rsrc`, the resource fork. | `GET` |
| `put` | `<local file> <mac path>` | Copies a local file to the Mac. A local name ending in `.bin` is read as MacBinary and unpacked into both forks with its type and creator. Any other file goes to the data fork (or the resource fork with `--rsrc`). | `PUT` |
| `icon` | `<mac path>` | Enters an application's icons in the disk's desktop database and prints what the database then holds. `put` already does this for applications; use it for one copied by an older LCAgent. | `ICON` |
| `rm` | `<mac path>` | Deletes a file or an empty folder. | `DEL` |
| `mkdir` | `<mac path>` | Creates a folder. | `MKDIR` |
| `rename` | `<mac path> <new name>` | Renames in place. | `RENAME` |
| `mv` | `<mac path> <mac folder>` | Moves a file or folder into another folder on the same volume. | `MVFILE` |
| `launch` | `<mac path>` | Starts an application. | `LAUNCH` |
| `shot` | `[out.png]` | Saves a screenshot as PNG (default `lc-screen.png`). | `SHOT` |
| `click` | `<x> <y> [count]` | Moves the pointer and clicks `count` times (default 1). | `CLICK` |
| `move` | `<x> <y>` | Moves the pointer. | `MOVE` |
| `key` | `<char> [mods]` | Presses one key. `<char>` is a character or one of `return`, `esc`, `tab`, `space`, `delete`. `mods` is any combination of `c` (Command), `s` (Shift), `o` (Option), `k` (Control), for example `cs`. | `KEY` |
| `type` | `<text>` | Types the text into the front application. | `TYPE` |
| `quitapp` | `<signature>` | Sends a quit Apple event (`aevt`/`quit`) to the application with that 4-character signature. | `AEVT` |
| `front` | `<signature>` | Brings the application with that signature to the front. | `FRONT` |
| `tone` | `[seconds] [mode]` | Sound test: mode 0 (default) plays the four-note pattern, mode 1 plays system beeps. Default 10 seconds, limited to 1 to 120. | `TONE` |
| `vol` | `[level] [beep]` | Reads, and optionally sets, the output and alert volumes. Needs Sound Manager 3. | `VOL` |
| `bless` | `<mac folder>` | Makes that folder the volume's System Folder. | `BLESS` |
| `startup` | `[<volume path>]` | Shows the startup device; with a volume path, selects that volume as the startup disk. | `STARTUP` |
| `restart` | | Restarts the Mac. | `REBOOT` |
| `shutdown` | | Switches the Mac off. | `REBOOT off` |
| `update` | `<LCAgent.bin> [mac folder]` | Replaces the running LCAgent with a new build (see below). | `DEL`, `PUT`, `RELAUNCH`, `PING`, `RENAME` |

Examples:

```sh
python3 lcagent/lc.py ping
python3 lcagent/lc.py ls "MACINTOSH LC:"
python3 lcagent/lc.py put dist/Web.bin "MACINTOSH LC:Web"
python3 lcagent/lc.py launch "MACINTOSH LC:Web"
python3 lcagent/lc.py shot screen.png
python3 lcagent/lc.py key q c          # Command-Q, sent to the front application
```

### Quitting an application

`quitapp` sends a quit Apple event, which not every application honours. Command-Q with
`key q c` works in more of them, but a key goes to whichever application is in front.
Check `procs` first: the last column is `1` for the front process. If LCAgent itself is in
front, Command-Q quits LCAgent. `front <signature>` brings the intended application
forward first.

### Updating LCAgent

```sh
python3 lcagent/lc.py update lcagent/build/LCAgent.bin "MACINTOSH LC:System Folder:Startup Items:"
```

The folder defaults to `MACINTOSH LC:System Folder:Startup Items:`, which is the startup
disk name of one particular Mac; pass your own. The steps are:

1. Delete any leftover `LCAgent.new` in that folder.
2. Upload the MacBinary file as `LCAgent.new` (both forks).
3. Send `RELAUNCH` with that path: the running agent closes its port, launches the new copy
   and quits.
4. Retry connecting every 5 seconds, up to 12 times. If nothing answers, the client stops
   with `new agent did not come up; start LCAgent.new by hand on the LC`.
5. `PING` the new agent, delete the old `LCAgent`, and rename `LCAgent.new` to `LCAgent`.

There is only ever one copy, always named `LCAgent`.

## How it works: the protocol

### Connection

- LCAgent creates one MacTCP stream with a 16 KB receive buffer and listens passively on
  port 6800. It serves **one connection at a time**.
- After a connection ends it waits 30 ticks (half a second) before listening again; after a
  listen error, 180 ticks (3 seconds). In practice allow about 2 to 3 seconds between two
  connections, otherwise the next one is refused.
- Several commands may be sent on one connection; `lc.py` sends one per connection.
- Sends use a 40-second timeout. A send failure drops the connection.
- LCAgent only runs when the front application gives time to other programs
  (`WaitNextEvent`). A program that never yields, or a frozen Mac, stops it.

### Requests

- One command per line: fields separated by TAB, the line ended by LF. A CR before the LF
  is ignored.
- At most 8 fields. The input buffer is 1024 bytes; a longer line is discarded.
- Text is MacRoman.
- Numbers are decimal, optionally negative, or hexadecimal with a `0x` prefix. Type,
  creator and signature codes are sent as numbers: `lc.py` converts `APPL` to
  `0x4150504c`.
- Paths are passed to `FSMakeFSSpec` with volume 0 and directory 0, so use full paths that
  begin with the volume name.
- `PUT` is followed immediately by the file bytes; no other command carries a payload.

### Replies

- The first line is `OK` with optional fields separated by spaces, or
  `ERR <code> <text>`, where `<code>` is the Mac OS error number (for example `-43`, file
  not found) or one of LCAgent's own codes below.
- Listing commands send `OK`, then one line per item with TAB-separated fields, then a line
  containing only `.`.
- `GET`, `SHOT` and `PEEK` follow the `OK` line with binary data whose length the line
  announces.
- Type, creator, signature and flag values are printed as 8 hex digits without `0x`.

LCAgent's own error codes:

| Reply | Meaning |
|---|---|
| `ERR -100 unknown command` | The first field is not a known command. |
| `ERR -1 no device` | `SHOT`: no main screen device. |
| `ERR -2 row too wide` | `SHOT`: a screen row is wider than 2048 bytes. |
| `ERR -3 length` | `PEEK`: length below 0 or above 4096. |
| `ERR -4 needs Sound Manager 3` | `VOL` on an older Sound Manager. |

The text after other error codes names the step that failed: `path`, `open`, `write`,
`file`, `move`, `launch`, `event`, `front`, `sound`, `bless`, `startup`.

### Command reference

Arguments in brackets are optional. "List" means the `OK` / lines / `.` form.

| Command | Arguments | Reply |
|---|---|---|
| `PING` | | `OK LCAgent 12` (the agent version). |
| `INFO` | | List of `key=value` lines, see [INFO](#info). |
| `VOLS` | | List, one line per volume: name, volume reference number, allocation block size, total blocks, free blocks, driver reference number, directory ID of the blessed System Folder. |
| `LIST` | path | List. A folder gives one line per item; a file gives one line for itself. Folder: `D`, name, `-`, `-`, `0`, `0`, modification date. File: `F`, name, type, creator, data fork length, resource fork length, modification date. Dates are Mac seconds (since 1904). `ERR <code> path` if not found. |
| `GET` | path [fork] | `OK <size> <type> <creator> <finder flags>` then `<size>` bytes. A fork argument starting with `r` reads the resource fork; anything else the data fork. |
| `PUT` | path fork size type creator | Followed by `size` bytes. Creates the file if missing (type and creator `????` when given as 0), empties the chosen fork, writes it, then sets type and creator if non-zero. Reply `OK <size>` after all bytes are read, or `ERR <code> write`. |
| `ICON` | path | For an application (type `APPL`): sets the "has bundle" Finder flag, clears "inited", enters its `ICN#`, `icl4`, `icl8`, `ics#`, `ics4`, `ics8` resources (ID 128) and the application itself in the volume's desktop database, and marks the folder as changed. Replies `OK path <error> ref <database reference> icon <error reading the large icon back> size <its size> flags <Finder flags>`. `PUT` does the same after writing the resource fork of an application. |
| `DEL` | path | `OK`. Deletes a file or an empty folder. |
| `MKDIR` | path | `OK`, or `ERR -48 file` if the name exists. |
| `RENAME` | path new-name | `OK`. |
| `MVFILE` | path folder | `OK`. Moves into the folder (`PBCatMove`, same volume only). `ERR -120 move` if the destination is not a folder. |
| `PROCS` | | List, one line per process: name, signature, type, partition size, free bytes in the partition, mode flags, `1` if it is the front process else `0`. |
| `LAUNCH` | path | `OK` once the application is launched. LCAgent keeps running. |
| `RELAUNCH` | path | `OK`, then LCAgent closes and releases its TCP stream, launches the given application and quits. Used by `lc.py update`. |
| `AEVT` | signature class id | Sends an Apple event with no parameters and no reply to the process with that signature. `OK` or `ERR <code> event`. |
| `FRONT` | signature | Brings the process to the front. `ERR -600 front` if no process has that signature. |
| `SHOT` | [first row] [rows] | Screenshot, see [SHOT](#shot). |
| `MOVE` | x y | Moves the pointer. `OK`. |
| `MDOWN` | | Presses the mouse button (posts a mouse-down event). `OK`. |
| `MUP` | | Releases the mouse button (posts a mouse-up event). `OK`. |
| `CLICK` | x y [count] | Moves the pointer, then posts `count` (default 1) press-and-release pairs, 6 ticks apart. `OK`. |
| `KEY` | char code mods | Posts key-down then key-up with that character code and virtual key code. `mods` is a bit mask: 1 Command, 2 Shift, 4 Option, 8 Control; those keys are held in the key map during the press. `OK`. `lc.py` always sends key code 0. |
| `TYPE` | text | Posts key-down and key-up for each character, with no key code. `OK` when done. Text cannot contain TAB (it separates fields). |
| `TONE` | seconds mode | Sound test (seconds limited to 1 to 120). Mode 1: system beeps; otherwise a square-wave pattern of four notes, one every half second. The reply `OK` comes when it finishes, or `ERR <code> sound`. |
| `VOL` | [level] [beep] | With Sound Manager 3: sets the default output volume to `level` and the alert volume to `beep` when given (values passed to the Sound Manager unchanged), then replies `OK <Sound Manager major version> <output volume> <alert volume> <error from setting the output volume>`, volumes in hex. |
| `SLOTS` | | List. Lines `slot`, slot number, error, `siInitStatusA`, `siInitStatusV`, `siState`, ROM address (hex) for slots 0 and 9 to 14; then lines `rsrc`, slot, id, category, cType, DrvrSW, DrvrHW, refNum, name for up to 64 slot resources. |
| `BLESS` | folder path | Makes the folder its volume's System Folder. `OK <new folder ID> <previous folder ID>`. |
| `STARTUP` | [volume path] | With a path, sets that volume's driver as the default startup device. Always replies `OK <driver refNum> <first 4 bytes of the startup record in hex>`. |
| `REBOOT` | [`off`] | `OK`, closes the connection, waits one second, then restarts through the Shutdown Manager, or powers off if the argument starts with `o`. It does not go through the Finder, so open documents are not offered for saving. |
| `PEEK` | address length | `OK <length>` then `length` bytes of memory from that address (length 0 to 4096). |
| `QUIT` | | `OK`, then LCAgent quits. |

#### INFO

`INFO` replies with these lines, then `.`:

| Key | Source |
|---|---|
| `agent` | LCAgent version (`9`). |
| `sysv`, `mach`, `proc`, `cput`, `fpu`, `mmu`, `ram`, `lram`, `addr`, `vm`, `qd`, `snd`, `kbd`, `mtcp`, `atkv` | The Gestalt selector of the same name, in decimal, or `err<code>` if the selector is not available. For example `sysv` is the system version in BCD (`1875` is `0x0753`, System 7.5.3). |
| `appfree` | `FreeMem()`: free bytes in LCAgent's own heap. |
| `sysfree` | `FreeMemSys()`: free bytes in the system heap. |
| `tempfree` | `TempFreeMem()`: memory available to other programs. |
| `ticks` | Ticks since startup (60 per second). |
| `ip` | The Mac's IP address in hex, for example `0x0a0000f0` for 10.0.0.240. |
| `width`, `height`, `depth`, `rowbytes`, `pmversion` | The main screen's pixel map. |

#### SHOT

`SHOT [first row] [rows]` reads the main screen's pixels directly. A missing or zero row
count means "to the bottom". The reply line is:

```
OK <width> <rows> <depth> <rowBytes> <colors> <first row>
```

followed by:

1. `colors` × 3 bytes: the colour table as 8-bit red, green, blue. `colors` is 0 above 8
   bits per pixel.
2. For each row: a 2-byte big-endian length, then that many bytes of PackBits data which
   unpack to `rowBytes` bytes of raw pixels.

`lc.py` converts 1, 2, 4 and 8-bit indexed, 16-bit and 32-bit screens to a PNG without any
third-party library.

## Configuration

LCAgent itself has no settings: the port (6800) and the version are constants in
`main.c`.

| Setting | Where | Effect |
|---|---|---|
| `--host` | `lc.py` option | Address of the Mac. Default `10.0.0.240`, an example to change. |
| `LC_HOST` | environment, read by `lcchat/lc_mcp.py` | Address of the Mac for the chat's tools. Default `10.0.0.240`. `lc.py` does not read it. |
| `LC_ALLOWED`, `LC_DATA`, `LC_CLAUDE` | environment | Not used by LCAgent or `lc.py`; they configure the chat relay and the web gateway (see [claude-chat.md](claude-chat.md) and [web-browser.md](web-browser.md)). |

The server container (`lcserver/Dockerfile`) includes a copy of `lc.py` at
`/app/lcagent/lc.py`, used by the chat tools.

## Security

LCAgent has **no password and no address check**. Anyone who can reach port 6800 on the
Mac can:

- read, write, overwrite and delete any file on any mounted volume;
- launch and quit applications, and change the System Folder and the startup disk;
- see the screen, and move the pointer, click and type as if at the keyboard;
- read up to 4 KB of memory at any address with `PEEK`;
- restart or switch off the Mac.

Use it only on a trusted home network, and never forward port 6800 from the internet.
Quit LCAgent (File > Quit, or `QUIT`) or take it out of Startup Items when it is not
wanted.

## Application icons

An application written fork by fork over the network is never "seen arriving" by the
Finder, so the Finder does not read its bundle and shows the plain application icon.
LCAgent therefore does the Finder's part itself when it writes an application: it sets the
"has bundle" flag and enters the icons in the desktop database (see `ICON` above).

The Finder remembers, until it restarts, that a creator code had no icon. An application
whose plain icon was already shown keeps it until the Mac restarts
(`python3 lcagent/lc.py restart`); after that its own icon appears. This was observed on
System 7.1.1.

## Limits and troubleshooting

| Symptom | Cause and remedy |
|---|---|
| `Connection refused` right after a previous command | LCAgent handles one connection at a time and needs about 2 to 3 seconds before accepting the next one. Wait and retry. |
| No answer at all | LCAgent is not running, MacTCP failed (see the status line in its window), or the front application does not yield time to other programs. A frozen game stops LCAgent too. |
| Status `MacTCP driver error` or `TCPCreate error` | MacTCP is not installed or not configured; see [zuluscsi-setup.md](zuluscsi-setup.md). |
| A command line is ignored | Lines over 1024 bytes are discarded; at most 8 fields are read. |
| `quitapp` does nothing | The application ignores the quit Apple event. Use `front <signature>` then `key q c`, after checking `procs`. |
| LCAgent quit by itself after `key q c` | LCAgent was the front application. Check `procs` first. |
| `MVFILE` fails across disks | It moves within one volume only. Use `get` and `put` to copy between volumes. |
| `update` reports that the new agent did not come up | Start `LCAgent.new` by hand on the Mac, then rename it to `LCAgent`. |
| Typed characters arrive wrong in some programs | `TYPE` posts character codes only, and `lc.py key` sends key code 0; a program that reads key codes instead of characters will not see the intended key. |
| Screenshot of a very wide screen fails | `SHOT` refuses rows wider than 2048 bytes (`ERR -2 row too wide`). |
