---
name: build-mac-apps
description: Compile the 68k Macintosh applications (LCAgent, Claude, Web, Pip's Island) with the Retro68 Docker image and install them on the Mac. Use after changing C or Rez sources under lcagent/src or lcgame/src.
---

# Building and installing the Mac applications

Full reference: `docs/building.md`.

## Build

```sh
cd lcagent   # or lcgame
mkdir -p build
docker run --rm --platform linux/amd64 -v "$PWD":/work -w /work/build \
    ghcr.io/autc04/retro68:latest sh -c \
    "cmake ../src -DCMAKE_TOOLCHAIN_FILE=/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake >/dev/null && make 2>&1 | grep -B2 -A8 -i 'error\|warning'; ls -la *.bin"
```

Outputs: `lcagent/build/{LCAgent,Claude,Web}.bin`, `lcgame/build/PipsIsland.bin`.
A build with no `error` line and a fresh `.bin` time is a good build; the filter above
hides the rest.

## Before building the game

`lcgame/src/engine.c` is portable. Test it on the development computer first, where a
mistake costs seconds instead of minutes:

```sh
cd lcgame/host && cc -O2 -Wall -o host host.c ../src/engine.c -lm
for i in $(seq 1 24); do ./host $i bot; done
```

## Install

- Game: `lcgame/lcput` builds, quits the running copy, replaces it and starts it.
- Claude or Web: quit it on the Mac (see the `lc-remote` skill), then
  `python3 lcagent/lc.py put lcagent/build/Web.bin "MACINTOSH LC:Tools:Web"`.
- LCAgent itself: `python3 lcagent/lc.py update lcagent/build/LCAgent.bin`.

Then launch, wait, take a screenshot and read it.

## When the change should ship

Copy the new `.bin` to `dist/` so that the repository's built copy matches the sources.

## Constraints of the target

- No FPU: no `float`, no `double`, no `<math.h>` in Mac code.
- About 2 MB of free memory; the partition comes from the `SIZE` resource in the `.r` file.
- Toolbox calls come from Retro68's `Multiverse.h`; a call missing there does not exist
  for this build. Check the header before using one.
- A Pascal string literal is written `"\pText"`.
- The server address for Claude and Web is `'STR '` 128 in `claude.r` / `web.r` (and
  `DEFAULT_HOST` in the `.c` files): keep the four in step.
