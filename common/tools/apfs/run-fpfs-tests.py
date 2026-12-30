#!/usr/bin/env python3
"""Run host-only FPFS regressions on newly generated APFS Data images."""

import argparse
from contextlib import closing
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys

from apfs import Container, INO_EXT_TYPE_DSTREAM

HERE = Path(__file__).resolve().parent
SANITIZERS = "-O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all -fno-pie -no-pie"
CHECKER_DIAGNOSTIC = "Inline compressed file: size is too big."

# Each case gets its own image. The random operations also exercise orphan purge.
CASES = (
    ("purge-stats", "purge-stats", ()),
    ("evict", "evict", ()),
    ("evict-marked", "evict", ("--keep-evicted",)),
    ("dataless-ranges", "dataless-ranges", ()),
    ("dataless-ranges-marked", "dataless-ranges", ("--keep-partial",)),
    ("dataless-dir", "dataless-dir", ()),
    ("dataless-dir-marked", "dataless-dir", ("--keep-placeholders",)),
    ("dataless", "dataless", ()),
    ("dir-stats", "dir-stats", ()),
    ("sync-root", "sync-root", ()),
    ("ops", "ops2", ("500", "37", "10")),
    ("ops-stats", "ops2", ("800", "41", "10")),
)


def run(argv, log, env=None, check=True):
    print("$", shlex.join(map(str, argv)), file=log, flush=True)
    result = subprocess.run(argv, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(result.stdout, end="", file=log, flush=True)
    if check:
        result.check_returncode()
    return result


def verify_retained_directories(image):
    """Check the two FPFS directory header formats directly from disk."""
    with closing(Container(image)) as container:
        volume, = container.volumes()
        cases = (
            ("/temp", 0x80000002, (0xfffffe << 40) | ((1 << 40) - 7), b"\xa5" * 4),
            ("/cloud-dir", 0x80000001, 17, b""),
        )
        for path, kind, size, extra in cases:
            oid, dtype = volume.lookup(path)
            inode = volume.inode(oid)
            expected = struct.pack("<IIQ", 0x636d7066, kind, size) + extra
            if (dtype != 4 or not inode.is_dir or
                    inode.bsd_flags & 0x40000020 != 0x40000020 or
                    inode.internal_flags & 0x40000 or INO_EXT_TYPE_DSTREAM in inode.xf or
                    volume.xattr_bytes(oid, "com.apple.decmpfs") != expected):
                raise ValueError(f"{image}: invalid FPFS directory metadata at {path}")
        oid, dtype = volume.lookup("/project.pkg")
        if (dtype != 4 or volume.inode(oid).bsd_flags & 0x40000020 or
                volume.xattr_bytes(oid, "com.apple.decmpfs") is not None or
                {name for name, _, _ in volume.dir_entries(oid)} != {"data", "local"}):
            raise ValueError(f"{image}: invalid published package")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="clang")
    parser.add_argument("--apfsck", required=True, type=Path, help="path to independent apfsck")
    parser.add_argument("out", type=Path, help="new directory for binaries, images and logs")
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    empty = out / "empty"
    empty.mkdir()
    tool = out / "apfs-wtest"
    check_tool = args.apfsck.resolve()
    env = dict(os.environ, CC=args.cc, APFS_SRC=str(HERE.parent.parent / "fs/apfs"),
               TOOL_CFLAGS=SANITIZERS)
    env.pop("APFS_WTEST_DIR_STATS", None)
    env.pop("APFS_WTEST_DEFER", None)
    checked = 0
    with (out / "host.log").open("w", encoding="utf-8") as log:
        run(["bash", HERE / "build-wtest.sh", tool], log, env)
        for label, command, extra in CASES:
            image = out / f"{label}.apfs"
            run([sys.executable, "-B", HERE / "mkapfs.py", "--slack", "32768",
                 "-o", image, f"Data={empty}"], log)
            case_env = env if label != "ops-stats" else dict(env, APFS_WTEST_DIR_STATS="1", APFS_WTEST_DEFER="1")
            run([tool, command, image, *extra], log, case_env)
            if command == "ops2":
                run([tool, "purge", image], log, case_env)
            result = run([check_tool, image], log, check=False)
            if label == "dataless-dir-marked":
                verify_retained_directories(image)
                print("FPFS directory headers and published package verified from disk.", file=log)
            if label == "dataless-dir-marked" and result.stdout.strip() == CHECKER_DIAGNOSTIC:
                print("apfsck reported its inline compression limit on the retained package.", file=log)
            else:
                result.check_returncode()
                if CHECKER_DIAGNOSTIC in result.stdout:
                    raise ValueError(f"{image}: unexpected apfsck diagnostic")
                checked += 1
            print(f"{args.cc}: {label} passed host tests", flush=True)
        summary = f"{args.cc}: {len(CASES)} host cases passed, apfsck passed {checked}/{len(CASES)} images"
        print(summary, file=log)
        print(summary)


if __name__ == "__main__":
    main()
