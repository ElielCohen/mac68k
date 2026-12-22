Notes for the chat about this Macintosh: only what it cannot find out by itself.

The relay already reads the model, processor, system version, memory, screen, network
address, disks and running programs from the Macintosh each time, and knows where it runs
itself. Do not repeat those here: a written value goes stale, a reading does not.

Copy this file to lc-notes.md in the relay's data folder (next to relay.py when it runs
directly; data/lc-notes.md beside the compose file for the container), delete these lines
and write what applies. Examples of what belongs here:

- Repairs and faults: "the internal speaker is silent, use headphones".
- Hardware the system cannot report: what is in the expansion slot, the SCSI adapter and
  which SCSI ID is which disk, the kind of memory modules and the maximum the board takes.
- Things that must not be done: "these extensions hang the Mac at startup: ...".
- What is where: which disk holds the second System Folder and what it is for.
- Preferences: language to answer in, how much detail.
