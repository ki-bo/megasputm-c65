# MEGASPUTM/C65 - Graphic Adventure Engine for the C65

MEGASPUTM/C65 is a port of the MEGA65 MEGASPUTM engine for the C65. It is a re-implementation of the SPUTM interpreter for the MEGA65/C65, similar to what you might know from ScummVM. The current engine version was developed and tested to support the original Amiga or PC game files of Maniac Mansion (English, German or Spanish version). It also uses SID sounds from the original C64 version.

Note that this version runs on a C65 or the C65 core, but _not_ on the MEGA65 core! Get the MEGA65 engine at https://codeberg.org/kibo/megasputm .

## What You Need ##
- A C65 with a RAM Expansion Card of 1 MB or more. On the C65 core, set **RAM Expansion** to **1 MB REC** in the Settings menu
- Your own copy of the game for the Amiga or PC (the PC version can be purchased online)
- Disk images (D64) of both sides of the C64 version, for the SID music and sounds

## Quick Start Steps ##
- Use the C65 SCUMM Converter to create the game disks from your original disk images
- Copy the resulting mm.d81 file to your SD card (e.g. to /C65/SCUMM)
- Mount mm.d81 in the C65 core and type BOOT

## Prerequisites for building from source

To compile the codebase, you will need the following tools:
- [Calypsi 5.18 compiler](https://www.calypsi.cc)
- Python 3

`make c65` builds the engine.

The code was developed using macOS, but it should be possible to amend the Makefile to let it run on other operating systems as well.

## Special Thanks
Special thanks to the ScummVM Team! MEGASPUTM was made possible thanks to their extensive wiki and codebase, which provided invaluable insights into the details of SCUMM games.
