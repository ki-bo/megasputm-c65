#!/usr/bin/env python3
"""Conversion tool of the C65 version: writes the two game disks (D81) from the original game data.

  make_disks.py --data DIR [--file NAME=PATH ...] [--save-disk SAVE.D81] DISK1.D81 DISK2.D81

DIR holds the files of the user's own game: the Amiga LFL files in disk1/ and disk2/ (ADF images are not read yet) and
the disk images of the C64 version (*.d64). --file puts a further file in front on disk 1 (boot program, code banks).
--save-disk writes an empty 1581 disk too, for saved games (any formatted one will do that is not a game disk).

The LFL files keep their format, but
- the bytes are plain: the original's ^ 0xff is undone here, the engine copies them by DMA;
- the Amiga sounds are cut out of them. What lies behind moves up, and the index follows;
- a room resource ends with its strip table (strip_table), so the engine can decode any strip of the room first. The word at
  offset 8 of the room header, 0 in the original, is the table's offset;
- 60.LFL has the sounds of the C64 version, as src/setup/room54.c makes it: u32 size, u16 offset per sound, the sounds;
- 00.LFL is an index of our own, which the engine reads as one block (diskio.c, lfl_index):
    "C5", version, language (index.h LANG_*)        4
    objects: owner and state                        1 per object
    rooms: disk to ask for (0, 1)                   1 per room
    rooms: track of the LFL on disk 1 | on disk 2   1 | 1 per room
    rooms: block of the LFL on disk 1 | on disk 2   1 | 1 per room
    costumes: room | offset in the LFL              1 | 2 per costume
    scripts, sounds: as costumes
    disk sides: checksum of the first sector        2 per side, 160 of disk 1, then 160 of disk 2 (side_checksums)
  Track 0: the LFL is not on this disk; it may be on both. Room 0: no such resource. The columns lie one behind the other.
- which LFL is on which disk, and in what order, is our own (Game.disks): what is needed everywhere
  is on both. Scripts and costumes used far from their room move into an LFL on both disks (Game.shared, move_shared).

Every file is one unbroken row of blocks, only track 40 is left out, so the engine computes a block from the start and the
offset. The engine reads whole disk sides, so an LFL file starts at a side's first block where that saves one. check_unbroken reads each image again and stops with an error if that is not so. The disks are normal 1581 disks.
"""
import argparse
import glob
import hashlib
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

DATA_PER_BLOCK = 254
BLOCKS_PER_TRACK = 40
BLOCKS_PER_SIDE = 20
DIRECTORY_TRACK = 40
TRACKS = 80
IMAGE_SIZE = TRACKS * BLOCKS_PER_TRACK * 256

INDEX_FILE = b"00.LFL"
INDEX_MAGIC = b"C5"
INDEX_VERSION = 3


class Game:
    """Zak McKracken (src/index.h)."""
    objects, rooms, costumes, scripts, sounds = 780, 61, 40, 155, 120
    sid_room = 60                               # ROOM_SID_SOUNDS
    sid_disk = 0
    amiga_magic = 0x0100
    languages = {0x8213: 0, 0x4220: 1}          # 16 bit sum of the Amiga index (index.c): LANG_EN, LANG_DE
    disk_name = b"ZAK MCKRACKEN"
    disk_ids = (b"Z1", b"Z2")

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
    # What a version of the game with longer texts may leave off a disk (it is on the other one), the first one first
    may_leave = ((44,), (44, 37))
    reserve = 162                               # blocks left free behind the files of each disk (40 KB): the engine grows

    # Scripts and costumes that are needed where their own LFL is not: they move into the LFL shared_room, which is on both disks.
    # In the order of use: those of the start of the game first.
    shared_room = 59                            # a room the game never enters
    shared = (("scripts", (2, 4, 131, 3, 20, 10, 11, 9, 108, 5, 6, 150, 78, 71, 82, 83, 128, 133, 125)),
              ("costumes", (3, 4, 7, 36, 8, 9, 39)))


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

    def __init__(self, game=Game):
        self.game = game
        self.language = 0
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
        out = INDEX_MAGIC + bytes((INDEX_VERSION, self.language)) + self.objects + bytes(self.room_disk)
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
    def unpack(cls, data, game=Game):
        self = cls(game)
        if data[:3] != INDEX_MAGIC + bytes((INDEX_VERSION,)):
            error("00.LFL is not our index")
        self.language = data[3]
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


# --- the Amiga files ----------------------------------------------------------------------------------------------------

def read_amiga_index(data, game):
    """The Amiga 00.LFL, decoded: language, objects, disk of each room (0, 1; None: no such room), per kind [(room, offset)]."""
    magic, objects = struct.unpack_from("<HH", data)
    if magic != game.amiga_magic or objects != game.objects:
        error("00.LFL is not the index of the Amiga version")
    words = struct.unpack("<%dH" % (len(data) // 2), data[:len(data) // 2 * 2])
    checksum = sum(words) & 0xffff
    if checksum not in game.languages:
        error("00.LFL: unknown version of the game (checksum %04x)" % checksum)
    position = 4 + objects
    tables = []
    for count in (game.rooms, game.costumes, game.scripts, game.sounds):
        if data[position] != count:
            error("00.LFL: %d entries where %d are expected" % (data[position], count))
        first = data[position + 1:position + 1 + count]
        offsets = struct.unpack_from("<%dH" % count, data, position + 1 + count)
        tables.append(list(zip(first, offsets)))
        position += 1 + 3 * count
    disks = [disk - 0x31 if disk in (0x31, 0x32) else None for disk, offset in tables[0]]
    return game.languages[checksum], data[4:4 + objects], disks, tables[1:]


def read_lfl(folder, room):
    for part in ("disk1", "disk2", "."):
        path = os.path.join(folder, part, "%02d.LFL" % room)
        if os.path.exists(path):
            return coded(open(path, "rb").read())
    error("%02d.LFL not found under %s" % (room, folder))


def cut_sounds(room, data, kept, sounds):
    """An LFL file (decoded) without its sounds. kept, sounds: offsets of the resources that stay (0, the room, too) and of the
    sounds. Bytes of no resource may follow a sound only (leftovers in the Amiga files) and go with it.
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


# --- the sounds of the C64 version (src/setup/room54.c) -----------------------------------------------------------------

D64_SECTORS = [0] + [21] * 17 + [19] * 7 + [18] * 6 + [17] * 5
C64_OBJECTS, C64_ROOMS, C64_COSTUMES, C64_SCRIPTS, C64_SOUNDS = 775, 59, 38, 155, 127


def amiga_sound_map():
    """mapAmigaSnds of room54.c: the number of the C64 sound for each Amiga sound, 0: none."""
    text = open(os.path.join(HERE, "..", "..", "src", "setup", "room54.c")).read()
    body = re.search(r"mapAmigaSnds\[\] = \{(.*?)\};", text, re.S).group(1)
    return [int(n) for n in re.findall(r"\d+", re.sub(r"//.*", "", body))]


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


def sid_sound_file(folder, game):
    """60.LFL, decoded, and the offset of each sound in it (0: none)."""
    disks = find_c64_disks(folder)
    index = disks[0x31]
    position = 2 + C64_OBJECTS
    room_disk = index[position:position + C64_ROOMS]
    room_places = index[position + C64_ROOMS:]
    position += 3 * C64_ROOMS + 3 * C64_COSTUMES + 3 * C64_SCRIPTS
    sound_room = index[position:position + C64_SOUNDS]
    sound_offset = struct.unpack_from("<%dH" % C64_SOUNDS, index, position + C64_SOUNDS)

    numbers = amiga_sound_map()
    if len(numbers) != game.sounds:
        error("room54.c maps %d sounds, not %d" % (len(numbers), game.sounds))
    start = 4 + 2 * len(numbers)
    offsets = []
    sounds = b""
    for number in numbers:
        if number == 0 or sound_offset[number] == 0xffff:
            offsets.append(0)
            continue
        room = sound_room[number]
        image = disks[room_disk[room]]
        sector, track = room_places[2 * room], room_places[2 * room + 1]
        at = (sum(D64_SECTORS[:track]) + sector) * 256 + sound_offset[number]
        size, = struct.unpack_from("<H", image, at)
        if at + size > len(image):
            error("C64 sound %d ends behind the end of its disk" % number)
        offsets.append(start + len(sounds) if size else 0)
        sounds += image[at:at + size]
    data = struct.pack("<I", start + len(sounds)) + struct.pack("<%dH" % len(offsets), *offsets) + sounds
    return data, offsets


# --- the conversion -----------------------------------------------------------------------------------------------------

def convert(folder, game=Game):
    """The files of each disk [(name, data)] and the index, without the places of the files (make_game_disks)."""
    language, objects, room_disk, tables = read_amiga_index(read_lfl(folder, 0), game)
    costumes, scripts, sounds = tables
    index = Index(game)
    index.language = language
    index.objects = objects

    rooms = {}
    for room in range(1, game.rooms):
        if room == game.sid_room:
            data, offsets = sid_sound_file(folder, game)
            index.sounds = [(room if offset else 0, offset) for offset in offsets]
        else:
            if room_disk[room] is None:
                continue
            kept = {offset for r, offset in costumes + scripts if r == room} | {0}
            cut = {offset for r, offset in sounds if r == room}
            data, moved = cut_sounds(room, read_lfl(folder, room), kept, cut)
            data, longer = add_strip_table(data)
            for new, old in ((index.costumes, costumes), (index.scripts, scripts)):
                for i, (r, offset) in enumerate(old):
                    if r == room:
                        new[i] = (room, moved[offset] + longer)
        rooms[room] = data
    move_shared(rooms, index)
    for room, data in rooms.items():
        if len(data) > 0xffff:
            error("%02d.LFL is over 64 KB" % room)
    if set(rooms) != set(game.disks[0] + game.disks[1]):
        error("the rooms of the game are not those of the disk layout")
    files = [(INDEX_FILE, index.pack())], []            # the contents come with the places
    for disk in (1, 0):
        for room in game.disks[disk]:
            index.room_disk[room] = disk                # on both: the first
            files[disk].append((lfl_name(room), rooms[room]))
    return files, index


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


def leave_reserve(files, game=Game):
    """Takes LFL files off a disk (game.may_leave) until game.reserve blocks are free on it. files: per disk [(name, data)]."""
    for disk, disk_files in enumerate(files):
        names = [lfl_name(room) for room in game.may_leave[disk]]
        while True:
            if blocks_behind(disk_files) >= game.reserve:
                break
            on_other = [name for name, data in files[1 - disk]]
            leaving = [i for name in names for i, (n, data) in enumerate(disk_files) if n == name and n in on_other]
            if not leaving:
                print("make_disks: disk %d has less than %d blocks in reserve" % (disk + 1, game.reserve))
                break
            print("make_disks: %s is not on disk %d in this version" % (disk_files[leaving[0]][0].decode(), disk + 1))
            del disk_files[leaving[0]]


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
    for name, data in files[1]:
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
    for image, starts, free in images():
        check_unbroken(image)
        out.append((image, free))
    return out


def make_save_disk():
    """An empty 1581 disk for saved games. Its name must not be that of the game disks: the engine does not save to those."""
    return make_d81([], b"ZAK SAVES", b"SV")[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--data", required=True)
    parser.add_argument("--file", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("--save-disk", metavar="PATH")
    parser.add_argument("disk1")
    parser.add_argument("disk2")
    args = parser.parse_args()
    files, index = convert(os.path.expanduser(args.data))
    further = []
    for item in args.file:
        name, path = item.split("=", 1)
        further.append((name.upper().encode(), open(path, "rb").read()))
    files = [further + files[0], files[1]]
    leave_reserve(files)
    disks = make_game_disks(files, index)
    for path, (image, free) in zip((args.disk1, args.disk2), disks):
        with open(path, "wb") as f:
            f.write(image)
        print("%s: %d blocks free (%d KB)" % (path, free, free * DATA_PER_BLOCK // 1024))
    print("behind the last file: %d, %d blocks free" % tuple(blocks_behind(disk_files) for disk_files in files))
    print("index: %d bytes" % len(index.pack()))
    if args.save_disk:
        with open(args.save_disk, "wb") as f:
            f.write(make_save_disk())
        print("%s: empty, for saved games" % args.save_disk)


if __name__ == "__main__":
    main()
