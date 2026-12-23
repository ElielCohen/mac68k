# mac68k

Software and guides that put a 1990 Macintosh LC (68020, 4 MB of RAM, System 7) back to work
on a modern home network: remote control, a chat with Claude, a web browser that shows
today's sites, and an original 3D platform game. Everything here was written for, and
tested on, one such machine with a ZuluSCSI SD-card adapter.

| Project | What it is | Runs on | Guide |
|---|---|---|---|
| **LCAgent** | Remote-control agent: files, programs, screenshots, mouse and keyboard over TCP | the Mac | [docs/lcagent.md](docs/lcagent.md) |
| **Claude** | Chat program that talks to Claude through a small relay | the Mac + a relay | [docs/claude-chat.md](docs/claude-chat.md) |
| **Web** | Live browser: a headless Chromium on a server draws the page, the Mac shows the changes as they happen | the Mac + a gateway | [docs/web-browser.md](docs/web-browser.md) |
| **Pip's Island** | Original 3D platform game, 4 worlds, 24 levels | the Mac | [docs/pips-island.md](docs/pips-island.md) |
| **lcserver** | The relay and the gateway in one Docker container, for a NAS or any always-on machine | Docker | [docs/nas-install.md](docs/nas-install.md) |

## Start here

1. **Get the Mac on the network**: [docs/zuluscsi-setup.md](docs/zuluscsi-setup.md) covers the
   SD card, the disk images, the Wi-Fi network adapter and MacTCP.
2. **Install LCAgent** on the Mac (first copy through the SD card): [docs/lcagent.md](docs/lcagent.md).
   From then on everything else is installed over the network with `lcagent/lc.py`.
3. **Run the helpers** for the chat and the browser, either in the container
   ([docs/nas-install.md](docs/nas-install.md)) or directly on a computer.
4. **Copy the applications** from [`dist/`](dist/) to the Mac, or build them:
   [docs/building.md](docs/building.md).

```sh
# after LCAgent runs on the Mac (default address 10.0.0.240)
python3 lcagent/lc.py info
python3 lcagent/lc.py shot screen.png
python3 lcagent/lc.py put dist/PipsIsland.bin "MACINTOSH LC:Tools:Pip's Island"
python3 lcagent/lc.py launch "MACINTOSH LC:Tools:Pip's Island"
```

## What is in the repository

| Path | Contents |
|---|---|
| `dist/` | The four Mac applications, built, as MacBinary files (`.bin`) |
| `lcagent/` | `src/`: LCAgent, Claude and Web (C, built with Retro68). `lc.py`: the client |
| `lcchat/` | The chat relay (it reads the Mac's state live for the model) and the tools the model gets |
| `lcweb/` | The web gateway and a test client |
| `lcserver/` | Dockerfile and compose file for the relay and the gateway |
| `lcgame/` | Pip's Island: engine, Mac shell, level builder, test and profiling tools |
| `sdcard/` | Sample `zuluscsi.ini` and the card's read-me (in French) |
| `docs/` | The guides |
| `.claude/skills/`, `CLAUDE.md` | Instructions for working on this repository with Claude Code |

## Requirements

- **The Mac**: a 68020 or better with colour QuickDraw, System 7.1 or 7.5.x, MacTCP, 4 MB of
  RAM, 256 colours. Tested only on a Macintosh LC at 512 x 384.
- **A modern computer**: Python 3.10 or later, and Docker to build the Mac applications
  (the Retro68 toolchain runs in a container).
- **For the chat**: a Claude subscription or an API key.

## Addresses used as defaults

The sources use two private addresses as defaults; change them for your network.

| Address | What | Where to change it |
|---|---|---|
| `10.0.0.240` | the Mac | `--host` of `lc.py`; `LC_HOST` and `LC_ALLOWED` for the helpers |
| `10.0.0.110` | the server running the relay and the gateway | `'STR '` resource 128 in `lcagent/src/claude.r` and `web.r` |

## Security

Nothing here has a password. LCAgent lets anyone who can reach the Mac's port 6800 read and
write its files and drive its screen; the relay and the gateway accept only the Mac's
address. Use this on a trusted home network only, and do not forward these ports to the
internet. The Wi-Fi password sits in plain text in `zuluscsi.ini` on the SD card, and the
chat's sign-in token in a `.env` file on the server: neither belongs in this repository
(both are in `.gitignore`).

## Using Claude Code here

Open the repository with Claude Code: `CLAUDE.md` gives it the rules of the place, and the
skills in `.claude/skills/` cover driving the Mac, building and installing the
applications, designing game levels, deploying the container and guiding a first setup.

## Status

A personal hobby project, shared as it is. It works on the machine it was made for; other
68k Macs, other screen sizes and other SCSI adapters are untested. No commercial software is
included: the disk images, system software and drivers mentioned in the guides are not in
this repository.

## Licence

MIT: see [LICENSE](LICENSE). Trademarks, third-party software and what is not included are
covered in [NOTICE.md](NOTICE.md). This project is not affiliated with Anthropic or Apple;
the "Claude" chat application here is an unofficial client.
