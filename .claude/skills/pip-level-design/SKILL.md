---
name: pip-level-design
description: Add, change or rebalance levels of Pip's Island with the level builder in lcgame/tools.py, and prove them finishable with the test bot. Use for any request about the game's levels, worlds, difficulty or times to beat.
---

# Designing levels for Pip's Island

Levels are Python scripts in `lcgame/tools.py`: one function per level, one call per
platform. The builder refuses impossible jumps and overlaps, and writes the route so a bot
can play it. Reference: `docs/pips-island.md`.

## The calls

| Call | Places |
|---|---|
| `b.start(heading, top=1.0)` | The first platform; heading 0 to 3 |
| `b.p(l, w, gap, rise, turn=0, lat=0, gem=True, crab=False, stone=False)` | A platform, `l` along the heading, `w` across. `crab=True` only on wide decks (about 6 by 5) |
| `b.check(l, w, gap, rise, turn)` | A checkpoint |
| `b.mover(rng, gap, rise, period, size)` | A ferry moving along the heading. No turn on the step after it |
| `b.slider(rng, gap, rise, period, turn, size)` | A platform moving sideways |
| `b.lift(rng, gap, period, turn, size)` | A platform moving up and down |
| `b.spring(gap, rise, turn)` | A spring; the next platform must rise 3.0 to 4.4 with a gap of at most 1.6 |
| `b.star(dx, dz, up=2.3)` | The level's sun shard, above the platform just placed. Exactly one per level, never on a moving platform |
| `b.goal(gap, rise, turn)` | The golden pad: ends the route |
| `b.isle(at, side, dist, w, tall)` | A decorative islet beside way-point `at` |

`turn`: +1 right, -1 left. Sizes are world units; the hero is 1.2 tall, jumps 2.6 high
and about 3.5 far.

## Rules the builder enforces

- Gap at most 2.1; rise at most 1.3; a rise above 0.9 needs a gap of at most 1.9.
- Platforms may cross over one another only when 6 units apart in height.
- Nothing further than 96 units from the centre, nothing lower than 0.9.
- Limits per level: 128 boxes, 32 gems, 8 crabs; keep the route under 60 way-points.

Do not relax these checks to make a level fit: change the level.

## Adding a level

1. Write the function, with a one-line comment saying what the level teaches.
2. Add `(theme, "Name", function)` to `PLAN`. Themes: `meadow`, `desert`, `snow`, `ember`.
   `PER_WORLD` is 6: the position in `PLAN` gives the "world-level" number, and the game
   treats the last level of each world as the one that gives a crystal piece.
3. Generate and test:

```sh
cd lcgame && python3 tools.py
cd host && cc -O2 -o host host.c ../src/engine.c -lm
for i in $(seq 1 24); do ./host $i bot; done
```

Every line must read `FINISHED`, with all gems and `shard yes`. `WHY=1 ./host N bot`
explains where the bot is stuck. Fix the level, not the bot.

4. Look at it: `./host N bot 120` writes frames, `python3 topng.py 4` makes `sheet.png`.
5. Time to beat: put `function_name seconds` in `host/par.txt` (the bot's time times 1.5,
   rounded up to 5 seconds) and run `tools.py` again.
6. Rebuild the game (`build-mac-apps` skill): the levels are compiled in through
   `src/levels.r`, which `tools.py` rewrites.

## Difficulty

World 1 uses platforms of 4 to 6 units and gaps of 0.8 to 1.6; world 4 uses 2.8 to 3.4 and
gaps up to 2.0. Raise difficulty within a world and from world to world; ferries add
waiting time rather than difficulty.

## Changing the number of levels

The Mac shell holds at most 32 levels (`MAX_LEVELS` in `game.c`); saved games are indexed
by position, so inserting a level in the middle shifts the progress recorded for the ones
after it.
