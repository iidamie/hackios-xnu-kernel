#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""CPU-only Qualcomm MDT load planner; never authenticates or loads firmware.

Mirrors A830Zap::{parseMdt,spanInRegion,loadSegments} from
Shad0w23333/Adreno830 @ 1a1321056ffc5428ae925f4680093718b46ca7c2
(MIT). File length includes ELF/hash/signature data; the reserved-memory bound
applies to the relocated load span instead. Vendor bytes are never emitted.
"""
import struct


class InvalidZap(ValueError):
    """The signed image cannot be represented by the A830 loader contract."""


def plan_zap(data, region, region_bytes):
    def require(condition, reason):
        if not condition:
            raise InvalidZap(reason)

    require(len(data) >= 52, "short ELF32 header")
    require(data[:7] == b"\x7fELF\x01\x01\x01", "ELF32 little-endian v1 required")
    h = struct.unpack_from("<16sHHIIIIIHHHHHH", data)
    phoff, shoff, phentsize, phnum, shentsize, shnum = h[5], h[6], h[9], h[10], h[11], h[12]
    require(phentsize == 32 and phnum <= 64 and phoff + phnum * 32 <= len(data), "program headers")
    require(not (shentsize or shnum) or (shentsize == 40 and shoff + shnum * 40 <= len(data)), "section headers")
    headers = [dict(zip(("type", "offset", "vaddr", "paddr", "filesz", "memsz", "flags", "align"),
                        struct.unpack_from("<8I", data, phoff + i * 32))) for i in range(phnum)]
    require(phnum >= 2 and headers[0]["type"] != 1, "first program header")
    hashes = [i for i in range(1, phnum) if headers[i]["flags"] & (7 << 24) == 2 << 24]
    require(bool(hashes), "missing hash segment")
    hash_index = hashes[0]
    hash_header = headers[hash_index]
    header_bytes, hash_bytes = headers[0]["filesz"], hash_header["filesz"]
    require(header_bytes <= len(data), "header metadata range")
    metadata_bytes = header_bytes + hash_bytes
    hash_offset = header_bytes if metadata_bytes == len(data) else hash_header["offset"]
    require(hash_offset + hash_bytes <= len(data) and metadata_bytes <= 4096, "hash metadata range/capacity")
    loads = [(i, p) for i, p in enumerate(headers) if p["type"] == 1 and p["memsz"]
             and p["flags"] & (7 << 24) != 2 << 24]
    require(len(loads) == 1, "exactly one loadable segment required")
    index, load = loads[0]
    require(load["filesz"] <= load["memsz"] and (not load["filesz"] or load["offset"] + load["filesz"] <= len(data)),
            "load segment file/memory bounds")
    low = load["paddr"]
    high = (low + load["memsz"] + 4095) & ~4095
    require(low % 4096 == 0, "load address alignment")
    span = high - low
    require(0 < span <= 8192, "A830 parser maximum load span")
    relocatable = bool(load["flags"] & (1 << 27))
    require(region > 0 and region % 4096 == 0 and region_bytes > 0, "reserved region")
    base = low if relocatable else region
    first, end = low - base, high - base
    require(0 <= first < end <= region_bytes and first + load["memsz"] <= region_bytes, "reserved region span")
    return {
        "entry": h[4], "program_headers": phnum, "header_bytes": header_bytes,
        "hash_index": hash_index, "hash_offset": hash_offset, "hash_bytes": hash_bytes,
        "metadata_bytes": metadata_bytes, "load_index": index,
        "load_offset": load["offset"], "load_paddr": low, "load_filesz": load["filesz"],
        "load_memsz": load["memsz"], "load_flags": load["flags"],
        "min_paddr": low, "max_paddr": high, "span": span, "relocatable": relocatable,
        "region_phys": region, "region_bytes": region_bytes,
        "region_first": first, "region_end": end, "destination_phys": region + first,
    }
