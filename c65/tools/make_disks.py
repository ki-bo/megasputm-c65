#!/usr/bin/env python3
"""Conversion tool of the C65 version: writes the game disks (D81) from the original game data.

  make_disks.py [--game zak|mm] [--language en|de|es] --data DIR [--c64 DIR] [--file NAME=PATH ...] [--drop-saves] OUT

--data holds the files of the user's own game, the LFL files of the Amiga or the DOS version (SCUMM 2, "enhanced"; ADF images are not
read yet) in disk1/ and disk2/ or all in the folder itself. The tool finds out by the index 00.LFL which version they are. --c64
holds the disk images of the C64 version (*.d64; default: the folder of --data). --data may hold more languages, each in two
folders with the same ending (disk1_en, disk2_en): --language takes the one whose index is of that language, and stops if there is none.
--file puts a further file in front on disk 1 (boot program, code banks). OUT is the folder for the images. An empty 1581 disk for
saved games is written too (any formatted one will do that is not a game disk). The games save on their disk 1 too: there is room for
ten saved games (check_save_room), and those on a disk that is replaced in OUT go over to the new one. If the old one cannot be read
or they do not fit, nothing is written without --drop-saves. All that differs between the games is in the classes Zak and MM, what
differs in their DOS versions in ZakDos, MMDos and MMDosSold.

The LFL files keep their format, but
- the bytes are plain: the original's ^ 0xff is undone here, the engine copies them by DMA;
- the sounds of the version (Amiga, DOS) are cut out of them. What lies behind moves up, and the index follows;
- a room resource ends with its strip table (strip_table), so the engine can decode any strip of the room first. The word at
  offset 8 of the room header, 0 in the original, is the table's offset;
- which C64 sound takes the place of a sound comes from the two indexes and, for Zak, the code of both versions (match_sounds);
  the engine has some numbers for itself (../sound_places.txt);
- 60.LFL (MM: 54.LFL) has the sounds of the C64 version: u32 size, u16 offset per sound, the sounds;
- a few bytes of a script or of a room's code may be changed (patches);
- 00.LFL is an index of our own, which the engine reads as one block (diskio.c, lfl_index):
    "C5", version, language (index.h LANG_*) + 16 for the DOS version   4
    objects: owner and state                        1 per object
    rooms: disk to ask for (0, 1)                   1 per room
    rooms: track of the LFL on disk 1 | on disk 2   1 | 1 per room
    rooms: block of the LFL on disk 1 | on disk 2   1 | 1 per room
    costumes: room | offset in the LFL              1 | 2 per costume
    scripts, sounds: as costumes
    disk sides: checksum of the first sector        2 per side, 160 of disk 1, then 160 of disk 2 (side_checksums)
  Track 0: the LFL is not on this disk; it may be on both. A game on one disk leaves the columns of disk 2 at 0. Room 0: no such resource. The columns lie one behind the other.
- which LFL is on which disk, and in what order, is our own (Game.disks): what is needed everywhere
  is on both. Scripts and costumes used far from their room move into an LFL on both disks (Game.shared, move_shared).

Every file is one unbroken row of blocks, only track 40 is left out, so the engine computes a block from the start and the
offset. The engine reads whole disk sides, so an LFL file starts at a side's first block where that saves one. check_unbroken reads each image again and stops with an error if that is not so. The disks are normal 1581 disks.
"""
import argparse
import glob
import hashlib
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SOUND_PLACES = os.path.join(HERE, "..", "sound_places.txt")

DATA_PER_BLOCK = 254
BLOCKS_PER_TRACK = 40
BLOCKS_PER_SIDE = 20
DIRECTORY_TRACK = 40
TRACKS = 80
IMAGE_SIZE = TRACKS * BLOCKS_PER_TRACK * 256

INDEX_FILE = b"00.LFL"
INDEX_MAGIC = b"C5"
INDEX_VERSION = 3


LANGUAGES = ("en", "de", "es")                  # index.h LANG_*
PLATFORMS = ("Amiga", "DOS")                    # with the language the mark of a saved game (vm.c, data_version)


def hex_changes(table):
    """The fields of game.patches or game.replaced from rows that end with the old and the new bytes in hex."""
    return tuple((kind, number, at, bytes.fromhex(old), bytes.fromhex(new)) for kind, number, at, old, new in table)


class Zak:
    """Zak McKracken."""
    objects, rooms, costumes, scripts, sounds = 780, 61, 40, 155, 120       # src/index.h
    index_magic = 0x0100
    platform = "Amiga"
    checksums = {0x8213: "en", 0x4220: "de"}    # 16 bit sum of the original index (index.c)
    no_file = ()                                # rooms that the original index names, but that have no LFL file
    leftovers = {}                              # room: offset of an old sound in its LFL file that the original index does not name
    empty = {}                                  # places of the original index that hold nothing, per kind
    replaced = ()                               # changes in all languages: kind, number, how often, old bytes, new bytes
    patches = ()                                # changes: kind ("rooms" too), number, offset in the resource, old bytes, new bytes

    sid_room = 60                               # ROOM_SID_SOUNDS
    c64_objects, c64_rooms, c64_costumes, c64_scripts, c64_sounds = 775, 59, 38, 155, 127
    # Which C64 sound each sound becomes comes from the files (match_sounds). Our own changes to that, for the patched scripts:
    added_sounds = {}                           # new number: the number of the C64 sound
    moved_sounds = {}                           # new number: the number in the original

    disk_name = b"ZAK MCKRACKEN"                # index.c, disk_header
    disk_ids = (b"Z1", b"Z2")
    images = ("zak1.d81", "zak2.d81")
    save_name, save_image = b"ZAK SAVES", "zaksave.d81"

    # The LFL files of each disk in their order on it. A file on both disks is asked for as on disk 1.
    disks = ((60, 46, 58, 55, 51, 49, 56,                               # sounds, start, intro
              59, 1, 2, 16, 3, 4, 5, 6, 7, 50, 47,                      # shared; San Francisco; save screen
              8, 45, 52, 11, 9, 29, 14, 48,                             # airports, plane, map, caves, drawing
              12, 13, 42, 43, 37, 38, 39, 53,                           # Seattle, Peru, Zaire, Mexico
              44, 17, 18, 19, 20, 22),                                  # Stonehenge, Nepal, Egypt
             (26, 28, 27, 30, 33, 32, 36, 35, 34,                       # Mars
              21, 23, 24, 15, 25, 57, 20, 22,                           # pyramids, finale, Egypt
              59, 1, 2, 16, 3, 4, 5, 6, 7, 50, 47, 51,
              8, 45, 52, 11, 9, 29, 14, 48,
              10, 40, 54, 31, 41,                                       # Bermuda, the spaceship, Atlantis
              37, 44, 17, 18, 19))
    # What may be left off a disk (it is on the other one), the first one first, if there is too little room: on disk 1 for the saved
    # games (save_sectors), which a longer engine or longer texts take away, on disk 2 for longer texts
    may_leave = ((22, 44), (44, 37))
    reserve = 162                               # blocks left free behind the files of disk 2 (40 KB)

    saves = tuple(b"ZAK.SAV.%d" % slot for slot in range(10))           # the files that the engine writes to disk 1
    # The largest saved game (vm.c, vm_save_game): what every one has (savegame.c, SAVE_SIZE_FIXED), and all things that can be
    # picked up, as MM: 4651 bytes in English, 4836 in German. That is 17 sectors, for which there is no room; the engine says when
    # the disk is full. In play it is 8 to 12, about 10 (5080 bytes): so many there are for each saved game, and for one more.
    save_fixed, save_sectors = 3700, 10

    # Scripts and costumes that are needed where their own LFL is not: they move into the LFL shared_room, which is on both disks.
    # In the order of use: those of the start of the game first.
    shared_room = 59                            # a room the game never enters
    shared = (("scripts", (2, 4, 131, 3, 20, 10, 11, 9, 108, 5, 6, 150, 78, 71, 82, 83, 128, 133, 125)),
              ("costumes", (3, 4, 7, 36, 8, 9, 39)))


class MM:
    """Maniac Mansion. The fields as in Zak."""
    objects, rooms, costumes, scripts, sounds = 780, 61, 40, 179, 120
    index_magic = 0x0100
    platform = "Amiga"
    checksums = {0xdd69: "en", 0xcfe5: "de", 0x1132: "es"}
    no_file, leftovers = (), {}
    # Their places lie behind the end of a file or inside another resource. No script uses them.
    empty = {"scripts": (134,), "sounds": (1, 2, 47, 48, 49, 53, 55, 70)}
    # The security door: any code opens it, as in MEGASPUTM (resource.c). "If the code was wrong (variable 67), go on to the
    # explosion, else jump to the opening door" becomes a dummy opcode and the jump alone.
    patches = (("scripts", 167, 0x129, b"\xa8\x43", b"\x6e\x18"),)
    # The Amiga version has one piece of music (58) in place of four of the C64: here the title keeps it, the others get their own again.
    # That is one tune, as 55 (the C64's 55 and 51) and as 70 (its 52), the numbers of the DOS version. The offsets differ in each language.
    replaced = hex_changes((
        ("scripts", 62, 1, "0c3a61", "0c3761"),                         # the endings: load, lock, start, wait
        ("scripts", 62, 2, "023a", "0237"),
        ("scripts", 62, 1, "7c013a", "7c0137"),
        ("scripts", 63, 1, "0c3a61", "0c3761"),
        ("scripts", 63, 1, "0c3a63", "0c3763"),
        ("scripts", 63, 3, "023a", "0237"),
        ("scripts", 63, 1, "7c013a", "7c0137"),
        ("scripts", 124, 1, "0c3a61", "0c3761"),                        # Meteor on TV
        ("scripts", 124, 1, "0c3a63", "0c3763"),
        ("scripts", 124, 1, "023a", "0237"),
        ("rooms", 20, 1, "1a9d3a00", "1a9d4600"),                       # the tape with the hit: variable 157 has the number of its sound
        ("rooms", 20, 1, "3c3a", "3c46"),
        ("rooms", 17, 1, "489d3a00", "489d4600"),
        ("scripts", 106, 1, "489d3a00", "489d4600"),
        ("scripts", 106, 1, "023a", "0246"),
        ("scripts", 107, 1, "489d3a00", "489d4600"),
        ("scripts", 109, 1, "489d3a00", "489d4600"),
        ("scripts", 109, 1, "023a", "0246")))

    sid_room = 54
    c64_objects, c64_rooms, c64_costumes, c64_scripts, c64_sounds = 256, 55, 25, 160, 70
    added_sounds = {55: 55, 70: 52}                                     # see replaced
    moved_sounds = {}

    disk_name = b"MANIAC MANSION"
    disk_ids = (b"M1",)
    images = ("mm.d81",)
    save_name, save_image = b"MM SAVES", "mmsave.d81"

    disks = ((54, 45, 44, 50, 53, 30, 33, 40, 49, 51,                   # sounds, title, the rest of the Amiga's disk 1
              *range(1, 30), 31, 32, *range(34, 40), 41, 42, 43, 46, 47, 48, 52),)
    may_leave = ((),)
    shared_room, shared = None, ()

    # The largest saved game (vm.c, vm_save_game): what every one has (savegame.c, SAVE_SIZE_FIXED), and all things that can be
    # carried at once, those of class PICKUPABLE in 00.LFL: 3331 bytes in English, 3492 in German, 3401 in Spanish. No script
    # picks up another one or changes that class. The engine takes whole sectors, two blocks each.
    saves = tuple(b"MM.SAV.%d" % slot for slot in range(10))
    save_fixed, save_sectors = 3900, 15


class ZakDos(Zak):
    """The DOS version. Its sounds have the numbers of the C64 version."""
    platform = "DOS"
    checksums = {0x21de: "en"}
    no_file = (59,)                             # the shared scripts and costumes go to room 47, which takes the place of 59
    disks = tuple(tuple(47 if room == 59 else room for room in disk if room != 47) for disk in Zak.disks)
    shared_room = 47
    # The scripts' 3 and 51 become 115 and 116 (patches), for the engine takes 3 and 51 for sounds of the Amiga (map_sound_id).
    moved_sounds = {115: 3, 116: 51}
    # $6e is a command that does nothing.
    patches = hex_changes((
        # the intro: a fast machine (variable 6), no waits for the music timer (variable 17), the delays of the Amiga version
        ("scripts", 1, 0x3b, "1a420000", "1a06ff00"),
        ("scripts", 1, 0x129, "2e4bffff", "2ec3ffff"),
        ("scripts", 1, 0x13b, "2e0fffff", "2e4bffff"),
        ("scripts", 1, 0x14c, "025f807233", "807233025f"),              # music behind loadRoom(51)
        ("scripts", 1, 0x15a, "8044110400f9ff", "6e6e6e6e6e6e6e"),
        ("scripts", 1, 0x175, "440628003100", "1834006e6e6e"),          # the map as on a slow machine: the Amiga's way
        ("scripts", 1, 0x1be, "040628000800", "6e6e6e6e6e6e"),
        ("scripts", 1, 0x207, "2e5affff", "2ea5ffff"),
        ("scripts", 1, 0x233, "2e1effff", "2ec3ffff"),
        ("scripts", 1, 0x248, "2ee1ffff", "6e6e6e6e"),
        ("scripts", 1, 0x251, "2ee1ffff", "2efeffff"),
        ("scripts", 1, 0x277, "2edbffff", "2ee1ffff"),
        ("scripts", 1, 0x2cc, "2e87ffff", "2ea5ffff"),
        ("scripts", 1, 0x2dd, "8038111800f9ff", "6e6e6e6e6e6e6e"),
        ("scripts", 1, 0x2e7, "2ec3ffff", "2ee1ffff"),
        ("scripts", 1, 0x305, "2ec3ffff", "2ee1ffff"),
        ("scripts", 1, 0x33e, "2ee1ffff", "2ef0ffff"),
        ("scripts", 1, 0x3a7, "07f902808047f9028080", "07f902806e47f902806e"),
        # the tram: sound 3 is 115
        ("scripts", 51, 0x6f, "0c0361", "0c7361"),
        ("scripts", 51, 0xb7, "1c03", "1c73"),
        ("scripts", 51, 0xbf, "3c03", "3c73"),
        ("scripts", 51, 0xc5, "3c03", "3c73"),
        # the controls in room 30: sound 51 is 116
        ("rooms", 30, 0x2288, "1c33", "1c74"),
        ("rooms", 30, 0x2465, "3c33", "3c74"),
        ("rooms", 30, 0x2489, "3c33", "3c74"),
        # no question which drive the disk for saved games is in
        ("scripts", 7, 0x2c, "22f320", "9af3ea"),
        # Annie's house: sound 42 is not started again, it still plays
        ("scripts", 36, 0x86, "1c2a", "6e6e"),
        ("scripts", 106, 0xbe, "1c2a", "6e6e"),
        ("rooms", 11, 0x3a76, "1c2a", "6e6e"),
        # the finale: sound 100 stops in front of 101
        ("scripts", 66, 0x1cd, "3c64", "6e6e"),
        ("scripts", 66, 0x25b, "2ee1ffff1c650758012ee1ffff1107f6110cf680780628000300181200",
                               "2ee1ffff3c641c650758012ee1ffff1107f6110cf6806e6e6e6e6e6e6e")))


class MMDos(MM):
    """The DOS version. Its sounds have the numbers of the C64 version, but 70, the C64's 52."""
    platform = "DOS"
    checksums = {0xdd4b: "en"}
    leftovers = {17: 7851}                      # an old copy of sound 50
    empty = {"scripts": (134,), "sounds": (1, 2, 47, 48, 49, 53)}
    added_sounds = {70: 52}
    replaced = ()
    patches = MM.patches + hex_changes((
        ("scripts", 32, 0xc, "2ebfe6fe18f9ff", "2ec3ffff18f1ff"),       # the clock in room 5 ticks each second, as on the Amiga
        ("scripts", 163, 0x29, "22d420", "6e6e6e")))                    # no question which drive the disk for saved games is in


class MMDosSold(MMDos):
    """The DOS version as it is sold today. Its keypads open with a wrong last number, as the seller changed a byte in script 44."""
    checksums = {0xeb57: "en"}
    patches = MMDos.patches + hex_changes((("scripts", 44, 0xb6, "1a4300", "1a4301"),))


GAMES = {"zak": Zak, "mm": MM}
VERSIONS = {Zak: (Zak, ZakDos), MM: (MM, MMDos, MMDosSold)}


def error(text):
    sys.exit("make_disks: " + text)


def coded(data):
    return bytes(b ^ 0xff for b in data)


def lfl_name(room):
    return b"%02d.LFL" % room


# --- the index ----------------------------------------------------------------------------------------------------------

class Index:
    """Our index: objects (bytes), language, room_disk, room_places [disk][room] (track, block), and per kind [(room, offset)]."""

    KINDS = ("costumes", "scripts", "sounds")

    def __init__(self, game=Zak):
        self.game = game
        self.language = 0
        self.platform = PLATFORMS.index(game.platform)
        self.objects = bytes(game.objects)
        self.room_disk = [0] * game.rooms
        self.room_places = [[(0, 0)] * game.rooms, [(0, 0)] * game.rooms]
        for kind in self.KINDS:
            setattr(self, kind, [(0, 0)] * getattr(game, kind))
        self.sides = [[0] * (2 * TRACKS), [0] * (2 * TRACKS)]

    @property
    def room_start(self):
        """Track, block of each LFL on the disk that is asked for."""
        return [self.room_places[disk][room] for room, disk in enumerate(self.room_disk)]

    def pack(self):
        out = INDEX_MAGIC + bytes((INDEX_VERSION, self.language | self.platform << 4)) + self.objects + bytes(self.room_disk)
        out += bytes(track for places in self.room_places for track, block in places)
        out += bytes(block for places in self.room_places for track, block in places)
        for kind in self.KINDS:
            places = getattr(self, kind)
            out += bytes(room for room, offset in places)
            out += struct.pack("<%dH" % len(places), *(offset for room, offset in places))
        for checksums in self.sides:
            out += struct.pack("<%dH" % len(checksums), *checksums)
        return out

    @classmethod
    def unpack(cls, data, game=Zak):
        self = cls(game)
        if data[:3] != INDEX_MAGIC + bytes((INDEX_VERSION,)):
            error("00.LFL is not our index")
        self.language, self.platform = data[3] & 0x0f, data[3] >> 4      # game may be the class of another version
        position = 4

        def take(n):
            nonlocal position
            position += n
            return data[position - n:position]

        self.objects = take(game.objects)
        self.room_disk = list(take(game.rooms))
        tracks = [take(game.rooms) for disk in range(2)]
        self.room_places = [list(zip(tracks[disk], take(game.rooms))) for disk in range(2)]
        for kind in cls.KINDS:
            n = getattr(game, kind)
            rooms = take(n)
            setattr(self, kind, list(zip(rooms, struct.unpack("<%dH" % n, take(2 * n)))))
        self.sides = [list(struct.unpack("<%dH" % (2 * TRACKS), take(4 * TRACKS))) for disk in range(2)]
        if position != len(data):
            error("00.LFL has the wrong size")
        return self


# --- the original files -------------------------------------------------------------------------------------------------

def index_checksum(data):
    words = struct.unpack("<%dH" % (len(data) // 2), data[:len(data) // 2 * 2])
    return sum(words) & 0xffff


def version_of(data, game):
    """The class of the version of the game that this 00.LFL (decoded) belongs to, or None."""
    checksum = index_checksum(data)
    for version in VERSIONS.get(game, (game,)):
        if checksum in version.checksums:
            return version
    return None


def known_version(data, game):
    """The same, but stops with an error if there is none."""
    version = version_of(data, game)
    if version:
        return version
    for option, other in GAMES.items():
        if version_of(data, other):
            error("the files are those of another game: use --game %s" % option)
    magic, objects = struct.unpack_from("<HH", data.ljust(4, b"\0"))
    if magic != game.index_magic or objects != game.objects:
        error("00.LFL is not the index of an Amiga or DOS version (SCUMM 2) of the game")
    known = ", ".join("%s %s" % (v.platform, "/".join(sorted(set(v.checksums.values())))) for v in VERSIONS.get(game, (game,)))
    error("00.LFL: unknown version of the game (checksum %04x). Known: %s" % (index_checksum(data), known))


def read_original_index(data, game):
    """The 00.LFL of the original, decoded: language, objects, if there is a file for each room, per kind [(room, offset)]."""
    checksum = index_checksum(data)
    objects = game.objects
    position = 4 + objects
    tables = []
    for kind in ("rooms", "costumes", "scripts", "sounds"):
        count = getattr(game, kind)
        if data[position] != count:
            error("00.LFL: %d entries where %d are expected" % (data[position], count))
        first = data[position + 1:position + 1 + count]
        offsets = struct.unpack_from("<%dH" % count, data, position + 1 + count)
        tables.append([(0, 0) if i in game.empty.get(kind, ()) else place for i, place in enumerate(zip(first, offsets))])
        position += 1 + 3 * count
    # the disk of a room, as a digit: the DOS version of Zak has a third one
    present = [disk in (0x31, 0x32, 0x33) and room not in game.no_file for room, (disk, offset) in enumerate(tables[0])]
    return LANGUAGES.index(game.checksums[checksum]), data[4:4 + objects], present, tables[1:]


def lfl_path(folder, room):
    paths = [os.path.join(folder, name) for name in ("%02d.LFL" % room, "%02d.lfl" % room)]
    return next(filter(os.path.exists, paths), None)


def find_folders(folder, game, language=None):
    """The folders with the LFL files of a language (None: disk1/, disk2/, or the folder itself)."""
    if language is None:
        return [os.path.join(folder, part) for part in ("disk1", "disk2", ".")]
    for first in sorted(glob.glob(os.path.join(folder, "disk1*"))) + [folder]:
        path = lfl_path(first, 0)
        if not path:
            continue
        data = coded(open(path, "rb").read())
        version = version_of(data, game)
        if version and version.checksums[index_checksum(data)] == language:
            if first == folder:
                return [folder]
            return [first, os.path.join(folder, "disk2" + os.path.basename(first)[len("disk1"):])]
    error("no Amiga or DOS version in the language %s in %s or its folders disk1*, disk2*" % (language, folder))


def read_lfl(folders, room):
    for folder in folders:
        path = lfl_path(folder, room)
        if path:
            return coded(open(path, "rb").read())
    error("%02d.LFL not found in %s" % (room, ", ".join(folders)))


def cut_sounds(room, data, kept, sounds):
    """An LFL file (decoded) without its sounds. kept, sounds: offsets of the resources that stay (0, the room, too) and of the
    sounds. Bytes of no resource may follow a sound only (leftovers in the original files) and go with it.
    Returns the new file and {old offset: new offset}."""
    out = b""
    moved = {}
    end = 0
    after_sound = False
    for offset in sorted(set(kept) | set(sounds)):
        if offset + 2 > len(data):
            error("%02d.LFL: a resource at %d, behind the end" % (room, offset))
        size, = struct.unpack_from("<H", data, offset)
        if offset + size > len(data):
            error("%02d.LFL: the resource at %d ends behind the end" % (room, offset))
        if offset > end and not after_sound:
            error("%02d.LFL: bytes %d-%d belong to no resource" % (room, end, offset - 1))
        if offset in kept:
            if offset < end and not after_sound:
                error("%02d.LFL: the resource at %d overlaps the one before" % (room, offset))
            moved[offset] = len(out)
            out += data[offset:offset + size]
            after_sound = False
        else:
            after_sound = True
        end = max(end, offset + size)
    if end < len(data) and not after_sound:
        error("%02d.LFL: bytes from %d on belong to no resource" % (room, end))
    return out, moved


# --- the strip table of a room --------------------------------------------------------------------------------------------

ROWS = 128                                  # pixel rows of a room
STRIP_PIXELS = 8 * ROWS
KEEP_RUN = 32                               # routine index of a keep run (strip.s); a colour run: 2 * colour
WIDTH_AT, TABLE_AT, IMAGE_AT, MASK_AT = 4, 8, 10, 12    # words of the room header (vm.c, struct room_header)


def image_strips(data, strips):
    """Per strip of a room image: offset of its first RLE byte, rows left and routine index of the run that crosses into it, 1 if
    pixels of its column 0 are kept from the strip to the left. As strip_decode_image (src/c65/strip.s) leaves them."""
    out = []
    position = left = routine = 0
    for strip in range(strips):
        entry = position, left, routine
        pixels = STRIP_PIXELS
        keeps = 0
        while pixels:
            if left == 0:
                code = data[position]
                position += 1
                if code & 0x80:
                    routine, left = KEEP_RUN, code & 0x7f
                else:
                    routine, left = 2 * (code & 0x0f), code >> 4
                if left == 0:
                    left = data[position] or 256
                    position += 1
            if routine == KEEP_RUN and pixels > STRIP_PIXELS - ROWS:
                keeps = 1
            part = min(left, pixels)
            left -= part
            pixels -= part
        out.append(entry + (keeps,))
    return out


def mask_strips(data, strips):
    """Per strip of a room mask: offset, and the count byte left of the run that crosses into it (bit 7: a fill, whose data byte
    is at the offset). As strip_decode_mask leaves them."""
    out = []
    position = count = fill = 0
    for strip in range(strips):
        out.append((position, fill | count))
        rows = ROWS
        while rows:
            if count == 0:
                fill, count = data[position] & 0x80, data[position] & 0x7f
                position += 1
            part = min(count, rows)
            count -= part
            rows -= part
            if not fill:
                position += part
            elif count == 0:
                position += 1
    return out


def strip_table(room):
    """The strip table of a room resource (gfx_bg.c), 8 bytes per strip: u16 offset in the image RLE | rows left | routine index |
    u16 offset in the mask RLE | mask count byte | keep flag."""
    width, = struct.unpack_from("<H", room, WIDTH_AT)
    image, mask = struct.unpack_from("<HH", room, IMAGE_AT)
    strips = width // 8
    table = b""
    for (offset, left, routine, keeps), (mask_offset, count) in zip(image_strips(room[image:], strips), mask_strips(room[mask:], strips)):
        table += struct.pack("<HBBHBB", offset, left, routine, mask_offset, count, keeps)
    return table


def add_strip_table(data):
    """An LFL file with the strip table behind its room resource, and the number of bytes that the resources behind it move."""
    size, = struct.unpack_from("<H", data)
    if data[TABLE_AT:TABLE_AT + 2] != b"\0\0":
        error("a room header has a value where the place of the strip table goes")
    room = data[:size]
    table = strip_table(room)
    if size + len(table) > 0xffff:
        error("a room is over 64 KB")
    room = struct.pack("<H", size + len(table)) + room[2:TABLE_AT] + struct.pack("<H", size) + room[TABLE_AT + 2:]
    return room + table + data[size:], len(table)


# --- the sounds of the C64 version ----------------------------------------------------------------------------------------

D64_SECTORS = [0] + [21] * 17 + [19] * 7 + [18] * 6 + [17] * 5


def find_c64_disks(folder):
    """The two disks of the C64 version, by their contents: the index disk has 31 0a at its start, the other 32 01."""
    disks = {}
    for path in sorted(glob.glob(os.path.join(folder, "*.[dD]64"))):
        image = open(path, "rb").read()
        if image[:2] in (b"\x31\x0a", b"\x32\x01"):
            disks.setdefault(image[0], image)
    if len(disks) != 2:
        error("the two D64 images of the C64 version not found in %s" % folder)
    return disks


class C64Version:
    """What is read from the two disks of the C64 version: per kind [(room, offset)], and the disks."""

    def __init__(self, folder, game):
        self.game = game
        self.disks = find_c64_disks(folder)
        self.index = self.disks[0x31]
        self.room_disks = 2 + game.c64_objects
        self.room_places = self.room_disks + game.c64_rooms
        position = self.room_disks + 3 * (game.c64_rooms + game.c64_costumes)
        self.scripts = self.places(position, game.c64_scripts)
        self.sounds = self.places(position + 3 * game.c64_scripts, game.c64_sounds)

    def places(self, position, count):
        offsets = struct.unpack_from("<%dH" % count, self.index, position + count)
        return list(zip(self.index[position:position + count], offsets))

    def room(self, room):
        """The disk from the first byte of the room on: its LFL file has no size of its own. b"": there is no such room."""
        if not 0 < room < self.game.c64_rooms or self.index[self.room_disks + room] not in self.disks:
            return b""
        sector, track = self.index[self.room_places + 2 * room:][:2]
        return self.disks[self.index[self.room_disks + room]][(sum(D64_SECTORS[:track]) + sector) * 256:]


def sid_sound_file(c64, numbers):
    """The LFL file of the SID sounds, decoded, and the offset of each sound in it (0: none). numbers: the C64 sound of each."""
    if len(numbers) > c64.game.sounds:
        error("the sound map has %d sounds, over %d" % (len(numbers), c64.game.sounds))
    start = 4 + 2 * len(numbers)
    offsets = []
    sounds = b""
    for number in numbers:
        room, offset = c64.sounds[number]
        if number == 0 or offset == 0xffff:
            offsets.append(0)
            continue
        data = c64.room(room)
        if not data:
            error("the D64 images are not those of this game")
        size, = struct.unpack_from("<H", data, offset)
        if offset + size > len(data):
            error("C64 sound %d ends behind the end of its disk" % number)
        offsets.append(start + len(sounds) if size else 0)
        sounds += data[offset:offset + size]
    data = struct.pack("<I", start + len(sounds)) + struct.pack("<%dH" % len(offsets), *offsets) + sounds
    return data, offsets


# --- which C64 sound is which Amiga sound -------------------------------------------------------------------------------

# The operands of the commands in scripts and objects (SCUMM 2) and the first command of each kind. B, W: a byte, a word, or if
# the next bit of the command is set (80, 40, 20) the number of a variable. b: byte, j: jump, t: text, z: bytes up to a 0,
# n, N: a count and as many bytes or words, a, s, v: see commands().
OPERANDS = {
    "": "0020404c586e8098a0acaec0ee", "b": "2b46abc6", "bb": "2c", "bbb": "2e", "j": "18", "t": "d8", "z": "cc",
    "B": "02121c323b3c424a526272", "W": "07172737475057606777", "bB": "03061622234356636668717b7c", "bW": "0a101a2a3a5a6a6c",
    "Bb": "0c30", "Wb": "0b4b", "Bbb": "70", "Bt": "14", "Wt": "54", "bj": "28a8", "Wj": "0f1f2f3f4f5f6f7f", "bWj": "040838444878",
    "BB": "112d3d", "BW": "090e36", "WB": "29", "WBj": "1d", "BBb": "0d33", "bBB": "1535", "bWW": "34", "bbBB": "1b", "bbbB": "31",
    "WBbb": "24", "BBB": "011e", "WBB": "05", "bn": "26", "bN": "a6", "BBba": "13", "BsWWb": "19", "vB": "7a"}
START_SOUND, STOP_SOUND, START_MUSIC, SOUND_RUNNING, DELAY, BREAK, RESOURCE = 0x1c, 0x3c, 0x02, 0x7c, 0x2e, 0x80, 0x0c


def command_table():
    table = {}
    for operands, firsts in OPERANDS.items():
        bits = sum(operand in "BW" for operand in operands)
        for first in bytes.fromhex(firsts):
            for variables in range(1 << bits):
                table[first | variables << 8 - bits] = operands
    return table


COMMANDS = command_table()


def commands(code, position, end):
    """The commands of a script or object: [(position, command and operands)], without texts and jumps, which differ between the
    versions."""
    out = []
    while position < end:
        start = position
        command = code[position]
        if command not in COMMANDS:
            error("unknown command %02x in a script" % command)
        position += 1
        kept = bytes((command,))
        operands = COMMANDS[command]
        bit = 0x80
        while operands:
            operand, operands = operands[0], operands[1:]
            size = 1
            if operand in "BW":
                size = 2 if operand == "W" and not command & bit else 1
                bit >>= 1
            elif operand == "j":
                position += 2
                continue
            elif operand == "t":
                while code[position]:                       # 4 to 7: a code with a number behind it
                    position += 2 if 4 <= code[position] & 0x7f < 8 else 1
                position += 1
                continue
            elif operand == "z":
                size = code.index(0, position) + 1 - position
            elif operand in "nN":
                size = 1 + code[position] * (2 if operand == "N" else 1)
            elif operand == "a":                            # what to change of an actor: 2: colour, 3: name
                operands = {2: "b", 3: "t"}.get(kept[-1], "")
                continue
            elif operand == "s":                            # a sentence: fb, fc have no objects
                if kept[-1] in (0xfb, 0xfc):
                    break
                continue
            elif operand == "v":                            # a verb: 0: delete, ff: state, others: place, number, key, name
                operands = {0: "B", 0xff: "bb"}.get(code[position], "bbBbt")
            kept += code[position:position + size]
            position += size
        out.append((start, kept))
    if position != end:
        error("a script does not end with its last command")
    return out


def code_blocks(room_data, scripts):
    """The code of a version: {name: (room, data, start, end)}. room_data: the LFL file of each room. The names are the same in all
    versions: script and number, object and number and room, enter or exit and room."""
    blocks = {}
    for number, (room, offset) in enumerate(scripts):
        if room_data.get(room) and offset != 0xffff:
            size, = struct.unpack_from("<H", room_data[room], offset)
            if size > 4:
                blocks["script", number] = room, room_data[room][offset:offset + size], 4, size
    for room, data in room_data.items():
        if not data:
            continue
        size, = struct.unpack_from("<H", data)
        count = data[20]
        leave, enter = struct.unpack_from("<2H", data, 24)
        objects = struct.unpack_from("<%dH" % count, data, 28 + 2 * count)
        for name, start in (("exit", leave), ("enter", enter)):
            if start:
                blocks[name, room] = room, data, start, min(at for at in (leave, enter, size) + objects if at > start)
        for offset in objects:
            length, zero, number = struct.unpack_from("<3H", data, offset)
            name = data[offset + 14]
            code = data.index(0, offset + name) + 1 - offset
            if code < length:
                blocks["object", number, room] = room, data[offset:offset + length], code, length
    return blocks


def sound_calls(amiga, c64):
    """The commands that start or stop a sound at the same place in both versions, that is with the same command before or behind
    them: [(name of the block, position, Amiga sound, position, C64 sound)]. amiga, c64: {name: commands} of match_code."""
    def around(block, at):
        return [block[i][1] if 0 <= i < len(block) else None for i in (at - 1, at + 1)]

    calls = []
    for name, block in amiga.items():
        other = c64[name]
        pairs = []
        for i, (_, command) in enumerate(block):
            if command[0] in (START_SOUND, STOP_SOUND, START_MUSIC):
                for j, (_, other_command) in enumerate(other):
                    if other_command[0] == command[0]:
                        same = sum(a is not None and a == b for a, b in zip(around(block, i), around(other, j)))
                        if same:
                            pairs.append((-same, abs(i - j), i, j))
        used, other_used = set(), set()
        for _, _, i, j in sorted(pairs):                    # each command once, the best pairs first
            if i not in used and j not in other_used:
                used.add(i)
                other_used.add(j)
                calls.append((name, block[i][0], block[i][1][1], other[j][0], other[j][1][1]))
    return calls


def second_parts(amiga, c64, numbers):
    """The Amiga sounds that go on with another one: started after it and a delay, where the C64 waits for the end of that one, which
    is the whole sound there: [(name of the block, position, Amiga sound, the sound it follows)]."""
    parts = []
    for name, block in amiga.items():
        for (_, first), (_, delay), (position, second) in zip(block, block[1:], block[2:]):
            if (first[0], delay[0], second[0]) != (START_SOUND, DELAY, START_SOUND):
                continue
            number = numbers.get(first[1])
            wait = [bytes((START_SOUND, number)), bytes((BREAK,))] if number else None
            other = [command for _, command in c64[name]]
            for i in range(len(other) - 2):
                if other[i:i + 2] == wait and other[i + 2][0] == SOUND_RUNNING and other[i + 2][2] == number:
                    parts.append((name, position, second[1], first[1]))
    return parts


def match_code(blocks, other_blocks):
    """The commands of the blocks that both versions have. Which resources are loaded in advance (RESOURCE) differs."""
    return {name: [c for c in commands(*blocks[name][1:]) if c[1][0] != RESOURCE] for name in blocks if name in other_blocks}


def match_sounds(room_data, scripts, sounds, c64):
    """The number of the C64 sound for each sound of the Amiga or DOS version, 0: none. room_data: the original LFL files; scripts,
    sounds: [(room, offset)] of the original index.

    Most sounds have the same number and lie in the same room in both versions, or in one that the C64 does not have. The others are
    found by the code: what the C64 starts or stops at the same place. (Not in Maniac Mansion: its C64 scripts have other commands.)"""
    numbers = {}
    for number, (room, offset) in enumerate(sounds):
        if number == 0 or room == 0 or offset == 0xffff or number in c64.game.added_sounds:
            numbers[number] = 0
        elif number < len(c64.sounds):
            c64_room, c64_offset = c64.sounds[number]
            if c64.room(c64_room) and c64_offset != 0xffff and (c64_room == room or not c64.room(room)):
                numbers[number] = number
    by_index = set(numbers)
    if len(numbers) == len(sounds):                         # Maniac Mansion
        first = min(filter(None, numbers.values()), default=len(sounds))
        for number in range(first, len(c64.sounds)):        # what only the C64 has: script 4 can step through all numbers
            numbers[number] = number
        return list(numbers.values())
    try:
        blocks = code_blocks(room_data, scripts)
        c64_blocks = code_blocks({room: c64.room(room) for room in range(c64.game.c64_rooms)}, c64.scripts)
        amiga, other = match_code(blocks, c64_blocks), match_code(c64_blocks, blocks)
    except (IndexError, ValueError, struct.error):
        error("the scripts of the Amiga or the C64 version are damaged")
    calls = sound_calls(amiga, other)
    for number in set(range(len(sounds))) - by_index:
        found = [call[4] for call in calls if call[2] == number]
        if number in found:
            numbers[number] = number
        elif found:
            best = max(sorted(set(found)), key=found.count)
            if 2 * found.count(best) <= len(found):
                error("sound %d: no single sound of the C64 version, but %s" % (number, sorted(set(found))))
            numbers[number] = best
    for name, position, number, first in second_parts(amiga, other, numbers):
        if numbers.setdefault(number, 0) and number not in by_index:
            error("sound %d is sound %d of the C64 version, but also a part of sound %d" % (number, numbers[number], first))
    for number in set(range(len(sounds))) - set(numbers):
        error("no sound of the C64 version found for sound %d" % number)
    return [numbers[number] for number in range(len(sounds))]


def engine_sounds(game):
    """The sounds that the engine has under numbers of its own, from its list: {number: the number of the C64 sound, 0: none}."""
    name = next(name for name, versions in GAMES.items() if issubclass(game, versions))
    places = {}
    with open(SOUND_PLACES, encoding="utf-8") as f:
        for line in f:
            fields = line.split("#")[0].split()
            if fields and fields[:2] == [name, game.platform]:
                number, sound = map(int, fields[2:])
                places[number] = sound
    return places


def sound_map(game, numbers):
    """The numbers of match_sounds with our own changes and those of the engine, up to the last sound there is."""
    numbers = list(numbers)
    for new, old in game.moved_sounds.items():
        numbers[new], numbers[old] = numbers[old], 0
    for new, number in (*game.added_sounds.items(), *engine_sounds(game).items()):
        numbers[new] = number
    return numbers[:max(number for number, sound in enumerate(numbers) if sound) + 1]


def sid_sounds(folders, c64_folder, game):
    """The LFL file of the SID sounds for the version of the game in folders (find_folders), and the offset of each sound in it."""
    c64 = C64Version(c64_folder, game)
    room_present, (costumes, scripts, sounds) = read_original_index(read_lfl(folders, 0), game)[2:]
    originals = {room: read_lfl(folders, room) for room in range(1, game.rooms) if room != game.sid_room and room_present[room]}
    return sid_sound_file(c64, sound_map(game, match_sounds(originals, scripts, sounds, c64)))


# --- the conversion -----------------------------------------------------------------------------------------------------

def convert(folders, c64_folder, game=Zak):
    """The files of each disk [(name, data)] and the index, without the places of the files (make_game_disks). folders: those of
    the original files (find_folders)."""
    original_index = read_lfl(folders, 0)
    game = known_version(original_index, game)
    language, objects, room_present, tables = read_original_index(original_index, game)
    costumes, scripts, sounds = tables
    index = Index(game)
    index.language = language
    index.objects = objects

    rooms = {}
    for room in range(1, game.rooms):
        if room == game.sid_room:
            data, offsets = sid_sounds(folders, c64_folder, game)
            for i, offset in enumerate(offsets):
                index.sounds[i] = room if offset else 0, offset
        else:
            if not room_present[room]:
                continue
            kept = {offset for r, offset in costumes + scripts if r == room} | {0}
            cut = {offset for r, offset in sounds if r == room}
            if room in game.leftovers:
                cut.add(game.leftovers[room])
            data, moved = cut_sounds(room, read_lfl(folders, room), kept, cut)
            data, longer = add_strip_table(data)
            for new, old in ((index.costumes, costumes), (index.scripts, scripts)):
                for i, (r, offset) in enumerate(old):
                    if r == room:
                        new[i] = (room, moved[offset] + longer)
        rooms[room] = data
    apply_patches(rooms, index)
    move_shared(rooms, index)
    for room, data in rooms.items():
        if len(data) > 0xffff:
            error("%02d.LFL is over 64 KB" % room)
    if set(rooms) != set(sum(game.disks, ())):
        error("the rooms of the game are not those of the disk layout")
    files = [[] for disk in game.disks]
    files[0].append((INDEX_FILE, index.pack()))         # the contents come with the places
    for disk in reversed(range(len(files))):
        for room in game.disks[disk]:
            index.room_disk[room] = disk                # on both: the first
            files[disk].append((lfl_name(room), rooms[room]))
    return files, index


def apply_patches(rooms, index):
    """Changes the bytes of game.patches and game.replaced in the LFL files {room: data}. The original files are only read."""
    def resource(kind, number):
        room, offset = (number, 0) if kind == "rooms" else getattr(index, kind)[number]
        return room, offset, struct.unpack_from("<H", rooms[room], offset)[0]

    for kind, number, times, old, new in index.game.replaced:
        room, offset, size = resource(kind, number)
        data = rooms[room][offset:offset + size]
        if data.count(old) != times or len(new) != len(old):
            error("%s: number %d has the bytes %s %d times, not %d, so it cannot be changed" % (kind, number, old.hex(" "), data.count(old), times))
        rooms[room] = rooms[room][:offset] + data.replace(old, new) + rooms[room][offset + size:]
    for kind, number, at, old, new in index.game.patches:
        room, offset, size = resource(kind, number)
        data = rooms[room]
        if at + len(old) > size or data[offset + at:offset + at + len(old)] != old:
            error("%s: number %d does not have the bytes %s at %d, so it cannot be changed" % (kind, number, old.hex(" "), at))
        rooms[room] = data[:offset + at] + new + data[offset + at + len(old):]


def move_shared(rooms, index):
    """Moves the scripts and costumes of game.shared out of their LFL files {room: data} to the end of the one of game.shared_room."""
    game = index.game
    for kind, numbers in game.shared:
        places = getattr(index, kind)
        for number in numbers:
            room, offset = places[number]
            if room in (0, game.shared_room):
                error("%s: number %d cannot be moved" % (kind, number))
            data = rooms[room]
            size, = struct.unpack_from("<H", data, offset)
            rooms[room] = data[:offset] + data[offset + size:]
            for table in (index.costumes, index.scripts):
                for i, (other_room, other_offset) in enumerate(table):
                    if other_room == room and other_offset > offset:
                        table[i] = room, other_offset - size
            places[number] = game.shared_room, len(rooms[game.shared_room])
            rooms[game.shared_room] += data[offset:offset + size]


def leave_reserve(files, game=Zak):
    """Takes LFL files off a disk (game.may_leave) until there is room enough on it (has_room). files: per disk [(name, data)]."""
    for disk, disk_files in enumerate(files):
        names = [lfl_name(room) for room in game.may_leave[disk]]
        while not has_room(disk, disk_files, game):
            on_other = [name for other in files if other is not disk_files for name, data in other]
            leaving = [i for name in names for i, (n, data) in enumerate(disk_files) if n == name and n in on_other]
            if not leaving:
                break                           # for the saved games check_save_room stops then
            print("make_disks: %s is not on disk %d in this version" % (disk_files[leaving[0]][0].decode(), disk + 1))
            del disk_files[leaving[0]]


def has_room(disk, disk_files, game):
    """Is there room for the saved games on disk 1, the reserve on disk 2?"""
    behind = blocks_behind(disk_files)
    if disk != 0:
        return behind >= game.reserve
    return behind >= 0 and len(free_sectors(make_d81(disk_files, game.disk_name, game.disk_ids[disk])[0])) >= sectors_for_saves(game)


# --- 1581 disks ---------------------------------------------------------------------------------------------------------

def block_at(track, block):
    return ((track - 1) * BLOCKS_PER_TRACK + block) * 256


def next_place(track, block):
    """The block that follows in a file (diskio.c load_next_file_block)."""
    block += 1
    if block == BLOCKS_PER_TRACK:
        block = 0
        track += 1
        if track == DIRECTORY_TRACK:
            track += 1
    return track, block


def blocks_needed(data):
    return max(1, (len(data) + DATA_PER_BLOCK - 1) // DATA_PER_BLOCK)


FREE_BLOCKS = (TRACKS - 1) * BLOCKS_PER_TRACK


def sides_read(place, blocks):
    """Disk sides that hold the blocks of a file (track 40 plays no part: a file goes on behind it in the same block)."""
    first = place[1] % BLOCKS_PER_SIDE
    return (first + blocks + BLOCKS_PER_SIDE - 1) // BLOCKS_PER_SIDE


def aligned_place(place, blocks):
    """The place for an LFL file: the next free block, or the start of the next side if the file is on fewer sides then."""
    aligned = place
    while aligned[1] % BLOCKS_PER_SIDE:
        aligned = next_place(*aligned)
    return aligned if sides_read(aligned, blocks) < sides_read(place, blocks) else place


def room_blocks(data):
    """The blocks of the room resource at the start of an LFL file."""
    return blocks_needed(data[:struct.unpack_from("<H", data)[0]])


def blocks_behind(files):
    """The free blocks behind the last of the files [(name, data)] on a disk, as make_d81 lays them out; below 0: they do not fit."""
    end = 0                                     # blocks from the start of the disk on, track 40 not counted
    for name, data in files:
        if name.endswith(b".LFL") and name != INDEX_FILE:
            start = aligned_place((1, end % BLOCKS_PER_TRACK), room_blocks(data))
            end += (start[1] - end) % BLOCKS_PER_TRACK
        end += blocks_needed(data)
    return FREE_BLOCKS - end


def make_d81(files, name, disk_id, stamp=b""):
    """A D81 with the files [(name, data)] in this order from track 1 on, LFL files at the start of a disk side if their room is
    read from fewer sides so. Returns the image, the start of each file
    {name: (track, block)} and the number of free blocks. stamp: bytes behind the header, which a DOS does not use."""
    image = bytearray(IMAGE_SIZE)
    used = [set() for _ in range(TRACKS + 1)]
    entries = []
    starts = {}
    place = (1, 0)
    for file_name, data in files:
        if file_name.endswith(b".LFL") and file_name != INDEX_FILE:
            place = aligned_place(place, room_blocks(data))
        starts[file_name] = place
        n = blocks_needed(data)
        entries.append(bytes((0, 0, 0x82)) + bytes(place) + file_name.ljust(16, b"\xa0") + bytes(9) + struct.pack("<H", n))
        for i in range(n):
            if place[0] > TRACKS:
                error("disk %s is full at %s" % (disk_id.decode(), file_name.decode()))
            part = data[i * DATA_PER_BLOCK:(i + 1) * DATA_PER_BLOCK]
            following = next_place(*place)
            link = bytes(following) if i + 1 < n else bytes((0, len(part) + 1))
            at = block_at(*place)
            image[at:at + 2 + len(part)] = link + part
            used[place[0]].add(place[1])
            place = following

    directory_blocks = max(1, (len(entries) + 7) // 8)
    used[DIRECTORY_TRACK] = set(range(3 + directory_blocks))
    if directory_blocks > BLOCKS_PER_TRACK - 3:
        error("too many files")
    for i in range(directory_blocks):
        link = bytes((DIRECTORY_TRACK, 4 + i)) if i + 1 < directory_blocks else bytes((0, 0xff))
        at = block_at(DIRECTORY_TRACK, 3 + i)
        image[at:at + 256] = link + b"".join(entries[8 * i:8 * i + 8]).ljust(256, b"\0")[2:]

    at = block_at(DIRECTORY_TRACK, 0)
    header = bytes((DIRECTORY_TRACK, 3, 0x44, 0)) + name.ljust(16, b"\xa0") + b"\xa0\xa0" + disk_id + b"\xa03D\xa0\xa0" + stamp
    image[at:at + len(header)] = header
    for half in (0, 1):
        at = block_at(DIRECTORY_TRACK, 1 + half)
        link = bytes((DIRECTORY_TRACK, 2)) if half == 0 else bytes((0, 0xff))
        bam = link + b"\x44\xbb" + disk_id + b"\xc0" + bytes(9)
        for track in range(1 + 40 * half, 41 + 40 * half):
            free = [b for b in range(BLOCKS_PER_TRACK) if b not in used[track]]
            bam += bytes((len(free),)) + sum(1 << b for b in free).to_bytes(5, "little")
        image[at:at + 256] = bam
    free_blocks = FREE_BLOCKS - sum(len(used[t]) for t in range(1, TRACKS + 1) if t != DIRECTORY_TRACK)
    return bytes(image), starts, free_blocks


def read_d81(image):
    """The files of a D81 in the order of the directory: {name: (data, [(track, block), ...])}, by their block chains."""
    files = {}
    track, block = DIRECTORY_TRACK, 3
    while track:
        directory = image[block_at(track, block):][:256]
        track, block = directory[0], directory[1]
        for i in range(0, 256, 32):
            entry = directory[i:i + 32]
            if entry[2] & 7 == 0:
                continue
            data = b""
            chain = []
            place = (entry[3], entry[4])
            while place[0]:
                if place in chain or place[0] > TRACKS or place[1] >= BLOCKS_PER_TRACK:
                    error("broken block chain at %d/%d" % place)
                chain.append(place)
                part = image[block_at(*place):][:256]
                place = (part[0], part[1])
                data += part[2:] if part[0] else part[2:part[1] + 1]
            files[entry[5:21].rstrip(b"\xa0")] = (data, chain)
    return files


def check_unbroken(image):
    """Stops with an error unless every file is one row of blocks in rising order, with track 40 left out and not used."""
    for name, (data, chain) in read_d81(image).items():
        if chain[0][0] == DIRECTORY_TRACK:
            error("%s lies on track 40" % name.decode())
        for place, following in zip(chain, chain[1:]):
            if following != next_place(*place):
                error("%s is broken at %d/%d" % (name.decode(), *place))


def free_sectors(image):
    """The free sectors [(track, sector)] outside the directory track, both blocks free, as the engine takes them for a saved
    game (save_disk.c, allocate_sector): from track 39 down, then from 41 up."""
    out = []
    for track in (*range(DIRECTORY_TRACK - 1, 0, -1), *range(DIRECTORY_TRACK + 1, TRACKS + 1)):
        entry = bam_entry(track)
        usage = int.from_bytes(image[entry + 1:entry + 6], "little")
        out += [(track, sector) for sector in range(BLOCKS_PER_TRACK // 2) if usage >> 2 * sector & 3 == 3]
    return out


def bam_entry(track):
    """The place of a track in the BAM: the number of free blocks, 5 bytes with a bit per block."""
    return block_at(DIRECTORY_TRACK, 1 + (track > 40)) + 16 + 6 * ((track - 1) % 40)


def sectors_for_saves(game):
    """For all saved games and one more, as the engine writes the new file before it frees the old one."""
    return (len(game.saves) + 1) * game.save_sectors


def check_save_room(image, game):
    """Stops with an error unless the saved games fit on disk 1, each of save_sectors."""
    wanted, free = sectors_for_saves(game), len(free_sectors(image))
    if free < wanted:
        error("too little room for the saved games on the game disk: %d sectors free, %d needed" % (free, wanted))


def read_saves(image, game):
    """The saved games on a game disk [(name, file type, data)]. ValueError if the disk cannot be read."""
    if len(image) != IMAGE_SIZE or image[block_at(DIRECTORY_TRACK, 0):][:3] != b"\x28\x03\x44":
        raise ValueError("it is no 1581 disk")
    saves, seen = [], set()
    track, block = DIRECTORY_TRACK, 3
    while track:
        if track != DIRECTORY_TRACK or not 3 <= block < BLOCKS_PER_TRACK or block in seen:
            raise ValueError("its directory is broken")
        seen.add(block)
        directory = image[block_at(track, block):][:256]
        track, block = directory[0], directory[1]
        for at in range(0, 256, 32):
            name, file_type = directory[at + 5:at + 21].rstrip(b"\xa0"), directory[at + 2]
            if name not in game.saves or file_type & 0x8f != 0x81:       # SEQ, closed
                continue
            data, place = b"", (directory[at + 3], directory[at + 4])
            while place[0]:
                if place[0] > TRACKS or place[0] == DIRECTORY_TRACK or place[1] >= BLOCKS_PER_TRACK or len(data) > IMAGE_SIZE:
                    raise ValueError("%s is broken" % name.decode())
                part = image[block_at(*place):][:256]
                place = part[0], part[1]
                data += part[2:] if part[0] else part[2:part[1] + 1]
            saves.append((name, file_type, data))
    return saves


def add_saves(image, saves):
    """The image of a disk with the files [(name, file type, data)] behind the others in the directory, in free sectors."""
    image = bytearray(image)

    def take(track, block):
        at = bam_entry(track)
        image[at] -= 1
        image[at + 1 + block // 8] &= ~(1 << block % 8)

    for name, file_type, data in saves:
        sectors = free_sectors(image)
        blocks = [(track, 2 * sector + half) for track, sector in sectors for half in (0, 1)][:blocks_needed(data)]
        if len(blocks) < blocks_needed(data):
            error("no room for the saved game %s of the old disk on the new one, so nothing was written. --drop-saves writes the disks "
                  "without the old saved games" % name.decode())
        for i, place in enumerate(blocks):
            part = data[i * DATA_PER_BLOCK:(i + 1) * DATA_PER_BLOCK]
            link = bytes(blocks[i + 1]) if i + 1 < len(blocks) else bytes((0, len(part) + 1))
            image[block_at(*place):block_at(*place) + 256] = (link + part).ljust(256, b"\0")
            take(*place)
        # the first free entry of the last directory block, or a new block behind it
        last = 3
        while image[block_at(DIRECTORY_TRACK, last)]:
            last = image[block_at(DIRECTORY_TRACK, last) + 1]
        at = block_at(DIRECTORY_TRACK, last)
        entries = [at + 32 * i for i in range(8) if image[at + 32 * i + 2] == 0]
        if not entries:
            if last + 1 == BLOCKS_PER_TRACK:
                error("too many files")
            image[at:at + 2] = DIRECTORY_TRACK, last + 1
            at += 256
            image[at:at + 256] = b"\0\xff".ljust(256, b"\0")
            take(DIRECTORY_TRACK, last + 1)
            entries = [at]
        entry = bytes((file_type,)) + bytes(blocks[0]) + name.ljust(16, b"\xa0") + bytes(9) + struct.pack("<H", len(blocks))
        image[entries[0] + 2:entries[0] + 32] = entry
    return bytes(image)


def side_checksums(image):
    """Per disk side the 16 bit sum of the bytes of its first sector. The engine knows by them that the disk in the drive is the
    one it knew before the motor stopped, without a way to track 40 (diskio.c, side_is_known)."""
    return [sum(image[side * 5120:side * 5120 + 512]) & 0xffff for side in range(2 * TRACKS)]


def check_index(index):
    """Stops with an error if a costume, script or sound is in an LFL file that is on none of the disks (the engine's error 39)."""
    for kind in index.KINDS:
        for number, (room, offset) in enumerate(getattr(index, kind)):
            if room and index.room_start[room][0] == 0:
                error("%s: number %d is in %s, which is on no disk" % (kind, number, lfl_name(room).decode()))


def check_same(files):
    """Stops with an error if a file that is on both disks is not the same on both: the index has one offset per resource."""
    first = dict(files[0])
    for disk_files in files[1:]:
        for name, data in disk_files:
            if name in first and first[name] != data:
                error("%s is not the same on both disks" % name.decode())


def game_stamp(files, index):
    """Four bytes for the header of both disks, from all that is on them: the engine takes no disk of another version, language or
    layout (diskio.c, game_disk_number)."""
    digest = hashlib.sha256(index.pack())
    for disk_files in files:
        for name, data in disk_files:
            if name != INDEX_FILE:
                digest.update(name + struct.pack("<I", len(data)) + data)
        digest.update(b"/")
    return digest.digest()[:4]


def make_game_disks(files, index):
    """The images of the disks. files: per disk [(name, data)], the index file 00.LFL among them; its contents are made here,
    when the places of all LFL files are known. An LFL file may be on both disks. The images depend on nothing but the files and
    their order. Returns [(image, free blocks)]."""
    game = index.game
    index.room_places = [[(0, 0)] * game.rooms, [(0, 0)] * game.rooms]
    index.sides = [[0] * (2 * TRACKS), [0] * (2 * TRACKS)]
    for disk, disk_files in enumerate(files):
        starts = make_d81(disk_files, game.disk_name, game.disk_ids[disk])[1]
        for room in range(game.rooms):
            if lfl_name(room) in starts:
                index.room_places[disk][room] = starts[lfl_name(room)]
    for room in range(game.rooms):
        if index.room_places[index.room_disk[room]][room][0] == 0:
            other = 1 - index.room_disk[room]
            index.room_disk[room] = other if index.room_places[other][room][0] else 0
    check_index(index)
    check_same(files)
    stamp = game_stamp(files, index)

    def images():
        for disk, disk_files in enumerate(files):
            complete = [(name, index.pack() if name == INDEX_FILE else data) for name, data in disk_files]
            yield make_d81(complete, game.disk_name, game.disk_ids[disk], stamp)

    # the index holds the checksums of all sides, its own among them: those stay 0 and are not used
    for disk, (image, starts, free) in enumerate(list(images())):
        checksums = side_checksums(image)
        if INDEX_FILE in starts:
            for track, block in read_d81(image)[INDEX_FILE][1]:
                checksums[(track - 1) * 2 + block // BLOCKS_PER_SIDE] = 0
        index.sides[disk] = checksums
    out = []
    for disk, (image, starts, free) in enumerate(images()):
        check_unbroken(image)
        if disk == 0:
            check_save_room(image, game)
        out.append((image, free))
    return out


def make_save_disk(game=Zak):
    """An empty 1581 disk for saved games. Its name must not be that of the game disks: the engine does not save to those."""
    return make_d81([], game.save_name, b"SV")[0]


def write(path, data):
    """The file has its name only when it is whole: the one that is replaced may have saved games."""
    with open(path + ".part", "wb") as f:
        f.write(data)
    os.replace(path + ".part", path)


def saves_there(path, game):
    """The saved games on the disk 1 that is replaced."""
    if not os.path.exists(path):
        return []
    try:
        return read_saves(open(path, "rb").read(), game)
    except (OSError, ValueError) as problem:
        error("%s: %s. Saved games on it would be lost, so nothing was written. --drop-saves replaces it all the same" % (path, problem))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--game", choices=GAMES, default="zak")
    parser.add_argument("--language", choices=LANGUAGES)
    parser.add_argument("--data", required=True)
    parser.add_argument("--c64", metavar="DIR")
    parser.add_argument("--file", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("--drop-saves", action="store_true")
    parser.add_argument("out")
    args = parser.parse_args()
    game = GAMES[args.game]
    data = os.path.expanduser(args.data)
    folders = find_folders(data, game, args.language)
    files, index = convert(folders, os.path.expanduser(args.c64) if args.c64 else data, game)
    game = index.game
    print("%s, %s version, language %s" % (game.disk_name.decode(), game.platform, LANGUAGES[index.language]))
    further = []
    for item in args.file:
        name, path = item.split("=", 1)
        further.append((name.upper().encode(), open(path, "rb").read()))
    files[0] = further + files[0]
    leave_reserve(files, game)
    for name, disk_files, (image, free) in zip(game.images, files, make_game_disks(files, index)):
        path = os.path.join(args.out, name)
        is_first = name == game.images[0]           # the saved games are there, so it stops before anything is written
        saves = saves_there(path, game) if is_first and not args.drop_saves else []
        write(path, add_saves(image, saves))
        if saves:
            print("%s: the saved games of the old disk are on the new one: %s" % (name, " ".join(save[0].decode() for save in saves)))
        print("%s: %d blocks free (%d KB), %d behind the last file" % (name, free, free * DATA_PER_BLOCK // 1024, blocks_behind(disk_files)))
        if is_first:
            spare = len(free_sectors(image)) - sectors_for_saves(game)
            size = game.save_sectors * 2 * DATA_PER_BLOCK
            print("%s: room for %d saved games of %d bytes and one more, and %d sectors" % (name, len(game.saves), size, spare))
    print("index: %d bytes" % len(index.pack()))
    write(os.path.join(args.out, game.save_image), make_save_disk(game))
    print("%s: empty, for saved games" % game.save_image)


if __name__ == "__main__":
    main()
