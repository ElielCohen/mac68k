---
name: mac-setup
description: Guide a person, step by step, through preparing the SD card for a ZuluSCSI or BlueSCSI adapter, connecting a 68k Macintosh to Wi-Fi with the DaynaPORT driver and MacTCP, and installing LCAgent for the first time. Use when someone is starting from a bare Mac or the network does not work.
---

# First setup of the Mac

The person is in front of a 35-year-old computer and you cannot see its screen until
LCAgent runs. Reference: `docs/zuluscsi-setup.md`.

## How to guide

- One step at a time; ask what they see before the next step.
- Ask for the model, the system version (Apple menu > About This Macintosh) and the amount
  of memory first: they decide between MacTCP and Open Transport and what will fit.
- Prepare files for them where you can: `sdcard/zuluscsi.ini.example` is the starting point
  for the card's settings. They type the Wi-Fi password into the file themselves; do not
  ask for it and do not write it anywhere in the repository.
- Menu and folder names on the bootstrap disk vary between versions of that image: describe
  what to look for, and adapt to what they report.

## Order

1. SD card: `zuluscsi.ini`, the bootstrap disk image as `HD1.hda`, a blank `HD2.hda`,
   an empty `NE4.img`, a `shared` folder.
2. Mac off, card in, adapter on the SCSI port, Mac on: two new disks on the desktop.
3. MacTCP present? If "TCP/IP" shows instead, switch to Classic Networking.
4. DaynaPORT driver from the mounted disk image; restart.
5. MacTCP settings: manual address, class and mask, gateway, name server; restart.
6. MacTCP Ping to the gateway, then to an outside address.
7. `dist/LCAgent.bin` into `shared/`, downloaded on the Mac with BlueSCSI SD Transfer, placed
   in `System Folder:Startup Items`, launched.
8. From the computer: `python3 lcagent/lc.py --host <address> info`. From here on you can
   see the screen (`shot`) and install the rest yourself.

## Diagnosing

| They report | Look at |
|---|---|
| No new disks | `zululog.txt` on the card; SCSI ID clash with the internal disk; termination power (power the adapter by USB) |
| Ping to the gateway fails | Wi-Fi name and password in `zuluscsi.ini`; 2.4 GHz only; the address is in the right network and free |
| Gateway answers, outside does not | Gateway address in MacTCP |
| Names do not resolve | The name server entry: domain `.`, an address, "Default" ticked |
| The Mac hangs at startup after installing things | Restart holding Shift (extensions off) and remove the last extension added |
| `lc.py` says connection refused | LCAgent is not running, or another connection was made less than 3 seconds ago |

Do not suggest software downloads from sites that distribute commercial software without
its owner's permission.
