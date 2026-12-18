#!/usr/bin/env python3
"""Board additions to common's RAM and UFS 23G90 System images."""
import importlib.util
import os
import plistlib
import runpy
import shutil
import sys
from pathlib import Path

port = Path(__file__).resolve().parents[2] / 'ios26-work/common-ace6'
spec = importlib.util.spec_from_file_location('mkimage26', port / 'darwin/tools/mkimage26.py')
common = importlib.util.module_from_spec(spec)
spec.loader.exec_module(common)
SPOTLIGHT = ('System/Library/PrivateFrameworks/SpotlightResources.framework/'
             'RequiredAssets_root.bundle/AssetData/spotlightservices')
MODELS = ('spotlight_l2', 'spotlight_l3_ios', 'spotlight_l3_ios_v1', 'usr_model')
PORTRAIT_LIBS = tuple('System/Library/CoreImage/PortraitFilters.cifilter/' + name
                      for name in ('default.metallib', 'portrait_filters.metallib'))
# Direct Metal uses the same system shader libraries as the full 23G90 image.
# The RAM profile selects files explicitly. METAL=1 alone only adds MPS and RenderBox.
ICON_LIBS = tuple(
    f'System/Library/{directory}.framework/{name}.metallib'
    for directory, names in (
        ('PrivateFrameworks/IconRendering', ('default', 'binary')),
        ('PrivateFrameworks/CoreUI', ('default',)),
        ('Frameworks/ImageIO', ('default', 'archive')),
        ('Frameworks/CoreImage', (
            'CoreImage', 'default', 'ci_filters', 'ci_filters_stitchable', 'ci_stdlib',
            'ci_stdlib_h', 'ci_stdlib_stitchable', 'ci_stdlib_stitchable_h', 'ci_ubershader',
            'ci_uberwrapper', 'ci_uberwrapper_bin', 'ubershader_archive_bin', 'coreui_archive_bin',
            'CIPortraitBlurStitchableV2', 'CIPortraitBlurStitchableV3', 'photo_style_archive_bin',
            'redeye_repair_archive_bin',
        )),
    ) for name in names
)
DIRECT_LIBS = PORTRAIT_LIBS + ICON_LIBS
CHINESE_DIRS = {'zh_CN.lproj', 'zh-Hans.lproj', 'zh_TW.lproj', 'zh_HK.lproj', 'zh-Hant.lproj'}
LINGUISTIC_DATA = Path('System/Library/LinguisticData')
LANGUAGE_TABLES = (
    ('Applications/Preferences.app/Localizable.loctable', 'General'),
    ('System/Library/CoreServices/SpringBoard.app/SpringBoard.loctable', 'LOW_BATT_TITLE'),
    ('System/Library/PreferenceBundles/InternationalSettings.bundle/InternationalSettings.loctable',
     'SUGGESTED_LANGUAGES'),
    ('System/Library/PrivateFrameworks/UIKitCore.framework/Localizable.loctable',
     'TEXT_FORMATTING_ALIGN_CENTER'),
)


def stage_dictionaries(root, destination):
    source = root / LINGUISTIC_DATA
    destination.mkdir(parents=True, exist_ok=True)
    for path in source.glob('*.plist'):
        shutil.copy2(path, destination / path.name)
    for language in ('root', 'zh', 'zh-Hans', 'en'):
        bundle = f'RequiredAssets_{language}.bundle'
        shutil.copytree(source / bundle, destination / bundle, dirs_exist_ok=True)
    assets = destination / 'RequiredAssets_zh-Hans.bundle/AssetData'
    for name in ('lexicon.dat', 'syllable.dat', 'sys.dic', 'syllablenew.lm/lm.dat'):
        if not (assets / name).stat().st_size:
            raise ValueError(f'Empty Chinese input resource {name}')


def stage_chinese_resources(root, work):
    # Even empty .lproj directories advertise languages in adjacent .loctable files.
    # Only include resources for bundles selected by common, before installing links.
    staged = Path('private/var/staged_system_apps')
    count = 0
    for parent, dirs, _ in os.walk(root):
        languages = CHINESE_DIRS.intersection(dirs)
        dirs[:] = [name for name in dirs if not name.endswith('.lproj')]
        if not languages:
            continue
        rel = Path(parent).relative_to(root)
        if rel.is_relative_to(staged):
            rel = Path('Applications') / rel.relative_to(staged)
        elif rel.is_relative_to('private/var'):
            continue
        bundle = work / rel
        if not bundle.is_dir():
            continue
        for name in sorted(languages):
            source = Path(parent) / name
            if source.is_symlink():
                continue
            shutil.copytree(source, bundle / name, symlinks=True, dirs_exist_ok=True,
                            ignore=shutil.ignore_patterns('*.a2s'))
            count += 1
    print(f'Ace 6: staged {count} Chinese localization directories')


def check_localizations(work):
    for name, key in LANGUAGE_TABLES:
        table = work / name
        strings = plistlib.loads(table.read_bytes())
        for lang in ('en', 'zh_CN'):
            directory = table.parent / (lang + '.lproj')
            if not directory.is_dir() or not strings.get(lang, {}).get(key):
                raise ValueError(f'Missing {lang} localization for {name} ({key})')


def keep_direct_libraries(root):
    libraries = DIRECT_LIBS if '--metal' in sys.argv else PORTRAIT_LIBS
    for name in libraries:
        if not (root / name).is_file() or not (root / name).stat().st_size:
            raise FileNotFoundError(root / name)
    common.KEPT_FILES += libraries
    # common applies --prune after selection, including to PortraitFilters.
    pruned = common.pruned
    keep = frozenset(libraries)
    common.pruned = lambda name: name not in keep and pruned(name)


def model_files(root):
    # Keep whole compiled models, including weights and nested submodels.
    for name in MODELS:
        directory = root / SPOTLIGHT / (name + '.mlmodelc')
        if not (directory / 'coremldata.bin').is_file():
            raise FileNotFoundError(directory)
        for path in sorted(directory.rglob('*')):
            if path.is_file() and not path.is_symlink():
                yield path.relative_to(root).as_posix()


def full_ufs_resources():
    resources = runpy.run_path(str(Path(__file__).with_name('system_resources.py')))
    entries = list(resources['system_entries'](Path(common.I)))
    cache_prefix = resources['CACHE_PATH'] + '/'
    exclave_prefix = resources['EXCLAVE_PATH'] + '/'
    work = Path(common.WORK)

    def staging_path(path):
        for name in ('OS', 'App'):
            prefix = f'private/preboot/Cryptexes/{name}'
            if path == prefix or path.startswith(prefix + '/'):
                return f'System/Cryptexes/{name}' + path[len(prefix):]
        return path

    def selection(_minimal):
        # Common installs the native cache itself before moving OS to preboot.
        return [(staging_path('sbin/launchd' if e.path == 'sbin/launchd.darwin' else e.path), e.source)
                for e in entries if e.kind == 'file' and not e.path.startswith((cache_prefix, exclave_prefix))]

    def stage_directories():
        for entry in entries:
            if entry.kind == 'dir' and not entry.path.startswith(exclave_prefix):
                dst = work / staging_path(entry.path)
                dst.mkdir(parents=True, exist_ok=True)
                shutil.copymode(entry.source, dst)
        check_localizations(work)
        return 0

    common.selection = selection
    common.english_lprojs = stage_directories
    common.links = lambda _minimal: [(staging_path(e.path), e.target)
                                     for e in entries if e.kind == 'link'
                                     and not e.path.startswith(exclave_prefix)]
    print(f'Ace 6: {len(entries)} original System entries, including all localizations')


if __name__ == '__main__':
    if not os.environ.get('WORK') or not os.environ.get('IOS'):
        raise SystemExit('Use build-23g90-resident.sh with its temporary work tree')
    if os.environ.get('ACE6_FULL_UFS') == '1':
        if '--metal' not in sys.argv or '--native-arm64e' not in sys.argv or '--prune' in sys.argv or '--min' in sys.argv:
            raise SystemExit('Full UFS System requires native arm64e and --metal')
        full_ufs_resources()
    else:
        common.KEPT_FILES += tuple(model_files(Path(common.ROOT)))
    if os.environ.get('ACE6_FULL_UFS') != '1' and '--metal' in sys.argv and '--prune' not in sys.argv:
        english_lprojs = common.english_lprojs

        def localized_bundles():
            count = english_lprojs()
            stage_chinese_resources(Path(common.ROOT), Path(common.WORK))
            check_localizations(Path(common.WORK))
            stage_dictionaries(Path(common.ROOT), Path(common.WORK) / LINGUISTIC_DATA)
            return count

        common.english_lprojs = localized_bundles
    if os.environ.get('ACE6_DIRECT_METAL') == '1':
        # common's RAM profile includes MPS and RenderBox through METAL=1.
        # The --metal switch also expands the app and framework resource set.
        os.environ['METAL'] = '1'
        keep_direct_libraries(Path(common.ROOT))
        links = common.links
        def direct_links(minimal):
            return links(minimal) + [('System/Library/Extensions/AnnibaleMetal.bundle',
                                      '/hakios/lib/AnnibaleMetal.bundle')]
        common.links = direct_links
    common.main()
