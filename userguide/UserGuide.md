<div align="center">
<h1>
MegaSPUTM

for

Zak McKracken and
the Alien Mindbenders

User's Guide
</h1>
<h2>
Lead Programming

Robert Steffens

Additional Programming &
User Guide

Daniel England
</h2>
</div>


# Introduction

MegaSPUTM is an implementation of the SPUTM interpreter and virtual
machine for the MEGA65 which plays SCUMM games.

Specifically, this version of MegaSPUTM allows you to run Zak McKracken
and the Alien Mindbenders on your MEGA65. A setup utility, ZAKSETUP, is
also included with MegaSPUTM as is a run-time configuration tool,
ZAKCONFIG.

The setup utility allows you to extract and build the files you will
need to play the game on your MEGA65 and the configuration tool allows
you to change the game's run-time parameters.

# System Requirements

## Hardware

• MEGA65 R2 or later

 - Nexys variants are not supported due to Attic RAM requirements

 - The Xemu emulator is also currently unsupported for lack of certain
features

• Mouse connected to Port 1 for GUI interaction or Joystick connected to
Port 2

• SD card (meeting MEGA65 minimum specifications)

## Core & Expected ROM Minimums

• Core 0.96 with ROM 920395

• Core 0.97 with ROM 920411

# Getting Started

## Game Disks

You will need the two game disk images or copies of these images as
physical disks in order to play Zak McKracken with MegaSPUTM. You can
download the images from the MEGA65 FileHost or compile them for
yourself. A game saves disk image is also included.

Source Files: https://codeberg.org/kibo/megasputm/src/branch/main-zak

FileHost:
https://files.MEGA65.org/?id=744279a9-7ee4-40c7-b34d-26d4c06d4685

These images contain the ZAKSETUP utility, ZAKCONFIG tool and the
MegaSPUTM Zak program files. These images, most likely found as "D81"
files -- C64 1581 disk image files -- should be placed in the root of
your SD card if you are not using physical disks or can be used to
create the physical disks.

## Required 3rd Party Files

Additionally, you will need images of your original Zak McKracken disks.
These images will be in the form of "ADF" and "D64" files. An "ADF" file
stores the contents of an Amiga disk whilst a "D64" file stores the
contents of a C64 1541 disk.

You will need the original disk images to successfully extract and build
the files in order to play Zak McKracken on your MEGA65. It should be
noted that these files are not free and remain the property of The Walt
Disney Company. You are licensed to use MegaSPUTM only if you own the
original disks and images. The MegaSPUTM team cannot provide these
files. There are many different "cracked" versions of the disk images
available on the internet but these will be detected and rejected by
MegaSPUTM and ZAKSETUP.

In total, you will need up to four files files in addition to your game
disks in order to play Zak McKracken on your MEGA65. You will need at a
minimum, both of the ADF files from the Amiga version and additionally,
if you wish to experience the Ultimate SID Edition, you will need both
of the D64 game disk image files (not the boot disk) from the Commodore
64 version as well.

In order to use these files, you will need to place them on the root
directory of your default SD card in your MEGA65.

## First-Time Setup

You will need to run the ZAKSETUP utility at least once in order to run
MegaSPUTM and Zak McKracken (or perform the necessary transfers
yourself). The ZAKSETUP utility will automatically run if the disk
images do not contain the expected files such as at the first boot.

## Booting

To start from physical disk images, simply insert the first disk into
the MEGA65 drive and turn the machine on.

To start from disk image files, perform the following commands after
booting to MEGA65 BASIC:

MOUNT"ZAK1.D81"

RUN"\*"

## Anytime Setup

It is possible to relaunch the ZAKSETUP utility by holding F1 while
booting the game. You may wish to use this feature to add or remove the
C64 sounds, for example.

## Run-Time Configuration

You can launch the configuration tool, ZAKCONFIG, by holding the F3 key
while booting the game.

# ZAKSETUP

## Peripherals

The ZAKSETUP utility is a Graphical User Interface type program where
the user controls what happens by interacting with "controls" or
"widgets" on the screen using either the keyboard or mouse (joystick
support is planned). The mouse should be connected to Port 1. You will
need to refer to the MEGA65 documentation in order to properly configure
your mouse for this port.

## On-Screen Controls

The controls on the screen are either interactive or for display of
information. Use the mouse to move to and "pick" controls or navigate
using the cursor keys and tab key on the keyboard; there is a special
control called the "Active Control" which will receive the keyboard
input. "Buttons" can be "clicked" or "pressed" with the mouse button or
by using the Return key.

The effect of pressing a button can also be achieved on the keyboard
using "Accelerator" keys. There is generally a highlighted character on
a button which, when the key for it and the System (MEGA) key are
pressed together, will cause the same effect as activating and pressing
the control. Take note of these Accelerators as getting used to using
them will increase your efficiency and control of the application.

## Usage

The utility functions are divided into "Pages" which can be navigated
using the "Next" and "Cancel" buttons. On each page, a set of related
tasks are available to the user. The ZAKSETUP utility has four pages.
The Welcome or Start page, the Configuration page, the Browser page and
the Processing page. The application always starts at the Welcome page.

You may notice that the Cancel and Exit buttons do not have an
Accelerator. This is because the Escape key ("Esc") can be used to
access these buttons.

## Start

If ZAKSETUP has started because the game disks are not valid (such as at
the first boot), a small message about the error that has occurred is
displayed and you are prompted to provide the 3^rd^ party files. Simply
click the "Start" button to proceed, which has been made selected by
default. Pressing Return will also continue from this dialogue.

##

## Welcome Page

![](./pictures/10000000000002D0000001E0E2A556AD.webp)

The first task is to select the operations you wish to perform with the
utility. The utility is capable of three different processes plus a
configuration step. The processes will be performed at the processing
step or from the Processing page. If an action cannot be taken, an error
message is displayed under the page headings. Click the buttons in order
to select or de-select the processing type from being performed. Click
"Next" to continue to the Configuration or Processing pages.

The Configuration step will always be required when the application is
first run. On subsequent runs, the configuration may optionally be
selected for new details or unselected and the existing details will be
reused.

![](./pictures/10000000000002D0000001E048D1BE04.webp)

The current theme (colour settings) can be changed by
clicking the "Theme" button.

### Configure

Allows you to provide configuration details about the image files via
the Configuration page.

### Extract Rooms

Will perform this process on the Processing page to Extract the "Room"
files (LFL files) from the Amiga ADF files and place them on the D81
images or floppy disks.

### Build SID Sounds

When this process is selected, the D64 files are required and are used
to create a special room file with the sounds from the C64 version for
use by Ultimate SID Edition of MegaSPUTM ZAK.

### Validate Disks

A Processing step can be performed to ensure that the D81 disk files are
in fact correct.

## Configuration Page

![](./pictures/10000000000002D0000001E06F16904E.webp)

Here the information for the various files are provided to the utility.
You will need to supply at least one D81 file and optionally the ADF
files and D64 files depending upon the processing options you've
selected. Click the buttons to proceed to the Browser page in order to
select the file or disk image options. Information about what you've
selected is displayed in the text controls next to the buttons.

Click "Next" to proceed to the Processing page. If you have not made
adequate selections, an error message is displayed. You can "Cancel" the
processing and return to the Welcome Page by pressing the button or by
pressing the Esc key.

### Destinations

These two buttons select the D81 image or floppy disk options. At least
one D81 image or disk must be selected. You will most likely want to
select your "ZAK1.D81" and "ZAK2.D81" files here.

### Sources

The 3^rd^ party, ADF and D64 image file sources are selected using these
buttons.

### Filters

Currently unimplemented.

## Browser Page

![](./pictures/10000000000002D0000001E0E2F666E5.webp)

This page allows you to select the options to configure the disk or
image used for each step of the processing. For D81 destinations you may
select "Use Real Disk" or clear the selection or use an image file
selected from the file browser list. For the ADF and D64 sources you are
limited to none or a file. Click "Accept" to use the settings or
"Cancel" to return to the Configuration page.

### Use Real Disk

When available, allows you to choose to use a physical disk instead of a disk image. This will only apply to the "Destination" disks from the Configuration page.

### Select None

If you do not want a selection for a particular item, select this for
none.

## Select All

Not implemented.

###

## Processing Page

![](./pictures/10000000000002D0000001E0191A6A86.webp)

The processing options are performed here and information about them is
displayed on this page. For real disks, you will be prompted to insert
them. Press "Continue" to proceed.

Once complete, you may return to the Welcome page by clicking "Done".
You may "Cancel" the processing by clicking the button or pressing the
Esc key.

### Progress

The progress of the entire processing is displayed as a meter bar.

### Reading

The number of bytes read for the task step.

### Writing

The number of bytes as they are written to the file for the step.

### Errors

Messages about the errors that occurred.

# ZAKCONFIG

![](./pictures/10000000000002D0000001E0F2809B5E.webp)

## Usage

Press the number keys 1 or 2 to enable or disable the specific features.

Number 1 for SID MUSIC allows or disallows the SID music when the
particular room files have been built with ZAKSETUP.

Number 2 for COPY PROTECTION enables or disables the copy protection of
the game. You will want to turn it on for the original behaviour of
requiring VISA codes when flying.

Pressing the F1 key saves the current configuration for use on each
boot. Pressing F7 continues on to the game. You can change the
configuration and continue without saving in order to use the parameters
only once.

# MegaSPUTM

## Game Play

The game Zak McKracken and the Alien Mindbenders was one of the first
truly immersive, graphical, point-and-click adventure games ever
written. MegaSPUTM does an exceptional job of bringing this experience
to your MEGA65.

Can you end world stupidity and save humanity from doom?

## Saving the Game

When you save the game, the game save disk is requested. This will
usually be in the form of a disk image file on your SD Card,
"ZAKSAVES.D81" and is selected automatically when you are not using
physical disks. If you *are* using physical disks, you may simply insert
any disk you want to use for this purpose.

## Help!

There is an in-game help reference available by pressing the Help key at
any time during play.

![](./pictures/1000000000000320000002582B287034.webp)
