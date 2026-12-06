"""Prepare a fresh checkout for an incremental build over cached objects.

Usage: python restore_mtimes.py <repository> <out directory>

A fresh checkout gives every file the current time, so the build would
recompile everything even with the previous objects restored from the cache.
This script dates every tracked file (submodules included) back to 2000 and
keeps the current time only on files changed since the commit recorded in
<out>/built_commit.txt by the cached build. Without a cached build it does
nothing.
"""

import os
import subprocess
import sys
import time

OLD = time.mktime((2000, 1, 1, 0, 0, 0, 0, 0, -1))


def git(cwd, *args):
    return subprocess.run(
        ['git', *args],
        cwd=cwd,
        check=True,
        capture_output=True,
        text=True).stdout


def lines(text):
    return [line for line in text.splitlines() if line]


def changed_files(repo, old):
    """Paths, relative to repo, changed between old and HEAD."""
    result = set()
    for path in lines(git(repo, 'diff', '--name-only', old, 'HEAD')):
        full = os.path.join(repo, path)
        if not os.path.isfile(os.path.join(full, '.git')) \
                and not os.path.isdir(os.path.join(full, '.git')):
            result.add(path)
            continue
        # A submodule moved: diff inside it, or rebuild all of it.
        try:
            entry = git(repo, 'ls-tree', old, path).split()
            sub_old = entry[2] if len(entry) > 2 else ''
            inner = changed_files(full, sub_old) if sub_old else None
        except subprocess.CalledProcessError:
            inner = None
        if inner is None:
            inner = set(lines(git(full, 'ls-files', '--recurse-submodules')))
        result.update(path + '/' + p for p in inner)
    return result


def main():
    repo, out = sys.argv[1], sys.argv[2]
    marker = os.path.join(out, 'built_commit.txt')
    if not os.path.isfile(marker):
        print('No cached build, nothing to do.')
        return
    with open(marker) as f:
        old = f.read().strip()
    try:
        git(repo, 'cat-file', '-e', old + '^{commit}')
        changed = changed_files(repo, old)
    except subprocess.CalledProcessError:
        print('Commit ' + old + ' is unknown, building everything.')
        return
    tracked = lines(git(repo, 'ls-files', '--recurse-submodules'))
    for path in tracked:
        full = os.path.join(repo, path)
        if path not in changed and os.path.isfile(full):
            os.utime(full, (OLD, OLD))
    print('Changed since ' + old + ': ' + str(len(changed)) + ' files.')
    for path in sorted(changed)[:50]:
        print('  ' + path)


if __name__ == '__main__':
    main()
