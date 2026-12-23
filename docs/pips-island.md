# Pip's Island

Pip's Island is an original 3D platform game for 68k Macintosh computers with 256 colours. It
was written for, and measured on, a Macintosh LC (68020 at 16 MHz, no FPU, 4 MB of RAM, a
512 x 384 screen in 256 colours) running System 7.1 or 7.5.3.

The source is in `lcgame/`. A prebuilt copy of the application, as a MacBinary file, is in
`dist/PipsIsland.bin`.

![Frames from the four worlds](../lcgame/preview.png)

Contents:

- [The game](#the-game)
- [How to play](#how-to-play)
- [Settings and performance](#settings-and-performance)
- [Installing](#installing)
- [Building](#building)
- [Architecture](#architecture)
- [Designing levels](#designing-levels)
- [Testing and profiling tools](#testing-and-profiling-tools)
- [Optimisation notes](#optimisation-notes)
- [Development aids](#development-aids)
- [Known limits](#known-limits)

## The game

### The quest

A storm has put out the lighthouse of Pip's Island. Its Sun Crystal broke into four pieces, which
fell on four parts of the island: the Meadow, the Dunes, the Peaks and the Ember Isles. Pip, the
hero, travels through each of them to bring back the four pieces. Finishing the last level of a
world for the first time recovers that world's piece and opens the next world. On the way, every
level hides one sun shard.

A short story screen opens a new game, follows each of the first three crystal pieces and ends
the quest. The ending text depends on whether every sun shard has been found: if not, it says
how many are left.

### A level

Each level is a route of floating platforms over the water (or sand, or lava). Pip has to:

1. collect every gem on the route (the status bar shows `Gems found/total`), then
2. stand on the golden pad at the end. The pad flashes once all the gems are found.

Other things on the route:

| Thing | What it does |
|---|---|
| Water (any surface below the platforms) | Falling in sends Pip back to the start, or to the last checkpoint reached. There are no lives and no game over. |
| Checkpoint (teal platform) | Landing on it makes it the new restart point. It flashes while it is the active one. |
| Moving platform | Moves back and forth along the route, across it, or up and down. Pip is carried along. |
| Spring (small pink platform) | Launches Pip at 1.6 times the speed of a normal jump, up to a ledge 3 to 4.4 units higher. |
| Crab | Walks back and forth on a platform. Landing on it from above while falling squashes it and bounces Pip up; any other touch sends Pip back as if he had fallen. |
| Sun shard | One per level, optional. A larger pale blue gem that spins faster and floats too high to be taken by walking under it: Pip has to jump for it. Once a saved game owns a level's shard, it is no longer shown in that level. |

The level clock counts game time from the start and stops when the level is won.

### Worlds and levels

There are four worlds of six levels each, 24 levels in all. Names and order come from `PLAN` in
`lcgame/tools.py`; the times to beat come from `lcgame/host/par.txt`; the gem counts (not
counting the sun shard) are what `tools.py` builds today.

| World | Level | Name | Gems | Time to beat | What it brings (from the comments in `tools.py`) |
|---|---|---|---|---|---|
| 1 Meadow | 1-1 | First Steps | 10 | 0:25 | Wide platforms, small gaps, no enemies |
| 1 Meadow | 1-2 | Meadow Ring | 12 | 0:30 | A ring of right turns: turning between jumps |
| 1 Meadow | 1-3 | Pine Hop | 10 | 0:40 | First moving platforms and first crabs |
| 1 Meadow | 1-4 | Brook Ferries | 9 | 0:45 | Four ferries across a stream |
| 1 Meadow | 1-5 | Crab Cove | 10 | 0:35 | Springs, a sideways platform, crabs on wide decks |
| 1 Meadow | 1-6 | Windmill Hill | 10 | 0:35 | The first lift and a spring up the hill |
| 2 Dunes | 2-1 | Warm Sands | 11 | 1:30 | A long stair up the dunes |
| 2 Dunes | 2-2 | Slider Canyon | 10 | 0:35 | A canyon crossed on sideways platforms only |
| 2 Dunes | 2-3 | Cactus Climb | 10 | 0:35 | Three springs up a tower of ledges |
| 2 Dunes | 2-4 | Dune Descent | 10 | 0:40 | A long way down from a high mesa, then a lift |
| 2 Dunes | 2-5 | Mesa Run | 12 | 0:40 | A run of small stones with two ferries |
| 2 Dunes | 2-6 | Crab Market | 11 | 0:45 | A crab on nearly every platform |
| 3 Peaks | 3-1 | Snowdrift | 12 | 0:35 | Down the slope first, then back up |
| 3 Peaks | 3-2 | Frozen Lake | 17 | 0:45 | A long flat run of small stones, two sliders |
| 3 Peaks | 3-3 | Icicle Lifts | 10 | 0:55 | Four lifts, to be caught at the top of their travel |
| 3 Peaks | 3-4 | Frost Ferries | 11 | 0:50 | A zig-zag of ferries |
| 3 Peaks | 3-5 | Spring Tower | 12 | 0:50 | Five springs up a tight spiral |
| 3 Peaks | 3-6 | The Summit | 15 | 0:45 | A square spiral that climbs all the way |
| 4 Ember Isles | 4-1 | Cinder Path | 16 | 0:55 | Small footholds over the lava, nothing moves |
| 4 Ember Isles | 4-2 | Basalt Zigzag | 19 | 0:50 | Tiny stones; the route turns at nearly every jump |
| 4 Ember Isles | 4-3 | Lava Lifts | 12 | 1:10 | Lifts, ferries and sliders one after another |
| 4 Ember Isles | 4-4 | Ash Descent | 15 | 1:00 | Down the volcano, then a spring back up |
| 4 Ember Isles | 4-5 | Obsidian Stair | 14 | 1:10 | A staircase of seven lifts |
| 4 Ember Isles | 4-6 | The Last Spire | 19 | 1:35 | A spiral of everything, three checkpoints |

Finishing a level unlocks the next one. A world appears on the level map once its first level is
unlocked.

## How to play

### Controls in a level

The movement keys are read by key position, so the letter keys work on any keyboard layout
(WASD on a US keyboard, ZQSD on a French one).

| Action | Keys |
|---|---|
| Turn one step left / right (22.5 degrees) | Left / Right arrow, A / D, keypad 4 / 6 |
| Turn a quarter step (about 5.6 degrees) | Option with a turn key |
| Face the nearest of the level's four directions | Option twice quickly |
| Walk forward | Up arrow, W, keypad 8 |
| Walk backward (half speed) | Down arrow, S, keypad 5 |
| Jump | Space, keypad 0 |
| Pause (and resume) | Esc |
| Go to the result screen once the level is won | Return or Enter |

Holding Space gives a full jump; releasing it early gives a short one. A jump still counts if it
is pressed up to a tenth of a second after walking off an edge, or up to a tenth of a second
before landing. Pip walks at 5 units a second, is 1.2 units tall, and jumps about 2.6 units high
and 3.5 units far.

Pip turns by fixed steps: one press of a turn key is a sixteenth of a turn, so four presses are
exactly a right angle and Pip can always be put back square with the platforms. A key kept down
repeats after a third of a second. With Option the steps are four times smaller, and pressing
Option twice within 0.4 seconds turns Pip to the nearest of the four directions the levels are
built along.

The camera follows from behind and turns with Pip, with a little lag.

When a level is won Pip dances; the result screen opens by itself after four seconds, or at once
with Return.

### The status bar

A bar under the picture shows the level name (only its number in the Small and Wide views), the gems found, the clock, `Sun shard!` once the
shard is taken in this run, and `Go to the golden pad!` once every gem is found. In the Medium
and Large views (wider than 300 pixels) it is written in full and also shows the time to beat;
in the Small and Wide views it is shortened.

### Screens

Everything outside the game itself is a list of rows. Up and Down (arrows, W/Z, S) move the
bar, Left and Right (arrows, A/Q, D) change a value, Return, Enter, Space or a click chooses,
and Esc goes back.

| Screen | Rows |
|---|---|
| Title | Continue (opens the level map; only with a saved game), New Game, Load Game, Hero (only with a saved game), Settings, Quit. The footer shows stars, shards and crystal pieces. |
| New Game | The three saved-game slots and Back. Choosing a used slot asks first (`erase it? Return = yes`). |
| Load Game | The three slots (empty ones cannot be chosen) and Back. |
| Level map | The six levels of one world, each with three marks (`*` earned, `-` not yet: finished, sun shard, time beaten) and the best time; locked levels say `(locked)`. `< Other world >` (or Left/Right on any row) moves to another unlocked world. |
| Hero | Fur and Outfit (change with Left/Right) and Done. A turning portrait shows the result. |
| Settings | Picture size, Interlaced, Music, Sound effects, Done. |
| Paused | Resume, Restart level, Level map, Hero, Settings, Save and go to title. |
| Result | Time and time to beat, the three stars of the level, then Next level (or Continue to a story screen, or Level map after the last level), Play again, Level map. |
| Story | The story text and Continue. |

### Menus

| Menu | Item | Shortcut | Effect |
|---|---|---|---|
| Apple | About Pip's Island | | Shows a one-line description in the status bar for six seconds |
| Game | New Game... | Command-N | New Game screen |
| | Load Game... | Command-O | Load Game screen |
| | Save Game | Command-S | Writes the saved-game file now |
| | Restart Level | Command-R | Restarts the current level (with a saved game) |
| | Pause | Command-P | Pauses or resumes |
| | Level Map | Command-L | Level map of the current world (with a saved game) |
| | Hero... | Command-H | Hero screen (with a saved game) |
| | Settings... | Command-, | Settings screen |
| | Quit | Command-Q | Quits (closing the window also quits) |
| View | Small, Medium, Large, Wide | Command-1 to Command-4 | Picture size |
| | Interlaced | Command-I | Interlaced drawing on or off |
| Sound | Music | Command-M | Music on or off |
| | Sound Effects | Command-E | Sound effects on or off |

When another application is brought to the front, the game stops (its clock does not run) and
the music stops; both resume when it comes back to the front.

### Stars, sun shards and crystal pieces

Each level gives up to three stars, one for each of:

1. finishing the level,
2. taking its sun shard (in a run that finishes the level),
3. finishing within the time to beat.

With 24 levels there are 72 stars and 24 sun shards. A crystal piece is held for each world
whose last level has been finished. Best times are kept per level.

### Hero looks

The Hero screen changes Pip's fur colour and outfit. A look that is still locked can be tried on
in that screen, but it is not kept. The thresholds come from `kFurStars` and `kOutfitStars` in
`lcgame/src/game.c`.

| Fur | Needs |
|---|---|
| Orange | nothing |
| Grey | nothing |
| Snow | 4 stars |
| Night | 8 stars |
| Blue | 12 stars |
| Pink | 18 stars |
| Green | 24 stars |
| Gold | 36 stars |

| Outfit | Needs |
|---|---|
| None | nothing |
| Scarf | 6 stars |
| Cap | 15 stars |
| Shades | 27 stars |
| Cape | 42 stars |
| Crown | all four crystal pieces |

### Saved games

There are three saved-game slots. The game is saved after every finished level, when the level
or a setting changes, on Save Game, on Save and go to title, and on quitting.

Everything (the three slots and the settings) is kept in one file, `Pip's Island Prefs`, in the
Preferences folder of the System Folder (file type `pref`, creator `PipI`). Deleting that file
starts from scratch with default settings. Its layout is described under
[Save file layout](#save-file-layout).

## Settings and performance

### Picture sizes

| Size | Picture (pixels) | Status bar |
|---|---|---|
| Small (default) | 256 x 192 | short text |
| Medium | 384 x 256 | full text |
| Large | 512 x 320 | full text |
| Wide | 256 x 144 | short text |

The window is centred and is 18 pixels taller than the picture, for the status bar. On a
smaller screen the picture is cut down to fit.

### Interlaced drawing

With Interlaced on, each frame draws only every other row (the even rows, then the odd rows on
the next frame) and leaves the other rows as they were. The Settings screen describes it as
faster when on and sharper when off. It is off by default.

### Sound

Music is off by default because it costs about one frame a second on an LC. Sound effects are on
by default. Each world has its own tune.

### Measured speed

Measured on the Macintosh LC at the start of level 1-1, with music off:

| View | Frames a second |
|---|---|
| Small | 9 to 10 |
| Small, interlaced | 12 |
| Wide | 10 to 11 |
| Wide, interlaced | 13 |
| Medium, Large | not measured |

Turning the music on costs about one frame a second.

The game advances its rules in 1/60 s ticks, at most ten ticks per frame. Below six frames a
second the game therefore runs slower than real time rather than skipping ahead.

The fastest way to the screen (copying straight into screen memory) is used only when the window
is in front and not covered, the screen is in 256 colours with the standard system palette, and
the window's left edge is on a multiple of 4 pixels. Otherwise the game falls back to
`CopyBits`, which is slower. Dragging the window can change this.

## Installing

Requirements on the Macintosh:

- a 68020 or later processor and Color QuickDraw,
- System 7 (the target is 7.1 or 7.5.3),
- 256 colours; at other depths only the slower `CopyBits` path can be used (not tested),
- the application asks for 1400 KB of memory (1200 KB minimum).

`dist/PipsIsland.bin` is a MacBinary file. The simplest way to install it is LCAgent's client
(see [LCAgent](lcagent.md)), which unpacks MacBinary into both forks on the Mac:

```sh
python3 lcagent/lc.py put dist/PipsIsland.bin "MACINTOSH LC:Tools:Pip's Island"
```

Replace `MACINTOSH LC:Tools:` with an existing folder on your Mac. If an older copy is there,
quit the game and remove that copy first; `lcgame/lcput` (below) shows the sequence.

## Building

The game is built with Retro68 in Docker. From the repository root:

```sh
cd lcgame
mkdir -p build
docker run --rm --platform linux/amd64 -v "$PWD":/work -w /work/build ghcr.io/autc04/retro68:latest \
  sh -c "cmake ../src -DCMAKE_TOOLCHAIN_FILE=/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake && make"
```

The result is `lcgame/build/PipsIsland.bin` (MacBinary). The compiler options are in
`lcgame/src/CMakeLists.txt`: `-O3 -fomit-frame-pointer -m68020 -mtune=68020`.

`lcgame/src/levels.r` and `lcgame/src/sintab.h` are generated by `tools.py` and are committed, so
a plain build needs no Python. After changing a level, regenerate them first (see
[Designing levels](#designing-levels)).

### Build, install and start in one step

`lcgame/lcput` builds the game, quits the copy running on the Mac (it sends Command-Q only when
the process list shows the game, so that it never quits another program), removes the old copy,
uploads the new one and starts it; it stops if the game is still running after Command-Q.
`lcput` and `lcrun` call `lcagent/lc.py` without `--host`, so they use its default address
(10.0.0.240 in the example setup).

```sh
lcgame/lcput
LC_APP_PATH="MY DISK:Games:Pip's Island" lcgame/lcput     # install somewhere else
```

`lcgame/lcrun <name>` does the same, then starts the current level from the title screen,
shows the timing line (see [Development aids](#development-aids)) and saves a screenshot after
the measurement as `lcgame/out/<name>.png`. It needs an existing saved game, because it presses
Return twice (Continue, then the level selected on the map).

## Architecture

### Files

| File | What it does |
|---|---|
| `lcgame/src/game.c` | The Macintosh shell: Toolbox start-up, window, menus, events and keyboard, the screens around the game (title, saved games, level map, hero, settings, pause, result, story), the status bar, the saved-game file, sound channels, and copying the picture to the screen. |
| `lcgame/src/engine.h`, `engine.c` | The portable engine: level loading, game rules and physics, camera, 3D drawing into an 8-bit buffer, the hero and crab models, the hero sprite cache, interlacing. No Toolbox calls and no floating point. Includes the 68020 assembly polygon filler, with a C version for other machines. |
| `lcgame/src/sound.h`, `sound.c` | Synthesises the seven sound effects and the four world tunes as 8-bit samples, with integer maths only. No Toolbox calls. |
| `lcgame/src/sintab.h` | Sine table: 1024 steps a turn, scaled by 16384. Generated by `tools.py`. |
| `lcgame/src/levels.r` | The 24 levels as `LEVL` resources 128 to 151, named `1-1 First Steps` and so on. Generated by `tools.py`. |
| `lcgame/src/game.r` | The `SIZE` resource: suspend/resume and Apple events, background running, 32-bit clean, 1400 KB preferred, 1200 KB minimum. |
| `lcgame/src/icons.r` | Icons, `FREF`, `BNDL` and the `PipI` signature resource. |
| `lcgame/src/CMakeLists.txt` | Retro68 build: the application `PipsIsland`, creator `PipI`. |
| `lcgame/tools.py` | Level builder and the 24 level designs; writes `src/levels.r`, `src/sintab.h` and the test files `host/levelNN.bin` and `host/levelNN.way`. |
| `lcgame/host/host.c` | Test program for a modern computer: plays a level with the test player (bot) or a key script, and saves frames. |
| `lcgame/host/bench.c` | Renders frames of a level and prints a checksum. |
| `lcgame/host/wav.c` | Writes the sounds as WAV files. |
| `lcgame/host/topng.py` | Turns saved frames into a PNG contact sheet. |
| `lcgame/host/par.txt` | Time to beat for each level, in seconds. |
| `lcgame/host/prof68.sh`, `prof68.py`, `m68k/Dockerfile` | 68020 instruction profiler under an emulator. |
| `lcgame/lcput`, `lcgame/lcrun`, `lcgame/prof68` | Helper scripts described in this guide. |
| `lcgame/preview.png` | Frames from the four worlds. |

### Main loop and input

`main()` in `game.c` loads the level names from the `LEVL` resources (at most 32), reads the
saved-game file, builds the menus, opens a colour window and allocates a 512 x 384 byte picture
buffer. While a level is being played, each pass of the loop:

1. reads key presses with `GetOSEvent`; `WaitNextEvent` is called only every 30 ticks or while
   the mouse button is down, because it costs about two ticks on the LC;
2. calls `eng_step()` with the ticks elapsed and the keys held. Held keys come from `GetKeys`;
   a typed key also counts as held for 14 ticks, so that a quick tap is not lost between two
   slow frames;
3. plays a sound for what happened (`eng_events()`), records a won level in the saved game,
   and keeps the music queue fed;
4. calls `eng_render()` and copies the picture to the screen.

The picture buffer uses the standard 8-bit system colour table. When the screen has exactly
those colours, the buffer shares the screen's colour table seed, so `CopyBits` copies bytes
without translating them. When in addition the window is in front, uncovered and on a 4-pixel
boundary, the picture is copied straight into screen memory (in 32-bit addressing mode, with
the cursor hidden over the window); with interlacing, only the rows drawn in that frame are
copied.

### Sound

`sound.c` produces unsigned 8-bit samples at 22254.5 Hz, the Mac's own rate, so the Sound
Manager converts nothing. The seven effects (jump, gem, stomp, fall, spring, checkpoint, win)
are frequency sweeps of triangle or square waves, made once at start-up. The sun shard uses the
checkpoint sound. Each world's tune is a triangle-wave melody over a root-and-fifth bass, 64
eighth notes long (11.5 to 16.1 seconds); it is synthesised when the world changes into a
368,000-sample buffer, queued twice on its own channel and re-queued before it runs out. Effects
use a second channel; a new effect cuts the previous one, and when several things happen in the
same frame only one is played, in this order: win, fall, checkpoint or shard, spring, stomp, gem,
jump.

### Engine units and conventions

| Quantity | Unit |
|---|---|
| World distances | 1 unit (Pip is 1.2 units tall) |
| Level file coordinates | 1/16 unit, signed 16-bit big-endian |
| Render positions | 1/256 unit (24.8 fixed point, 32-bit) |
| Physics positions and speeds | 1/4096 unit (20.12 fixed point) |
| Angles | 1024 to a turn |
| Sines and cosines | 2.14 fixed point (16384 = 1) |
| Time | ticks of 1/60 s; moving platform periods are in ticks |
| Colours | 8-bit indices into the standard Mac system palette |

Axes: y points up and the water is at y = 0. A facing angle of 0 looks along +z, 256 along +x,
512 along -z and 768 along -x.

Rendering:

- The camera sits 6.5 units behind Pip and 2.7 units above, looking down by 40/1024 of a turn.
  The focal length is 27/32 of the picture width.
- The near plane is at 0.3 units and the view distance is 32 units (26 for scenery that cannot
  be stood on). Every box has its colours prepared at three haze levels: as is, 30 % and 60 %
  towards the theme's haze colour; boxes farther than 17 and 25 units use the second and third.
  Small scenery marked as detail is left out beyond 15 units.
- Colours are 2x2 ordered-dither patterns over the 6 x 6 x 6 colour cube of the system palette.
  Each pattern is prepared once, as two 32-bit words per row (for rows that start on an even or
  an odd column), so a row of a polygon is filled with whole long words.
- Every face is lit by a fixed sun direction; the top face of a box uses its top colour, all
  other faces its side colour.
- There is no depth buffer. Objects are drawn back to front. Two objects are compared only when
  their screen rectangles overlap (the screen is cut into 32 vertical strips to find these
  pairs), using separating planes between their bounding boxes; the objects are then drawn far
  to near, each after whatever must be drawn before it.
- A box and the objects grouped with it are tested for visibility once and take one place in
  the drawing order: "child" boxes that follow it in the level, and up to six gems and two crabs
  standing on it.
- The background is one dither pattern per row: a sky gradient above the horizon and a sea
  gradient below it. Far mountains, mesas and clouds are flat shapes placed by compass
  direction. The part above the horizon is kept in a buffer and copied back while the camera
  looks the same way (it is redrawn when the camera turns, and every 64 ticks as the clouds
  drift). This is done when the horizon is within the top 160 rows of the picture.
- Pip is a model of 13 boxes plus up to three for the outfit; crabs are 7 boxes. Pip is drawn
  in 3D only once per pose, facing and camera direction (in steps of 8/1024 of a turn) into a
  run-length packed picture, kept in a cache of up to 20 pictures in a 120,000-byte pool, and
  stamped on the screen after that. The chase camera keeps Pip at the same distance, so the
  picture is always the right size.
- Gems are drawn as spinning diamonds straight on the screen.

Game rules:

- Collisions are between Pip (a 0.6-unit-wide, 1.2-unit-tall box) and axis-aligned level
  boxes. Pip steps up ledges of up to 0.4 units on the ground and 0.1 units in the air.
- Moving platforms follow `offset = range x sin(2 pi x ticks / period)` along one axis and carry
  Pip with them.
- A level is won when every gem except the sun shard is taken and Pip stands on the box of type
  goal.
- Pip cannot go beyond 110 units from the centre in x or z.

The engine's interface is in `lcgame/src/engine.h`: `eng_load`, `eng_view`, `eng_interlace`,
`eng_field`, `eng_reset`, `eng_step`, `eng_render`, `eng_status`, `eng_events`, `eng_hero`,
`eng_portrait`, `eng_star_owned`, plus `eng_star_pos`, `eng_debug`, `eng_box` and
`eng_debug_win` for tests, and `eng_clock` / `eng_prof` for profiling.

### Level format LVL6

A level is one block of big-endian data, stored in the application as a `LEVL` resource and
written by `Builder.pack()` in `tools.py`; `eng_load()` reads it. All 16-bit values are signed.
Coordinates are in 1/16 unit.

Header, 64 bytes:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `LVL6` |
| 4 | 2 | number of boxes (at most 128) |
| 6 | 2 | number of gems, the sun shard included (at most 32) |
| 8 | 2 | number of crabs (at most 8) |
| 10 | 6 | start position x, y, z |
| 16 | 2 | start facing (1024 a turn) |
| 18 | 15 | theme colours, five RGB triples: sky at the top, sky at the horizon, sea at the horizon, sea at the bottom, haze |
| 33 | 1 | palette index of the glints on the water |
| 34 | 24 | level name, ASCII, padded with zeros (the builder keeps 23 characters) |
| 58 | 2 | number of sky items (at most 24) |
| 60 | 2 | time to beat, in seconds |
| 62 | 2 | non-zero: the last gem of the list is the sun shard |

Then, in this order: the boxes, the gems, the crabs and the sky items.

Box, 26 bytes:

| Offset | Size | Field |
|---|---|---|
| 0 | 6 | minimum corner x, y, z |
| 6 | 6 | maximum corner x, y, z |
| 12 | 1 | type: 0 solid, 1 moving, 2 goal pad, 3 background (drawn behind everything, not solid), 4 decal (not solid), 5 checkpoint, 6 spring |
| 13 | 1 | axis of movement: 0 x, 1 y, 2 z |
| 14 | 2 | range of movement (1/16 unit) |
| 16 | 2 | period of movement, in ticks |
| 18 | 3 | top face colour, RGB |
| 21 | 3 | side colour, RGB |
| 24 | 1 | taper: how much the top face is pulled in, 0 to 255 (250 makes a near point, for roofs, trees and lamps); 64 or less is drawn as a plain box |
| 25 | 1 | flags: bit 0 cannot be stood on, bit 1 detail (left out when far), bit 2 child (drawn with the nearest earlier box that is not a child) |

Types 0, 1, 2, 5 and 6 are solid unless flag bit 0 is set. The current levels do not use types 3
and 4.

Gem, 6 bytes: x, y, z.

Crab, 12 bytes:

| Offset | Size | Field |
|---|---|---|
| 0 | 6 | centre of its walk x, y, z |
| 6 | 1 | axis: 0 walks along x, any other value along z |
| 7 | 1 | unused (0) |
| 8 | 2 | range (1/16 unit) |
| 10 | 2 | period, in ticks |

Sky item, 14 bytes:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | compass direction (1024 a turn) |
| 2 | 2 | half width, in the same angle units |
| 4 | 2 | height (scaled with the picture width) |
| 6 | 1 | kind: 0 mountain with a snow cap, 1 mesa with a flat cap, 2 cloud (drifts slowly) |
| 7 | 1 | unused (0) |
| 8 | 3 | body colour, RGB (the shaded side is derived from it) |
| 11 | 3 | cap colour, RGB |

### Save file layout

`Pip's Island Prefs` holds the `Prefs` structure of `game.c` as the 68k compiler lays it out,
big-endian, 532 bytes. A file that is too short, or has another magic number or version, is
ignored and the defaults are used; values out of range are corrected when the file is read.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `PipP` |
| 4 | 2 | version, 3 |
| 6 | 2 | current slot, 0 to 2 |
| 8 | 2 | picture size: 0 Small, 1 Medium, 2 Large, 3 Wide |
| 10 | 2 | interlaced, 0 or 1 |
| 12 | 2 | music, 0 or 1 (default 0) |
| 14 | 2 | sound effects, 0 or 1 (default 1) |
| 16 | 172 x 3 | the three slots |

Slot, 172 bytes:

| Offset | Size | Field |
|---|---|---|
| 0 | 2 | used, 0 or 1 |
| 2 | 2 | highest unlocked level (0 is level 1-1) |
| 4 | 2 | current level |
| 6 | 2 | fur, 0 to 7 |
| 8 | 2 | outfit, 0 to 5 |
| 10 | 2 | spare |
| 12 | 4 x 32 | best time per level, in ticks (0: not finished) |
| 140 | 1 x 32 | per level: bit 0 finished, bit 1 sun shard found, bit 2 time beaten |

Progress is kept by level position, so reordering the levels in `PLAN` moves existing progress
to other levels.

## Designing levels

The levels are written by hand in `lcgame/tools.py`, one function per level, one call per
platform. The `Builder` lays out the route step by step from the previous platform, refuses
jumps that cannot be made and platforms that overlap, and writes the route as way-points for the
test player.

### Builder calls

Sizes, gaps and heights are in world units. `turn` is +1 for a right turn and -1 for a left
turn, taken before the platform. `heading` is 0 (+z), 1 (+x), 2 (-z) or 3 (-x).

| Call | Parameters (defaults) | Places |
|---|---|---|
| `start(heading, top=1.0)` | | The 6 x 6 start platform at the centre, Pip facing `heading`. |
| `p(l=4.5, w=4.5, gap=1.4, rise=0.0, turn=0, lat=0.0, gem=True, crab=False, stone=False)` | `l` along the route, `w` across, `lat` sideways offset, `stone` uses the theme's stone colours | A platform, with a gem 0.9 above its centre unless `gem=False`, and a crab walking along it if `crab=True`. |
| `star(dx=0.0, dz=0.0, up=2.3)` | offset from the centre of the last platform | The sun shard above the last platform. |
| `check(l=5, w=5, gap=1.4, rise=0.0, turn=0)` | | A checkpoint platform. |
| `mover(rng=1.5, gap=1.2, rise=0.0, period=280, size=3.0)` | `rng` half the travel, `period` in ticks | A platform moving along the route. The gap to the next platform is measured from the end of its travel. |
| `slider(rng=1.5, gap=1.4, rise=0.0, period=280, turn=0, size=3.2)` | | A platform moving across the route. |
| `lift(rng=1.4, gap=1.3, period=340, turn=0, size=3.0)` | | A platform moving up and down by `rng` on each side of its middle; its lowest point is level with the previous platform, and the `rise` of the next platform is measured from 0.3 below the top of its travel. |
| `spring(gap=1.0, rise=0.0, turn=0)` | | A 2.2 x 2.2 spring. |
| `goal(gap=1.5, rise=0.6, turn=0)` | | The 5.5 x 5.5 last platform with the golden pad and a stone pillar topped by a gold lamp. |
| `isle(at, side, dist=8.0, w=5.0, tall=2.2)` | `at` platform number (0 is the start), `side` -1 left or +1 right | A scenery islet with a theme plant (tree, cactus or crystals) beside a platform. If none of five positions is free, it is left out with a message. |
| `box(a, b, top, side, kind, axis, rng, period, taper, ghost, child)` | low level | One raw box. |

The skyline (eight mountains or mesas and five clouds) is made from the level number and theme
by `skyline()`. The themes are `meadow`, `desert`, `snow` and `ember` in `THEMES`.

### Rules the builder enforces

`tools.py` stops with `level <name>, step <n>: <reason>` when a rule is broken:

| Rule | Limit |
|---|---|
| Normal jump | rise at most 1.3, gap at most 2.1, and not a rise above 0.9 with a gap above 1.9 |
| Jump after a spring | rise from 3.0 to 4.4, gap at most 1.6 |
| After a mover | no turn on the next platform |
| Overlap | a new platform (with the whole sweep of a moving one) keeps 0.8 clear of every earlier platform except the previous one, and 0.2 clear of the previous one, unless their heights differ by 6 or more |
| Distance | within 96 units of the centre |
| Height | platform tops at least 0.9 above the water |
| Sun shard | exactly one per level, over the platform with 0.5 to spare, 2.0 to 2.5 above it |
| End | the last way-point must be the goal |

Platforms with a top at or below 3.2 reach down to the water; higher ones (and every moving
platform) are slabs 0.5 thick.

The builder does not check the engine's limits: at most 128 boxes, 32 gems including the shard,
8 crabs and 24 sky items per level, and at most 64 way-points for the test player. `eng_load()`
refuses a level beyond them. `tools.py` prints the counts of each level; today's largest levels
use 46 boxes, 20 gems, 8 crabs and 34 way-points.

### Adding a level

1. Write a function in `tools.py`:

   ```python
   def harbour_walk(b):          # what the level is about
       b.start(0)
       b.p(5, 5, 1.2, 0.3); b.p(6, 5, 1.3, 0.4, crab=True); b.star(1.5, 1.2)
       b.check(5, 5, 1.4, 0.5, turn=1)
       b.mover(1.6, 1.2); b.p(4.5, 4.5, 1.2, 0.3)
       b.goal(1.5, 0.6)
       b.isle(1, -1); b.isle(3, 1, 9)
   ```

2. Add `("meadow", "Harbour Walk", harbour_walk)` to `PLAN`. The position in `PLAN` gives the
   world and the number (six levels a world); the name gets its `1-1` prefix from it.
3. Add a line `harbour_walk <seconds>` to `lcgame/host/par.txt`. Without one, the time to beat
   is 20 seconds plus 3 seconds per way-point.
4. Regenerate and test (next section), then build and install.

The game reads up to 32 levels. World names, tunes and story texts exist for four worlds only,
so a level beyond the 24th would start a fifth world that borrows the first world's name and
tune.

### Regenerating and testing

Needs Python 3.10 or later and a C compiler.

```sh
cd lcgame
python3 tools.py                          # writes src/levels.r, src/sintab.h, host/levelNN.bin and .way
cd host
cc -O2 -o host host.c ../src/engine.c -lm
./host 1 bot                              # plays level 1 with the test player
for n in $(seq 1 24); do ./host $n bot || echo "level $n not finished"; done
```

A good result is one line per level with `FINISHED`, all gems (for example `gems 10/10`) and
`shard yes`:

```
level  1 1-1 First Steps        FINISHED  time  15s  falls 0  gems 10/10  shard yes  way-point 12/13
```

### Times to beat

`lcgame/host/par.txt` has one line per level: the name of the design function and the time to
beat in seconds. `tools.py` writes it into the level header. A comment in `tools.py` says the
file comes from the test player through a `partimes.sh` script; that script is not in this
repository, so edit `par.txt` by hand. The test player prints its own time for each level
(`time` in its output), which can serve as a comparison.

## Testing and profiling tools

All of these run on a modern computer, in `lcgame/host/`, after `python3 tools.py` has written
the `levelNN.bin` and `levelNN.way` files.

### Test player and key scripts (`host.c`)

```sh
./host <level> bot [every]       # play with the test player; save a frame every <every> ticks
./host <level> "<script>"        # hold keys for a number of ticks: l r u d j; s saves a frame
```

- The test player follows the way-points of the level, jumps at platform edges, detours to jump
  for the sun shard, and gives up after 400 seconds of game time (`STUCK`). The exit status is 0
  when the level is finished.
- Frames are 384 x 256 and are saved as `f00.pgm`, `f01.pgm` and so on, at most 12 per run.
  `./host 1 bot 120` saves one every two seconds of play.
- Script example: `./host 1 "u120 uj20 u40 s"` walks forward for two seconds, jumps while
  walking, walks on and saves a frame.
- `WHY=1` prints where the first falls happened and where the player got stuck; `TRACE=<ticks>`
  prints the position for each of the first ticks.
- `LACE=1` turns interlacing on. With it and a frame interval above 12 ticks, the frame before
  is also drawn, so that a saved frame mixes two fields as the screen would.

### Contact sheet (`topng.py`)

```sh
python3 topng.py 4               # needs Pillow; 4 frames a row
```

Reads every `f*.pgm`, maps the indices to the Mac system palette and writes `sheet.png`.

### Benchmark and checksum (`bench.c`)

```sh
cc -O2 -o bench bench.c ../src/engine.c -lm
./bench <level> <frames> [w h] [walk]
./bench 1 14
./bench 1 14 256 144 walk        # Wide view, walking (any sixth argument turns walking on)
LACE=1 ./bench 1 14              # interlaced
```

It waits 30 ticks, then renders the given number of frames, 7 ticks apart, and prints
`level 1 frames 14 checksum xxxxxxxx`. The default picture is 256 x 192. Built both for the host
and for the 68020 (see the profiler), the checksums show whether the two builds draw the same
picture.

### Sounds as WAV files (`wav.c`)

```sh
mkdir -p sounds
cc -O2 -o wav wav.c ../src/sound.c
./wav
```

Writes `sounds/fx-jump.wav` to `sounds/fx-win.wav` and `sounds/music-world1.wav` to
`music-world4.wav`, and prints their lengths and sample ranges.

### 68020 profiler (`prof68`)

`lcgame/prof68` compiles `bench.c` and the engine with a 68020 cross-compiler, runs it under
`qemu-m68k -cpu m68020`, and prints the instructions executed per frame for each function. It
counts instructions, not cycles. It needs a Docker image built once:

```sh
cd lcgame
docker build -t m68ktest host/m68k
./prof68 1                       # level 1, Small view, standing still
./prof68 1 256 144 walk          # extra arguments go to bench
TOP=20 ./prof68 1                # a longer table
```

The first line printed is the benchmark checksum of the 68020 build for 14 frames, to compare
with `./bench <level> 14` on the host. The table is the difference between a 14-frame run and a
4-frame run, divided by 10, so that start-up is left out. `prof.syms` and `prof.counts` are left
in `host/`.

## Optimisation notes

What made the game fast enough on the LC:

- The polygon filler is written in 68020 assembly (`fill_rows` and `fill_rows_clip` in
  `engine.c`). It writes whole long words from wherever a row starts, since the 68020 allows
  odd addresses.
- The hero is drawn once per pose as a cached sprite instead of as up to 16 boxes every frame.
- Objects are grouped with their platform, so one visibility test and one place in the drawing
  order serve several.
- Clipping against the sides of the screen was moved into the row filler; only faces that cross
  the viewer's plane are clipped in 3D.
- The dither patterns are prepared once per material (and per haze level) when a level loads.
- The view distance is 32 units, with haze hiding the cut-off; far small scenery is left out.
- The sky above the horizon is kept between frames.
- Interlaced drawing halves the rows drawn per frame.
- Outside the engine: the picture goes straight into screen memory when possible, and
  `WaitNextEvent` is called only every half second during play.

Things that were tried and made it slower on the real machine:

- redrawing only what changed (dirty tiles);
- `MOVEM` block moves for clearing and copying memory; the plain unrolled loops in `eng_copy`
  and `eng_fill` measured 10 frames a second against 9.

## Development aids

These are for development only and are not in any menu.

- **Tab** during play shows a timing line in the status bar instead of the usual text, updated
  every six seconds:

  ```
  <fps> fps <events> <rules> <drawing> <copy> | <s0> <s1> <s2> <s3> <s4> <s5>
  ```

  The first number is frames a second. The next four are tenths of a tick per frame spent on
  events, game rules (including sounds and the music queue), drawing and copying to the screen.
  After the bar come six engine stages, also in tenths of a tick per frame: background, backdrop
  (sky shapes, glints and far boxes), visibility and drawing order, picking the next object,
  boxes, and models (gems, crabs and Pip). Tab again hides it.
- **!** typed while the timing line is shown ends the level as finished, as if every gem had
  been taken and the golden pad reached. It is recorded in the saved game like a real finish
  (including the time star if the clock is within the time to beat), so use a spare slot.
- `lcgame/lcrun <name>` uses the timing line to take a measured screenshot on the Mac (see
  [Building](#building)).

## Known limits

- Sound has not been verified by ear on the real machine, whose internal speaker is dead.
  `host/wav.c` writes the same sounds as WAV files so that they can be heard on another
  computer.
- Only the Small and Wide views have been measured on the LC; Medium and Large have not.
- The fast copy to the screen needs 256 colours with the standard system palette and the window
  on a 4-pixel boundary; in any other case the game is slower.
- Below six frames a second the game runs slower than real time.
- While a level is played, other applications get time only every half second.
- The drawing order has no depth buffer; when the ordering rules form a cycle, one constraint
  is skipped, which can show as an object drawn in front of something that should hide it.
- World names, tunes and story texts exist for four worlds; the game reads at most 32 levels.
- The level builder does not check the engine's per-level limits; a level beyond them is refused
  when it is loaded.
- `tools.py` refers to a `partimes.sh` script for the times to beat that is not in this
  repository.
