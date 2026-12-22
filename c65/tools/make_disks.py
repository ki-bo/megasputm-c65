#!/usr/bin/env python3
"""Conversion tool of the C65 version: writes the two game disks (D81) from the original game data.

  make_disks.py --data DIR [--file NAME=PATH ...] DISK1.D81 DISK2.D81

DIR holds the files of the user's own game: the Amiga LFL files in disk1/ and disk2/ (ADF images are not read yet) and
the disk images of the C64 version (*.d64). --file puts a further file in front on disk 1 (boot program, code banks).

The LFL files keep their format (each byte ^ 0xff), but
- the Amiga sounds are cut out of them. What lies behind moves up, and the index follows;
- 60.LFL has the sounds of the C64 version, as src/setup/room54.c makes it: u32 size, u16 offset per sound, the sounds;
- 00.LFL is an index of our own, which the engine reads as one block (diskio.c, lfl_index), each byte ^ 0xff:
    "C5", version, language (index.h LANG_*)        4
    objects: owner and state                        1 per object
    rooms: disk (0, 1) | track | block of the LFL   1 | 1 | 1 per room
    costumes: room | offset in the LFL              1 | 2 per costume
    scripts, sounds: as costumes
  Track 0: no such LFL. Room 0: no such resource. The columns lie one behind the other.

Every file is one unbroken row of blocks, only track 40 is left out, so the engine computes a block from the start and the
offset. check_unbroken reads each image again and stops with an error if that is not so. The disks are normal 1581 disks.
"""
import argparse
import glob
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

DATA_PER_BLOCK = 254
BLOCKS_PER_TRACK = 40
DIRECTORY_TRACK = 40
TRACKS = 80
IMAGE_SIZE = TRACKS * BLOCKS_PER_TRACK * 256

INDEX_FILE = b"00.LFL"
INDEX_MAGIC = b"C5"
INDEX_VERSION = 1


class Game:
    """Zak McKracken (src/index.h)."""
    objects, rooms, costumes, scripts, sounds = 780, 61, 40, 155, 120
    sid_room = 60                               # ROOM_SID_SOUNDS
    sid_disk = 0
    amiga_magic = 0x0100
    languages = {0x8213: 0, 0x4220: 1}          # 16 bit sum of the Amiga index (index.c): LANG_EN, LANG_DE
    disk_name = b"ZAK MCKRACKEN"
    disk_ids = (b"Z1", b"Z2")


def error(text):
    sys.exit("make_disks: " + text)


def coded(data):
    return bytes(b ^ 0xff for b in data)


def lfl_name(room):
    return b"%02d.LFL" % room


# --- the index ----------------------------------------------------------------------------------------------------------

class Index:
    """Our index: objects (bytes), language, room_disk, room_start [(track, block)], and per kind [(room, offset)]."""

    KINDS = ("costumes", "scripts", "sounds")

    def __init__(self, game=Game):
        self.game = game
        self.language = 0
        self.objects = bytes(game.objects)
        self.room_disk = [0] * game.rooms
        self.room_start = [(0, 0)] * game.rooms
        for kind in self.KINDS:
            setattr(self, kind, [(0, 0)] * getattr(game, kind))

    def pack(self):
        out = INDEX_MAGIC + bytes((INDEX_VERSION, self.language)) + self.objects + bytes(self.room_disk)
        out += bytes(t for t, b in self.room_start) + bytes(b for t, b in self.room_start)
        for kind in self.KINDS:
            places = getattr(self, kind)
            out += bytes(room for room, offset in places)
            out += struct.pack("<%dH" % len(places), *(offset for room, offset in places))
        return coded(out)

    @classmethod
    def unpack(cls, data, game=Game):
        self = cls(game)
        data = coded(data)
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
        tracks = take(game.rooms)
        self.room_start = list(zip(tracks, take(game.rooms)))
        for kind in cls.KINDS:
            n = getattr(game, kind)
            rooms = take(n)
            setattr(self, kind, list(zip(rooms, struct.unpack("<%dH" % n, take(2 * n)))))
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

    files = ([(INDEX_FILE, index.pack())], [])          # the contents come with the places
    for room in range(1, game.rooms):
        if room == game.sid_room:
            data, offsets = sid_sound_file(folder, game)
            index.sounds = [(room if offset else 0, offset) for offset in offsets]
            disk = game.sid_disk
        else:
            disk = room_disk[room]
            if disk is None:
                continue
            kept = {offset for r, offset in costumes + scripts if r == room} | {0}
            cut = {offset for r, offset in sounds if r == room}
            data, moved = cut_sounds(room, read_lfl(folder, room), kept, cut)
            for new, old in ((index.costumes, costumes), (index.scripts, scripts)):
                for i, (r, offset) in enumerate(old):
                    if r == room:
                        new[i] = (room, moved[offset])
        if len(data) > 0xffff:
            error("%02d.LFL is over 64 KB" % room)
        index.room_disk[room] = disk
        files[disk].append((lfl_name(room), coded(data)))
    return files, index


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


def make_d81(files, name, disk_id):
    """A D81 with the files [(name, data)] in this order from track 1 on. Returns the image, the start of each file
    {name: (track, block)} and the number of free blocks."""
    image = bytearray(IMAGE_SIZE)
    used = [set() for _ in range(TRACKS + 1)]
    entries = []
    starts = {}
    place = (1, 0)
    for file_name, data in files:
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
    header = bytes((DIRECTORY_TRACK, 3, 0x44, 0)) + name.ljust(16, b"\xa0") + b"\xa0\xa0" + disk_id + b"\xa03D\xa0\xa0"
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


def make_game_disks(files, index):
    """The images of the disks. files: per disk [(name, data)], the index file 00.LFL among them; its contents are made here,
    when the places of all LFL files are known. Returns [(image, free blocks)]."""
    game = index.game
    index.room_disk = [0] * game.rooms
    index.room_start = [(0, 0)] * game.rooms
    for disk, disk_files in enumerate(files):
        starts = make_d81(disk_files, game.disk_name, game.disk_ids[disk])[1]
        for room in range(game.rooms):
            if lfl_name(room) in starts:
                index.room_disk[room] = disk
                index.room_start[room] = starts[lfl_name(room)]
    out = []
    for disk, disk_files in enumerate(files):
        complete = [(name, index.pack() if name == INDEX_FILE else data) for name, data in disk_files]
        image, starts, free = make_d81(complete, game.disk_name, game.disk_ids[disk])
        check_unbroken(image)
        out.append((image, free))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--data", required=True)
    parser.add_argument("--file", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("disk1")
    parser.add_argument("disk2")
    args = parser.parse_args()
    files, index = convert(os.path.expanduser(args.data))
    further = []
    for item in args.file:
        name, path = item.split("=", 1)
        further.append((name.upper().encode(), open(path, "rb").read()))
    disks = make_game_disks([further + files[0], files[1]], index)
    for path, (image, free) in zip((args.disk1, args.disk2), disks):
        with open(path, "wb") as f:
            f.write(image)
        print("%s: %d blocks free (%d KB)" % (path, free, free * DATA_PER_BLOCK // 1024))
    print("index: %d bytes" % len(index.pack()))


if __name__ == "__main__":
    main()
