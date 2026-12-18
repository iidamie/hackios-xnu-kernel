#!/usr/bin/env python3
"""Check the Ace 6 XNUP bundle and the static init extracted from its APFS root."""

import hashlib
import json
import os
import struct
import sys
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def payload_entries(data):
    require(32 <= len(data) <= 64 * 1024 * 1024, "XNUP exceeds the Ace 6 RAM staging limit")
    magic, size = struct.unpack_from("<4sI", data)
    require(magic == b"XNUP" and size == len(data) - 8, "Invalid XNUP header")
    entries, offset = {}, 8
    while offset + 24 <= len(data):
        raw_name, size, reserved = struct.unpack_from("<16sII", data, offset)
        offset += 24
        name = raw_name.rstrip(b"\0").decode("ascii")
        if not name:
            require(size == reserved == 0 and offset == len(data), "Invalid XNUP terminator")
            return entries
        padded_end = offset + ((size + 15) & ~15)
        require(padded_end <= len(data) and reserved == 0 and name not in entries, "Invalid XNUP entry")
        entries[name] = data[offset:offset + size]
        offset = padded_end
    raise ValueError("Missing XNUP terminator")


def inspect_macho(data):
    magic, cpu, subtype, kind, count, command_bytes = struct.unpack_from("<6I", data)
    require((magic, cpu, subtype & 0xFFFFFF, kind) == (0xFEEDFACF, 0x100000C, 2, 2),
            "Expected an arm64e Mach-O executable")
    segments, entry, fixups, keys, dyld = [], None, None, False, False
    offset, end = 32, 32 + command_bytes
    require(end <= len(data), "Load commands exceed image")
    for _ in range(count):
        require(offset + 8 <= end, "Truncated Mach-O load command")
        cmd, length = struct.unpack_from("<II", data, offset)
        require(length >= 8 and length % 8 == 0 and offset + length <= end, "Invalid load command length")
        if cmd == 0x19:
            require(length >= 72, "Truncated Mach-O segment")
            va, vs, fileoff, fs, _, prot, sections = struct.unpack_from("<4Q3I", data, offset + 24)
            require(fs <= vs and fileoff + fs <= len(data) and va + vs < 1 << 64, "Segment exceeds image")
            require(72 + sections * 80 <= length, "Truncated Mach-O sections")
            if vs:
                segments.append((va, vs, prot))
            for index in range(sections):
                section = offset + 72 + index * 80
                names, segname, _, size = struct.unpack_from("<16s16sQQ", data, section)
                keys |= names.rstrip(b"\0") == b"__pac_keys" and segname.rstrip(b"\0") == b"__DATA" and size == 80
        if cmd == 0x5:
            require(length >= 280, "Truncated ARM64 thread state")
            entry = struct.unpack_from("<Q", data, offset + 272)[0]
        if cmd == 0x80000034:
            require(length == 16, "Invalid chained fixups command")
            start, size = struct.unpack_from("<II", data, offset + 8)
            require(size >= 32 and start + size <= len(data), "Chained fixups exceed image")
            fixups = data[start:start + size]
        dyld |= cmd == 0xE
        offset += length
    require(offset == end and entry is not None and any(va <= entry < va + vs and p & 4 for va, vs, p in segments),
            "Mach-O entry is outside executable segments")
    return segments, entry, fixups, keys, dyld


def kernel_fixups(fixups, segments):
    version, starts, _, _, imports = struct.unpack_from("<5I", fixups)
    require(version == 0 and starts + 4 <= len(fixups) and imports == 0, "Unsupported kernel fixups header")
    count = struct.unpack_from("<I", fixups, starts)[0]
    require(starts + 4 + count * 4 <= len(fixups), "Truncated kernel fixup segment table")
    offsets = struct.unpack_from(f"<{count}I", fixups, starts + 4)
    base = min(va for va, _, _ in segments)
    size_by_offset = {va - base: vs for va, vs, _ in segments}
    used = 0
    for offset in filter(None, offsets):
        at = starts + offset
        require(at + 22 <= len(fixups), "Truncated kernel fixup segment")
        size, page_bytes, fmt, seg_offset, _, pages = struct.unpack_from("<IHHQIH", fixups, at)
        require(fmt == 7 and seg_offset in size_by_offset and page_bytes in (4096, 16384),
                "Kernel fixup format or segment is unsupported by the loader")
        require(22 + pages * 2 <= size <= len(fixups) - at, "Invalid kernel fixup pages")
        used += 1
    require(used > 0, "Kernel has no ARM64E_KERNEL fixup segments")
    return used


def main(payload_path, init_path):
    payload = Path(payload_path).read_bytes()
    entries = payload_entries(payload)
    require(set(entries) == {"kernel", "ramdisk", "identity", "cmdline"}, "Unexpected XNUP entries")
    root = entries["ramdisk"]
    require(root[32:36] == b"NXSB" and len(root) % 4096 == 0, "Inline ramdisk is not an APFS container")
    require(entries["identity"].startswith(b"IDNT") and b"iPhone18,1" in entries["identity"], "Expected v53ap identity")
    segments, kernel_entry, fixups, keys, dyld = inspect_macho(entries["kernel"])
    large_va = os.environ.get("ACE6_LARGE_KERNEL_VA", "0")
    require(large_va in ("0", "1"), "ACE6_LARGE_KERNEL_VA must be 0 or 1")
    link_address = 0xFFFFFE0007004000 if large_va == "1" else 0xFFFFFFF007004000
    require(min(va for va, _, _ in segments) == link_address and fixups and keys and not dyld,
            "Kernel layout or PAC metadata is inconsistent with the Ace 6 loader")
    _, init_entry, init_fixups, _, init_dyld = inspect_macho(Path(init_path).read_bytes())
    require(not init_fixups and not init_dyld, "PID 1 probe must be a freestanding static executable")
    metadata = {
        "payload_bytes": len(payload),
        "payload_sha256": hashlib.sha256(payload).hexdigest(),
        "entry_bytes": {kind: len(data) for kind, data in entries.items()},
        "entry_sha256": {kind: hashlib.sha256(data).hexdigest() for kind, data in entries.items()},
        "kernel_entry": hex(kernel_entry),
        "kernel_link_address": hex(link_address),
        "kernel_fixup_segments": kernel_fixups(fixups, segments),
        "init_entry": hex(init_entry),
        "boot_args": entries["cmdline"].decode("ascii").rstrip("\0"),
        "hardware_tested": False,
    }
    print(json.dumps(metadata, indent=2))


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except (ValueError, struct.error) as error:
        sys.exit(f"Ace 6 RAM boot verification: {error}")
