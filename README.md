<a href="https://frank2350.com/"><img src="https://raw.githubusercontent.com/rh1tech/frank/master/.github/frank-banner.svg" alt="FRANK: small boards that run old computers and consoles. frank2350.com, rh1.tech, by Mikhail Matveev" width="100%"></a>

<p align="center"><a href="https://frank2350.com/"><b>frank2350.com</b></a> · <a href="https://frank2350.com/firmware">All firmware</a> · <a href="https://rh1.tech/">rh1.tech</a></p>

# FRANK Apple

Apple IIe emulator for RP2350 boards with 8 MB of PSRAM, built with
[frank-sdk](https://github.com/rh1tech/frank-sdk). HDMI, VGA or composite
video, sound over HDMI or the board's DAC, disk images from an SD card, and a
PS/2 or USB keyboard.

## Screenshots

<p align="center">
  <img src="screenshots/screen1.png" width="45%" alt="Welcome screen" />
  <img src="screenshots/screen2.png" width="45%" alt="F11 disk browser" />
</p>
<p align="center">
  <img src="screenshots/screen3.png" width="45%" alt="F12 menu over a paused game" />
  <img src="screenshots/screen4.png" width="45%" alt="Settings" />
</p>
<p align="center">
  <img src="screenshots/screen5.png" width="45%" alt="80-column text at full resolution" />
  <img src="screenshots/screen6.png" width="45%" alt="Prince of Persia title" />
</p>

## Features

- Apple IIe with a 65C02: 40- and 80-column text, lo-res, hi-res and double hi-res graphics
- 80-column text at its full resolution on HDMI and on VGA (640×480 output)
- HDMI on every board, plain DVI for older monitors, VGA on M1, M2, PB and OP, composite NTSC on M2 and PB
- Sound over HDMI, I2S or PWM, chosen in the F12 settings
- Two Disk II drives with DSK, DO, PO, NIB, WOZ and BDSK images; writes are kept
- 640×480 menus over the paused Apple: F11 the disks (folders, a disk's catalog, start, insert, eject,
  write-protect, delete), F12 the menu and the settings
- A CRT look: scanlines, or an aperture grille
- PS/2 keyboard, USB keyboard, NES/SNES and USB gamepads

## Boards

| Board ID | Board | Video |
|---|---|---|
| `m2` | FRANK M2 / Murmulator 2.0 | HDMI, VGA, composite |
| `pb` | FRANK PGA rev B | HDMI, VGA, composite (one pin) |
| `m1` | Murmulator 1.x with a Pico 2 | HDMI, VGA |
| `na`, `nb` | FRANK Next rev A, rev B | HDMI |
| `fz` | FRANK Z0 | HDMI |
| `fn` | FRANK Nano | HDMI |
| `z0` | Waveshare RP2350-PiZero | HDMI |
| `op` | Olimex PICO-PC with a Pico 2 and PSRAM | HDMI, VGA |
| `af` | Adafruit Fruit Jam | HDMI |
| `ol` | Olimex RP2350pc | HDMI |

Every board needs 8 MB of PSRAM, because the disk caches live there. RP2040
boards and boards without PSRAM are not supported.

On M1, M2, PB, OP, NA, NB and OL the native USB port is the keyboard and gamepad
host. On FZ, FN and AF the keyboard goes on the PIO-USB port; on Z0 both USB-C
sockets take a keyboard, a hub or a gamepad.

## Installing

1. Download the UF2 for your board and video output from the
   [releases](https://github.com/rh1tech/frank-apple/releases). The files are
   named `frank_apple_<board>_<video>_<MHz>_<version>.uf2`. The video is
   `hdmi`, `vga`, `composite` or `cvbs` (PB's one-pin composite). Each comes
   at 252 MHz and at 504 MHz (overclocked); composite is 504 MHz only, `cvbs`
   501 MHz. The `hdmi` image sends plain DVI
   while the sound output is not HDMI, which is the default (Auto):
   choosing HDMI sound in the settings (F12) turns the HDMI link on. For a
   monitor that shows nothing of the HDMI picture, hold DEL while the board
   starts (a wireless keyboard: press it again a second later): that boot is
   plain DVI.
2. Hold BOOTSEL, plug the board in and copy the UF2 to the RP2350 drive, or run
   `picotool load -f FILE.uf2`.
3. Format an SD card as FAT32 and put disk images in `/apple`.
4. Put the //e's ROMs in `/apple/roms`. They are not part of the firmware: use
   dumps of your own machine.

   | File | What | Size | CRC32 |
   |---|---|---|---|
   | `apple2e.rom` | the enhanced //e's ROM, C000-FFFF | 16 KB | `1d70b193` |
   | `video.rom` | the enhanced //e's video ROM (US) | 4 KB | `2651014d` |
   | `disk2.rom` | the Disk II card's boot ROM (P5) | 256 bytes | `ce7144f6` |

   `apple2e.rom` can also be the two 8 KB chips, `342-0304-a` and `342-0303-a`.
   Without the ROMs the firmware shows which files are missing, and starts when
   they are there.

## Using it

| Key | Action |
|---|---|
| F11 | Disks (gamepad: Select) |
| F12 | Menu: resume, disks, restart, settings (gamepad: Home or Start+Select) |
| F9 | Show the emulation speed |
| Scroll Lock | Turbo on or off |
| Ctrl+Alt+Delete | Reset the Apple II (gamepad: Start+A+B) |
| Keypad, Ctrl, Alt | Joystick and its buttons |

Among the disks, the arrows move, letters jump to a name, and Enter opens a
folder or puts the disk in drive 1 and starts it. Insert (gamepad: X) asks for
more: either drive with the program running on, eject, write-protect, make the
cache again, or delete. Esc goes up a folder, F11 back to the Apple. A disk
goes in write-protected unless you turn that off, there or in the settings.
Any key but DEL skips the welcome screen; the settings can turn it off.

Each image is converted once to a `.bdsk` cache beside it. Writes go to the
cache, not to the original image, so keep both files when you move a saved
disk. "Make its cache again" discards the saved changes.

Settings are saved to `/apple/frank-apple.cfg` on leaving the menu. The CPU
clock (252, 378 or 504 MHz) is applied by restarting the board; the clocks a
build cannot run are not offered. If the board does not start at the new
clock, the next start goes back to the image's own clock. The CRT look needs a
640×480 output, so it is not on composite or in a murm DVI build; on M1 and Z0
it is best at 504 MHz.

## Building

Install CMake, the Arm GNU toolchain and the Pico SDK 2.x, and set
`PICO_SDK_PATH`. Clone with submodules:

```sh
git clone --recursive https://github.com/rh1tech/frank-apple
./build.sh                                  # M2, HDMI
./build.sh --board M1 --video vga
./build.sh --board NB
./build.sh --board M1 --video dvi --cpu 504
./build.sh --video composite                # M2 only, runs at 504 MHz
./build.sh --board PB --video cvbs          # one-pin composite, 501 MHz
./build.sh --console usb --host none        # USB serial console, no USB keyboard
```

`./build.sh --help` lists the options. Each configuration builds in its own
folder under `build/`. `./release.sh` builds every board and output into
`release/`, named with the version in `src/version.h`. `./flash.sh FILE.uf2`
loads an image with picotool.

A build with a console takes `upload SIZE CRC32 /PATH` to copy a file to the SD
card over the serial port. Existing files are never overwritten.

## License and credits

MIT License; see [LICENSE](LICENSE). The menus in `src/ui`, shared with the
other FRANK firmwares, are GPL-2.0-or-later. The emulator core is
[MII](https://github.com/buserror/mii_emu) by Michel Pollet, with Apple II
details from [Apple2TS](https://github.com/ct6502/apple2ts). Hardware support
comes from [frank-sdk](https://github.com/rh1tech/frank-sdk).
