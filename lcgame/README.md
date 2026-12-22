# Pip's Island

An original 3D platform game for 68k Macintosh computers (68020 or later, System 7, 256 colours),
written for and measured on a Macintosh LC. Pip crosses 24 levels in four worlds to collect gems,
sun shards and the four pieces of the lighthouse's Sun Crystal.

- `src/`: the game (Mac shell `game.c`, portable integer-only engine `engine.c`, sound `sound.c`).
- `tools.py`: the level builder and the 24 level designs; generates `src/levels.r`.
- `host/`: test player, benchmark, WAV writer, contact sheet and 68020 profiler for a modern computer.
- A prebuilt copy is in `../dist/PipsIsland.bin`.

The full guide (playing, installing, building, architecture, level format, level design and
tools) is in [../docs/pips-island.md](../docs/pips-island.md).
