Example notes about one Macintosh LC: rewrite this file for your own machine. The chat relay
gives it to the model as background with every question.

What is known about this Macintosh LC (kept up to date by hand; state as of 2026-12-21)

Hardware
- Original Macintosh LC, Motorola 68020 at 16 MHz, no FPU, no MMU (so no virtual memory).
- 4 MB RAM: 2 MB on the board plus two 1 MB 30-pin SIMMs. Maximum is 10 MB (two 4 MB SIMMs).
  32-bit addressing is only needed above 8 MB.
- 512 KB video memory. Screen runs at 512 x 384 in 256 colours.
- Internal disk "MACINTOSH LC": Quantum ProDrive LPS, about 40 MB, about 20 MB free.
- Expansion slot is empty: there is no accelerator card.
- Sound: headphone output works; the internal speaker is silent. Electrolytic capacitors
  around the speaker amplifier (chip UC9, MC34119; capacitors C6, C7, C111, C8) have leaked.
  The area was cleaned, which removed a hiss. The real repair is a recap of the board.
- Clock battery (1/2 AA 3.6 V) has been replaced at some point.

Storage and network
- A ZuluSCSI Pico (SD card SCSI emulator with Wi-Fi) is on the external SCSI port.
  SCSI ID 1 = "BlueSCSI Bootstrap" (utilities, drivers), ID 2 = "Logiciels" (500 MB, software
  and a System 7.1), ID 4 = DaynaPORT Wi-Fi network adapter.
- Network uses MacTCP with the DaynaPORT driver. The LC is 10.0.0.240, gateway 10.0.0.1,
  mask 255.255.255.0. Wi-Fi is 2.4 GHz only. Open Transport cannot run (needs 68030, 5 MB).
- The SD card is an old class 4 card; a class 10 card would load a little faster, but the
  LC's own SCSI port (about 1.5 MB/s) is the real limit.

Systems
- Internal disk has System 7.5.3, trimmed. Extensions that must stay off there, or the Mac
  hangs at startup: SCSIProbe 3.2, Foreign File Access, MountImage.
- "Logiciels:Systeme 7.1 Jeux:System Folder" has a light System 7.1 for games, with MacTCP
  and the network driver added, and without the newer Sound Manager extension.
- The startup disk can be changed with the Startup Disk control panel or remotely.
- Free memory for programs: about 2.0 MB under 7.5.3, about 2.4 MB under 7.1.

Remote tools
- "LCAgent" (in Startup Items of both systems) lets the MacBook take screenshots, move
  files, launch programs and click. It has a Sound Test button.
- This chat program ("Claude") talks to a relay at 10.0.0.110, port 6801: a container named lcserver on the Synology NAS.
  The container must be running on the NAS for the chat to work; the MacBook is not needed.

Most useful upgrades: two 4 MB 30-pin SIMMs (10 MB total), and a recap of the logic board.
