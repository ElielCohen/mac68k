---
name: lc-remote
description: Drive the real Macintosh over the network with lcagent/lc.py - list and copy files, launch and quit applications, take screenshots, click and type. Use for anything that has to happen on the Mac itself or be checked on its screen.
---

# Driving the Mac with lc.py

`lcagent/lc.py` talks to LCAgent, which must be running on the Mac (it lives in the
System Folder's Startup Items). Default address `10.0.0.240`, port 6800; another address:
`python3 lcagent/lc.py --host <address> <command>`.

## Commands

| Command | Does |
|---|---|
| `ping`, `info`, `vols`, `procs` | Is it there; system facts; disks; running programs (last column 1 = in front) |
| `ls "<path>:"` | List a folder |
| `get "<mac path>" <local>` / `put <local> "<mac path>"` | Copy a file. `put` unpacks a MacBinary `.bin` into both forks |
| `rm`, `mkdir`, `rename "<path>" "<new name>"` | File management |
| `launch "<path>"` | Start an application |
| `shot out.png` | Screenshot as PNG |
| `click x y [count]`, `move x y` | Mouse, in screen pixels |
| `key <char> [mods]` | One key; `mods` letters: `c` command, `s` shift, `o` option, `k` control. Names: `return`, `esc`, `tab`, `space`, `delete` |
| `type "<text>"` | A string of keys |
| `quitapp <signature>`, `front <signature>` | Ask an application to quit / bring it forward |
| `restart`, `shutdown` | Through the Finder |
| `update LCAgent.bin` | Replace LCAgent with a new build |

Run `python3 lcagent/lc.py --help` for the authoritative list.

## Rules that save a walk to the Mac

1. **One connection at a time, about 3 seconds apart.** A second call too soon fails with
   "Connection refused". In a script: `L() { python3 lcagent/lc.py "$@" | tail -1; sleep 3; }`.
2. **Command-Q goes to the front application.** Before `key q c`, run `procs` and confirm
   the application you mean to quit is the one in front. If LCAgent is in front, Command-Q
   quits LCAgent and remote control is gone until someone relaunches it by hand.
3. **`quitapp` is not honoured by every application.** If it returns an error, bring the
   application forward and use rule 2.
4. **A running application cannot be replaced.** Quit it, check with `procs`, then `rm` and
   `put`.
5. **Mac paths use colons**: `Disk:Folder:File`; a folder path ends with a colon. Quote
   them: they contain spaces and apostrophes.
6. **Screenshots are the only eyes.** After a launch, wait (10 seconds or more for a large
   application on this machine), take a `shot`, and read the picture before saying it
   worked.
7. **Long sequences time out.** Keep a chain of calls under about two minutes, or split it.
8. **Control characters** for `key`: pass them literally, for example `key $'\x1e'` for the
   up arrow (0x1C left, 0x1D right, 0x1E up, 0x1F down).

## Typical sequences

```sh
L() { python3 lcagent/lc.py "$@" | tail -1; sleep 3; }

# install and start an application
L put dist/Web.bin "MACINTOSH LC:Tools:Web"
L launch "MACINTOSH LC:Tools:Web"; sleep 15
L shot out.png

# quit the front application safely
python3 lcagent/lc.py procs | grep "Web"      # last column must be 1
sleep 3; L key q c
```

If the Mac stops answering: it may be busy (a modal dialog, a program that does not yield
time), LCAgent may have been quit, or the Mac is off. Do not retry in a loop; say so.
