# mac68k: instructions for Claude Code

Software for a 1990 Macintosh LC (68020 16 MHz, no FPU, 4 MB RAM, System 7, MacTCP) and
the helpers it talks to. Read `README.md` for the map; the guides are in `docs/`.

## Layout

| Path | What | Language |
|---|---|---|
| `lcagent/src/` | LCAgent (`main.c`), Claude chat (`claude.c`), Web browser (`web.c`) for the Mac | C, Retro68 |
| `lcagent/lc.py` | Client for LCAgent: the way to reach the Mac | Python, standard library only |
| `lcchat/` | Chat relay (`relay.py`) and the model's tools (`lc_mcp.py`) | Python |
| `lcweb/` | Web gateway (`gateway.py`, Playwright + Chromium) | Python |
| `lcserver/` | Container with the relay and the gateway | Docker |
| `lcgame/` | Pip's Island: `src/engine.c` (portable), `src/game.c` (Mac), `tools.py` (levels), `host/` (tests) | C, Python |
| `dist/` | Built applications (MacBinary) | |

## Skills

Use the skill that fits before improvising:

| Skill | For |
|---|---|
| `lc-remote` | Anything done on the real Mac: files, launching, screenshots, keys |
| `build-mac-apps` | Compiling the Mac applications and installing them |
| `pip-level-design` | Adding or changing levels of the game, and testing them |
| `lcserver-deploy` | Building the container and putting it on a NAS |
| `mac-setup` | Walking a person through SD card, Wi-Fi and MacTCP setup |

## Rules

- **Never commit secrets or private data**: no `zuluscsi.ini` (Wi-Fi password), no `.env`
  (sign-in token), no disk images, no system software, no commercial games. Check
  `git status` before committing; `.gitignore` covers the usual ones.
- **Never ask for a token or password in the conversation, and never print one.** Give the
  person a command that reads it silently (`read -s`) on the machine where it belongs.
- **The Mac is a real, slow, single-tasking machine.** LCAgent takes one connection at a
  time: leave about 3 seconds between two `lc.py` calls. A stray Command-Q quits whatever
  is in front, possibly LCAgent itself, and then somebody has to walk to the Mac.
- **Look before you claim.** After installing or changing something on the Mac, take a
  screenshot (`lc.py shot`) and read it. Say what was checked on the real machine and what
  was only checked on the development computer.
- **Integer maths only on the Mac side.** There is no FPU; do not add `float` or `double`
  to code that runs there.
- **Memory is tight**: about 2 MB free for programs. Keep buffers static and sized, and
  raise a `SIZE` resource only with a reason.
- **Keep the portable engine portable.** `lcgame/src/engine.c` must keep building with the
  host compiler (`cc`) with no Mac headers: every change to it is tested with
  `lcgame/host/host` before it goes to the Mac.
- **Original work only.** The game is an original; do not add characters, levels, art or
  music taken from existing games.
- All code, comments and documentation are in English; no jokes in code.

## Usual checks

```sh
# game: regenerate levels, play every level with the bot
cd lcgame && python3 tools.py
cd host && cc -O2 -o host host.c ../src/engine.c -lm
for i in $(seq 1 24); do ./host $i bot; done        # every line: FINISHED, all gems, "shard yes"

# Python helpers: syntax
python3 -m py_compile lcagent/lc.py lcchat/relay.py lcchat/lc_mcp.py lcweb/gateway.py

# the Mac answers
python3 lcagent/lc.py info
```

There is no automated test for the Mac applications themselves: build, install, screenshot.

## Addresses

Defaults in the sources: the Mac is `10.0.0.240`, the server `10.0.0.110`. They are
examples; where each is set is listed in `README.md`.
