#!/usr/bin/env python3
"""Install common's first-run keyboard preference in the volatile /var tree."""
from pathlib import Path, PurePosixPath
import plistlib
import sys


COMMON = Path(__file__).resolve().parents[2] / 'ios26-work/common-ace6'
REL = 'var/mobile/Library/Preferences/com.apple.keyboard.preferences.plist'
KEY = 'DidShowContinuousPathIntroduction'


def seed_keyboard(aux):
    # The minimal image has no UIKeyboardContinuousPathIntroduction movies.
    source = COMMON / 'userland/userland' / REL
    defaults = plistlib.loads(source.read_bytes())
    if defaults.get(KEY) is not True:
        raise ValueError('Missing common keyboard introduction preference')
    skel = aux / 'etc/var.skel'
    manifest = skel.read_text()
    lines = [line.split('\t') for line in manifest.splitlines()]
    dst = '/private/' + REL
    parent = str(PurePosixPath(dst).parent)
    if not any(row[:1] == ['d'] and row[4:5] == [parent] for row in lines):
        raise ValueError('Missing mobile preferences directory in var.skel')
    entry = ['f', '600', '501', '501', dst, '/' + REL]
    existing = [row for row in lines if row[4:5] == [dst]]
    if existing and existing != [entry]:
        raise ValueError('Conflicting or duplicate keyboard preference in var.skel')
    target = aux / REL
    values = plistlib.loads(target.read_bytes()) if target.exists() else {}
    values[KEY] = defaults[KEY]
    target.write_bytes(plistlib.dumps(values, fmt=plistlib.FMT_BINARY))
    if not existing:
        skel.write_bytes((manifest.rstrip('\n') + '\n' + '\t'.join(entry) + '\n').encode())
    return target


if __name__ == '__main__':
    seed_keyboard(Path(sys.argv[1]))
