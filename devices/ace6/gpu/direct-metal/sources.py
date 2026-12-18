"""Fetch absent sparse checkouts. Never update an existing reference in place."""
from pathlib import Path
import json
import subprocess

HERE = Path(__file__).resolve().parent
SOURCES = json.loads((HERE / 'sources.json').read_text())


def kernel_source(path):
    repo = HERE.parents[4] / 'references/k90-kernel'
    revision = SOURCES['k90-kernel'][1]
    return subprocess.check_output(['git', '-C', repo, 'show', revision + ':' + path], text=True)


def check_sources(fetch=False):
    for name, (repo, revision, *paths) in SOURCES.items():
        folder = HERE.parents[4] / 'references' / name
        def git(*args):
            return subprocess.check_output(['git', '-C', folder, *args], text=True).strip()
        if fetch and not folder.exists():
            folder.mkdir(parents=True)
            git('init')
            git('remote', 'add', 'origin', f'https://github.com/{repo}.git')
            git('config', 'core.autocrlf', 'false')
            git('sparse-checkout', 'set', '--cone', *paths)
            git('fetch', '--depth=1', '--filter=blob:none', 'origin', revision)
            git('checkout', '--detach', revision)
        if (git('rev-parse', 'HEAD') != revision or not all((folder / p).is_dir() for p in paths)
                or git('status', '--porcelain', '--', *paths)):
            raise ValueError(f'{name}: expected clean reference {revision} with {paths}')
        print(name, revision)
    return SOURCES


if __name__ == '__main__':
    check_sources(fetch=True)
