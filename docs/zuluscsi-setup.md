# Setting up the Mac: ZuluSCSI, disks, Wi-Fi and MacTCP

This guide takes a Macintosh LC with a working System 7 on its internal disk to the point
where it has extra disks on an SD card and an address on the home network. It describes
the one setup this repository was tested with; names of folders on the bootstrap disk may
differ in other versions of that image.

## What you need

| Item | Notes |
|---|---|
| Macintosh LC (or similar 68k Mac) | System 7.1 or 7.5.3. The LC tested has 4 MB of RAM |
| ZuluSCSI Pico with Wi-Fi | On the external DB25 SCSI port. The BlueSCSI v2 "Pico W" firmware family uses the same files |
| Micro SD card | FAT32 or exFAT. An old class 4 card works; the LC's SCSI port (about 1.5 MB/s) is the limit |
| 2.4 GHz Wi-Fi network, WPA2 | The adapter does not do 5 GHz |
| A free address on your network | The examples use `10.0.0.240`, gateway `10.0.0.1` |

## The SD card

Files in the root of the card:

| File | Becomes | Contents |
|---|---|---|
| `zuluscsi.ini` | settings | Mac mode, Wi-Fi name and password, file transfer. Start from [`sdcard/zuluscsi.ini.example`](../sdcard/zuluscsi.ini.example) |
| `HD1.hda` | SCSI disk, ID 1 | The "BlueSCSI Bootstrap" disk image published by the BlueSCSI project: MacTCP, the DaynaPORT driver, a Wi-Fi desk accessory, StuffIt, Fetch, old browsers, disk tools |
| `HD2.hda` | SCSI disk, ID 2 | A blank disk image for your own software (500 MB here), formatted on the Mac |
| `NE4.img` | network adapter, ID 4 | An empty file. Its name alone makes the card present a DaynaPORT SCSI/Link adapter on ID 4 |
| `shared/` | file exchange | Files put here from a modern computer can be fetched on the Mac |
| `CD3.iso` (optional) | CD-ROM, ID 3 | Any ISO image |

The file name sets the device type and the SCSI ID (`HD1` = hard disk on ID 1). The
Mac's internal disk must be on another ID than the ones used here; it is normally 0.

The Wi-Fi password is stored in plain text in `zuluscsi.ini`. Never commit that file.

## Connecting

1. With the Mac off, put the card in the ZuluSCSI and the ZuluSCSI on the SCSI port.
2. If its light stays off at power-on, power the ZuluSCSI through its USB port: some
   Macs do not supply termination power on the SCSI port.
3. Switch the Mac on. The two disks appear on the desktop.

The ZuluSCSI writes `zululog.txt` in the root of the card at every start: read it there
when a disk does not appear.

## Network: once, on the Mac

Open Transport is too heavy for a 4 MB 68020. Use MacTCP.

### 1. MacTCP

- System 7.5.3 often has it already: look for **MacTCP** in Control Panels.
- If you see **TCP/IP** instead, Open Transport is active: run **Network Software
  Selector** (in Apple Extras), choose **Classic Networking**, restart.
- If neither is there, copy **MacTCP** from the bootstrap disk (`BlueSCSI PicoW Setup` >
  `MacTCP Setup`) into `System Folder:Control Panels` and restart.

### 2. The network driver

On the bootstrap disk, open `BlueSCSI PicoW Setup` > `DaynaPORT` and double-click the
DaynaPORT disk image so that it mounts on the desktop; the installer does not work from a
folder. Run the installer. If "Easy Install" complains about newer files, choose
**Customize** and install **DaynaPORT SCSI/Link** alone. Restart.

### 3. MacTCP settings

Open the MacTCP control panel, select the **Ethernet** icon, click **More...**:

| Setting | Value (example network `10.0.0.x`) |
|---|---|
| Obtain Address | Manually |
| Class | A (for a `10.x` address), then drag the **Subnet Mask** slider until it shows `255.255.255.0` |
| Gateway Address | `10.0.0.1` |
| Domain Name Server | domain `.`, address `1.1.1.1`, tick **Default** |

Click OK, type the **IP Address** (`10.0.0.240` here, any free address of your network),
close the panel and restart.

### 4. Test

Run **MacTCP Ping** (on the bootstrap disk) towards the gateway, then towards `1.1.1.1`.

To join another Wi-Fi network without touching the card, install the **Wi-Fi DA** desk
accessory from the bootstrap disk (`BlueSCSI Toolbox` > `wifi_da`) in the Apple menu.

## Getting files onto the Mac

| Method | When |
|---|---|
| **`shared/` folder** | Always works, needs no network. Put files (`.sit`, `.hqx`, `.bin`, `.img`, `.dsk`) in `shared/` on the card; on the Mac run **BlueSCSI SD Transfer** (bootstrap disk, `BlueSCSI Toolbox`) and download them to a disk. Expand archives with StuffIt Expander. Requires `EnableToolbox = 1` in `zuluscsi.ini` |
| **LCAgent** | Once it runs: `python3 lcagent/lc.py put file.bin "Disk:Folder:Name"` from a modern computer. See [lcagent.md](lcagent.md) |
| **Fetch (FTP)** | Once the network works, towards any FTP server |

The first copy of LCAgent goes through `shared/`: put `dist/LCAgent.bin` there, download it
on the Mac, and place the application in `System Folder:Startup Items` so that it starts
with the Mac.

## A second, lighter system for games

Many games of the period fail or stutter under System 7.5.3 with 4 MB. The tested setup
keeps a small System 7.1 folder on the second disk, with MacTCP and the DaynaPORT driver
copied in, and LCAgent in its Startup Items. Switch with the **Startup Disk** control
panel. Free memory for programs on the 4 MB LC: about 2.0 MB under 7.5.3, about 2.4 MB
under 7.1.

Extensions that had to stay off on the tested 7.5.3, or the Mac hung at startup: SCSIProbe
3.2, Foreign File Access, MountImage.

## What does not work

- Sites with HTTPS from the period browsers on the bootstrap disk (MacWeb, MacLynx): modern
  TLS is out of reach. That is what the [Web](web-browser.md) application is for.
- Open Transport on this machine (it needs a 68030 and more memory).
- 5 GHz Wi-Fi.
