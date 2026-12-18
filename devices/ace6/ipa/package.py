"""Stage the K90 TrollStore build on the Ace 6 RAM auxiliary volume."""
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tarfile


SOURCE = Path(__file__).resolve().parent
REFERENCE = SOURCE.parents[3] / 'references/k90-board/TrollStore'
REMOTE = 'https://github.com/iola1999/TrollStore.git'
REVISION = '0aa937c4a0cf3a0cf043f099f7bb5c2c67dae964'
BUILD_PATHS = ('build_k90.sh', 'LICENSE', 'PrivateSDK', 'RootHelper', 'TrollStore', 'Shared')
APP = 'Applications/TrollStore.app'
HELPER = 'bin/trollstorehelper'
LABEL = 'org.hakios.ace6.trollstore'
INBOX = 'bin/usb-ipa-inbox'
INBOX_LABEL = 'org.hakios.ace6.usb-ipa-inbox'


def add_job(jobs):
    labels = {job.get('Label'): job for job in jobs.values()}
    for label, service in (('com.apple.lsd', 'com.apple.lsd.installation'),
                           ('com.apple.mobile.installd', 'com.apple.mobile.installd'),
                           ('com.apple.containermanagerd', 'com.apple.containermanagerd')):
        if not labels.get(label, {}).get('MachServices', {}).get(service):
            raise ValueError(f'The 23G90 System job cache needs {service} for TrollStore')
    path = f'/System/Library/LaunchDaemons/{LABEL}.plist'
    if LABEL in labels or path in jobs:
        raise ValueError(f'Duplicate TrollStore job: {LABEL}')
    # Give LaunchServices and the container manager time to finish boot tasks.
    jobs[path] = dict(
        Label=LABEL, ProgramArguments=['/hakios/' + HELPER, 'watch'],
        StartInterval=25,
        UserName='root', ProcessType='Background',
        StandardOutPath='/dev/console', StandardErrorPath='/dev/console')
    inbox_path = f'/System/Library/LaunchDaemons/{INBOX_LABEL}.plist'
    if INBOX_LABEL in labels or inbox_path in jobs:
        raise ValueError(f'Duplicate USB IPA inbox job: {INBOX_LABEL}')
    jobs[inbox_path] = dict(
        Label=INBOX_LABEL, ProgramArguments=['/hakios/' + INBOX],
        RunAtLoad=True, UserName='root', ProcessType='Background',
        StandardOutPath='/dev/console', StandardErrorPath='/dev/console')


def checkout(tmp):
    repo = REFERENCE
    if not (repo / '.git').exists():
        repo = tmp / 'trollstore-git'
        subprocess.run(['git', 'init', '-q', repo], check=True)
        subprocess.run(['git', '-C', repo, 'fetch', '--depth=1', REMOTE, REVISION], check=True)
    # Read the Git objects so the build ignores working-tree edits and line endings.
    archive = tmp / 'trollstore.tar'
    subprocess.run(['git', '-C', repo, 'archive', '-o', archive, REVISION, *BUILD_PATHS], check=True)
    src = tmp / 'trollstore-src'
    src.mkdir()
    with tarfile.open(archive) as tar:
        tar.extractall(src, filter='data')
    subprocess.run(['git', 'apply', '--whitespace=nowarn', SOURCE / 'ace6.patch'], cwd=src, check=True)
    return src


def stage(tree, tmp):
    src = checkout(tmp)
    tools = Path('/root/hakios26-tools/darwin-tools-v2.4.0/linux/iphone/bin')
    defaults = {
        'DARWIN_SDK': '/root/hakios26-sdk/iPhoneOS26.5.sdk',
        'XNU_CLANG_DIR': '/opt/unixnu-linux/llvm/bin',
        'DARWIN_DYLIB_LD': str(tools / 'ld'),
        'DARWIN_LDID': str(tools / 'ldid'),
    }
    output = tmp / 'trollstore-build'
    env = {**defaults, **os.environ}
    subprocess.run(['bash', src / 'build_k90.sh', output], env=env, check=True)
    app = output / 'TrollStore.app'
    helper = output / 'trollstorehelper'
    for binary in (helper, app / 'TrollStore'):
        signature = subprocess.check_output([env['DARWIN_LDID'], '-h', binary], stderr=subprocess.STDOUT)
        if b'(adhoc)' not in signature:
            raise ValueError(f'{binary.name} needs an embedded ad-hoc CodeDirectory')
    info = plistlib.loads((app / 'Info.plist').read_bytes())
    if (info.get('CFBundleIdentifier'), info.get('CFBundleExecutable')) != ('com.opa334.TrollStore', 'TrollStore'):
        raise ValueError('Unexpected TrollStore bundle metadata')
    if (app / helper.name).read_bytes() != helper.read_bytes():
        raise ValueError('TrollStore helpers differ')
    shutil.copyfile(src / 'LICENSE', app / 'LICENSE')
    shutil.copytree(app, tree / APP)
    (tree / HELPER).parent.mkdir(exist_ok=True)
    shutil.copy2(helper, tree / HELPER)
    clang = Path(env['XNU_CLANG_DIR']) / 'clang'
    inbox = tree / INBOX
    subprocess.run([clang, '-target', 'arm64e-apple-ios26.0', '-isysroot', env['DARWIN_SDK'],
                    '-Os', '-Wall', '-Wextra', f"--ld-path={env['DARWIN_DYLIB_LD']}",
                    '-Wl,-adhoc_codesign', SOURCE / 'usb-inbox.c', '-o', inbox], check=True)
    files = (tree / HELPER, inbox, *(path for path in sorted((tree / APP).rglob('*')) if path.is_file()))
    return {
        'revision': REVISION,
        'ace6_patch_sha256': hashlib.sha256((SOURCE / 'ace6.patch').read_bytes()).hexdigest(),
        'files': {path.relative_to(tree).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest() for path in files},
    }
