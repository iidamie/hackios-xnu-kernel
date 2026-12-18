#!/usr/bin/env python3
"""Stage the pinned K90 Wi-Fi build without changing the graphics source checkout."""
import argparse
import io
import os
from pathlib import Path
import shutil
import subprocess
import tarfile


REVISION = 'c8102945b3dde58a0210a275eac86b1642b3060b'
REFERENCES = Path(__file__).resolve().parents[4] / 'references'


def prepare(stage, host_tools):
    reference = REFERENCES / 'k90-kernel'
    paths = ('tools', 'wifi', 'xnu/files', 'xnu26', 'NOTICES.md', 'LICENSE', 'xnuloader/wifi_mac.py')
    archive = subprocess.check_output(['git', '-C', reference, 'archive', REVISION, *paths])
    stage.mkdir(parents=True, exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(archive)) as source:
        source.extractall(stage, filter='data')
    subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i',
                    Path(__file__).resolve().with_name('plq110-radio-address.patch')], cwd=stage, check=True)
    linker = stage / 'xnu-deps/host/bin'
    linker.parent.mkdir(parents=True, exist_ok=True)
    if not linker.exists():
        linker.symlink_to(host_tools, target_is_directory=True)
    roc = stage / 'wifi/lx/ath12k/patches/0009-p2p-roc-reuse.patch'
    # Balance the context for GNU patch's zero-fuzz application mid-file.
    roc.write_text(roc.read_text().replace('@@ -5395,5 +5395,9 @@', '@@ -5395,6 +5395,10 @@') + ' \n')
    qdss = roc.with_name('0010-cnss-qdss.patch')
    shutil.copyfile(Path(__file__).with_name(qdss.name), qdss)
    build = stage / 'tools/mk-ath12k.sh'
    text = build.read_text().replace('nm -u -j', 'llvm-nm -u -j').replace('$(size ', '$(llvm-size ')
    # Darwin callbacks cross the XNU boundary in both directions.
    text = text.replace('clang -target arm64-apple-ios16.5',
                        'clang -target arm64e-apple-ios26.5 -fptrauth-calls -fptrauth-returns')
    namespace = stage / 'wifi/lx/include/K90Namespace.h'
    shutil.copyfile(Path(__file__).with_name(namespace.name), namespace)
    text = text.replace('CFLAGS="-mkernel', f'CFLAGS="-include {namespace} -mkernel')
    text = text.replace('lx_os_*|qmi_*|', 'ace6_lx_os_*|ace6_qmi_*|lx_os_*|qmi_*|')
    text = text.replace("printf '_lx_prepare\\n_lx_ring_report\\n_lx_start\\n_lx_stop\\n_lx_transmit",
                        "printf '_ace6_lx_prepare\\n_ace6_lx_ring_report\\n_ace6_lx_start\\n_ace6_lx_stop\\n_ace6_lx_transmit")
    build.write_text(text.replace('-arch arm64 ', '-arch arm64e '))
    env = dict(os.environ, MAX_JOBS=os.environ.get('MAX_JOBS', '6'))
    clang_dir = Path(env.get('XNU_CLANG_DIR', '/opt/unixnu-linux/llvm/bin'))
    if (clang_dir / 'clang').is_file():
        env['PATH'] = str(clang_dir) + os.pathsep + env['PATH']
    subprocess.run(['bash', build], cwd=stage, env=env, check=True)
    (stage / 'wifi-revision').write_text(REVISION + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stage', type=Path)
    parser.add_argument('--host-tools', type=Path, default=Path('/root/hakios26-xnudeps/host/bin'))
    args = parser.parse_args()
    prepare(args.stage.resolve(), args.host_tools.resolve())
