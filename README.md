# MEGASPUTM - Graphic Adventure Engine for the MEGA65

MEGASPUTM is a re-implementation of the SPUTM interpreter for the MEGA65, similar to what you might know from ScummVM. The current engine version was developed and tested to support the original Amiga game files of Zak McKracken (English or German version). It also supports playing with C64 SID sounds if the D64 image files of the original English C64 version are provided.

## Quick Start Steps ##
- Copy all three D81 files from the MEGASPUTM release ZIP archive to the root folder of the SD card: ZAK1.D81, ZAK2.D81, and ZAKSAVES.D81. Do not use subdirectories for this, as this will lead to problems later on in the game.
- Put both Zak McKracken Amiga disk files (.adf, English or German version) in the root directory of the SD card
- Optional, for the SID sound version: Put both Zak McKracken C64 image files (.d64, English version!) into the root of the SD card. Ignore the "Boot Disk"; only the other two disk images are required.
- Mount zak1.d81 and type BOOT
- In the setup utility, click "Start"
- Enable "Extract rooms"
- Optional: Enable "Build SID sounds" if you have the D64 images on the SD card and want to build the SID sound version
- Optional: Enable "Validate disks" to do a final check of the resulting D81 disk images
- Click "Next >"
- Select "zak1.d81" as "D81 disk #1" and "zak2.d81" as "D81 disk #2"
- Select the two original Amiga .adf images for "ADF disk #1" and "ADF disk #2"
- Optional: Select the two C64 .d64 images for "D64 disk #1" and "D64 disk #2"
- Click "Next >"

Wait until the images have been created and click "Done", then click "Exit".

Mount "ZAK1.D81" and type BOOT to start the game.

## User Guide ##
A comprehensive [User Guide](userguide/UserGuide.md) with more details on installation and configuration of the game is available in this repository.

## Prerequisites for building from source

To compile the codebase, you will need the following tools:
- [Calypsi 5.18 compiler](https://www.calypsi.cc)
- [CC1541](https://bitbucket.org/ptv_claus/cc1541/src/master/)

The code was developed using macOS, but it should be possible to amend the Makefile to let it run on other operating systems as well.

## Special Thanks
Special thanks to the ScummVM Team! MEGASPUTM was made possible thanks to their extensive wiki and codebase, which provided invaluable insights into the details of SCUMM games.

## Downloads
You can download release images of the engine from the [MEGA65 filehost](https://files.mega65.org?id=744279a9-7ee4-40c7-b34d-26d4c06d4685).
