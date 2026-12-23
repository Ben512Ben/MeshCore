#!/usr/bin/python3

# PlatformIO post-build step for ESP32-S3 boards: moves the end of the application image to a position inside its 64 KB flash page
# that is known to boot on the Heltec V4.
#
# Why: on a Heltec V4 some builds went into an endless reset loop right after the second-stage bootloader, with no output. The
# image itself was valid (checksum and SHA-256 fine). Test images showed that the same code boots or loops depending only on where
# the END of the image falls inside its 64 KB flash page: images that ended near offset 0x97D0 booted, images that ended at 0xC4D8
# or later (up to 0xF460) all looped, and the failing firmware booted once padded so that it ended at 0x97D0. The cause is not
# understood; this is an empirical workaround.
#
# Exact positions used: the last data segment ends at offset 0x97A8 inside its 64 KB page, so the whole image ends at 0x97D0. That is
# exactly where both images that booted had their tail (the old firmware, and the new firmware once padded).
#
# What it does: inserts one extra segment of zeros (loaded into unused heap RAM, so it does nothing at run time) just after the
# flash-mapped code and rodata segments, so the image ends at offset TARGET_END inside a 64 KB page. The segment count, checksum
# and SHA-256 are updated. The code and data are untouched. Costs between 4 bytes and 64 KB of flash.

import hashlib
import struct

TARGET_END = 0x97D0          # where the whole image ends inside a 64 KB page (the position of the images that booted)
TARGET_LAST_SEG_END = 0x97A8 # where the last data segment ends inside its 64 KB page (the checksum and SHA-256 follow it)
PAD_ADDR = 0x3FCC0000        # unused heap RAM on the ESP32-S3: above this firmware's static data, below the bootloader's memory
PAD_ADDR_LIMIT = 0x3FCE3000  # the padding must end below this (the bootloader's own RAM starts at 0x3FCE3808)
MAX_SEGMENTS = 16


def _is_flash_mapped(load_addr):
    return (0x3C000000 <= load_addr < 0x3E000000) or (0x42000000 <= load_addr < 0x44000000)


def pad_image_bytes(d):
    """Returns (new_bytes, message). new_bytes is None when nothing was changed."""
    if len(d) < 32 + 24 or d[0] != 0xE9:
        return None, "not an ESP image, left alone"
    nseg = d[1]
    chip_id = struct.unpack("<H", d[12:14])[0]
    hash_appended = d[23]
    if chip_id != 0x0009:
        return None, "not an ESP32-S3 image, left alone"
    if not hash_appended:
        return None, "image has no appended SHA-256, left alone"
    if nseg >= MAX_SEGMENTS:
        return None, "too many segments to add one, left alone"
    off = 24
    segs = []
    for _ in range(nseg):
        load_addr, length = struct.unpack("<II", d[off:off + 8])
        segs.append((load_addr, d[off + 8:off + 8 + length]))
        off += 8 + length
    body_len = off                                   # header + segments
    csum_off = body_len + (15 - (body_len % 16))     # the checksum byte is the last byte of a 16 byte block
    end_len = csum_off + 1 + 32
    if d[csum_off] != _xor_checksum(segs) or hashlib.sha256(d[:csum_off + 1]).digest() != d[csum_off + 1:csum_off + 33] or end_len != len(d):
        return None, "image checksum or hash does not verify, left alone"
    if body_len % 0x10000 == TARGET_LAST_SEG_END:
        return None, "already ends at 0x%04X in its 64 KB page, no padding needed" % TARGET_END
    # size of the padding data so that the last segment ends at TARGET_LAST_SEG_END (a segment is an 8 byte header plus the data)
    pad_data = (TARGET_LAST_SEG_END - body_len - 8) % 0x10000
    if pad_data < 4:
        pad_data += 0x10000
    if pad_data % 4 != 0 or PAD_ADDR + pad_data > PAD_ADDR_LIMIT:
        return None, "could not find a padding size, left alone"
    # insert after the last flash-mapped (code / rodata) segment
    last_flash = max(i for i, (a, _) in enumerate(segs) if _is_flash_mapped(a))
    segs.insert(last_flash + 1, (PAD_ADDR, b"\0" * pad_data))
    out = bytearray(d[:24])
    out[1] = len(segs)
    for load_addr, data in segs:
        out += struct.pack("<II", load_addr, len(data)) + data
    out += b"\0" * (15 - (len(out) % 16)) + bytes([_xor_checksum(segs)])
    out += hashlib.sha256(bytes(out)).digest()
    assert len(out) % 0x10000 == TARGET_END
    return bytes(out), "added a %d byte padding segment: image grew from %d to %d bytes, now ends at 0x%04X in its 64 KB page" % (
        pad_data, len(d), len(out), TARGET_END)


def _xor_checksum(segs):
    c = 0xEF
    for _, data in segs:
        for b in data:
            c ^= b
    return c


def pad_file(path):
    with open(path, "rb") as f:
        d = f.read()
    new, msg = pad_image_bytes(d)
    if new is not None:
        with open(path, "wb") as f:
            f.write(new)
    print("pad-image: %s: %s" % (path, msg))
    return new is not None


try:
    Import("env")   # only inside a PlatformIO build
except NameError:
    env = None

if env is not None:
    def _post_bin(source, target, env):
        mcu = env.BoardConfig().get("build.mcu", "")
        if mcu != "esp32s3":
            return
        pad_file(str(target[0]))

    env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", _post_bin)
