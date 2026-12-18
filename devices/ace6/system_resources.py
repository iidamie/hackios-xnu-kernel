#!/usr/bin/env python3
"""Map the extracted 23G90 system and Cryptexes to their UFS paths."""
from dataclasses import dataclass
import os
from pathlib import Path
import stat


CACHE_PATH = 'private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld'
EXCLAVE_PATH = 'private/preboot/Cryptexes/ExclaveOS'
STAGED_APPS = 'private/var/staged_system_apps/'
# Common builds board-specific job plists and their cache.
JOB_PATHS = (
    'System/Library/LaunchDaemons', 'System/Library/LaunchAngels',
    'System/Library/NanoLaunchDaemons', 'System/Library/xpc/launchd.plist',
)
WALLPAPER_DEFAULT = 'Library/Wallpaper/DefaultWallpapers~iphone.plist'


@dataclass(frozen=True)
class Entry:
    path: str
    source: Path
    kind: str
    mode: int
    size: int
    target: str | None = None


def system_entries(ios):
    root = ios / 'rootfs'
    observed = set()

    def scan(base, prefix='', rootfs=False):
        for child in sorted(os.scandir(base), key=lambda item: item.name):
            path = prefix + child.name
            if rootfs and (path in JOB_PATHS or path == 'private/var'):
                continue
            if child.name.endswith('.a2s') or child.name == '.done':
                continue
            if path.startswith(CACHE_PATH + '/') and child.name.endswith('.symbols'):
                continue
            source = Path(child.path)
            info = child.stat(follow_symlinks=False)
            mode = info.st_mode
            target = None
            dest = 'sbin/launchd.darwin' if rootfs and path == 'sbin/launchd' else path
            if stat.S_ISLNK(mode):
                kind = 'link'
                target = os.readlink(source)
                if target == str(root) or target.startswith(str(root) + '/'):
                    target = target[len(str(root)):] or '/'
                if target.startswith('/' + STAGED_APPS):
                    target = '/Applications/' + target[len(STAGED_APPS) + 1:]
            elif stat.S_ISDIR(mode):
                kind = 'dir'
            elif stat.S_ISREG(mode):
                kind = 'file'
            else:
                raise ValueError(f'Unsupported System input: {source}')
            if dest in observed:
                raise ValueError(f'Overlapping System inputs at /{dest}')
            observed.add(dest)
            yield Entry(dest, source, kind, stat.S_IMODE(mode), info.st_size, target)
            if kind == 'dir':
                yield from scan(source, path + '/', rootfs)

    yield from scan(root, rootfs=True)
    yield from scan(root / STAGED_APPS, 'Applications/')
    for name, prefix in (('os', 'private/preboot/Cryptexes/OS'), ('app', 'private/preboot/Cryptexes/App'),
                         ('exclave', EXCLAVE_PATH)):
        base = ios / 'cryptex' / name
        if not (base / '.done').is_file():
            raise FileNotFoundError(f'Unpacked 23G90 Cryptex missing: {base}')
        yield from scan(base, prefix + '/')
