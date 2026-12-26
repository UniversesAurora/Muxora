#!/usr/bin/env python3
"""Looks with qmllint for properties that the QML code uses and nothing has.

QML does not tell of them at run time: a width that is bound to a misspelt
property is quietly reset. The modules are read from a build directory, where
they are complete with the types from C++.

Only types that are known for sure are looked at. An object that comes as a
plain QtObject or Item can have more than its declared type says.
"""
import argparse
import json
import re
import subprocess
import sys
from pathlib import Path

# Not "... on type T::p with type B", which tells of a declared base as well.
# Properties that are set are left out: a misspelt one stops the file from
# loading, and qmllint loses track of types that name each other.
READ = re.compile(r'^Member "[^"]+" not found on type "(?!QObject"|QQuickItem")')


def modules(build: Path):
    """The import path and the files of each QML module of the build."""
    for part in ('modules', 'src'):
        for qmldir in sorted((build / part).rglob('qmldir')):
            text = qmldir.read_text(encoding='utf-8')
            if name := re.search(r'^module (\S+)', text, re.MULTILINE):
                # Not all that is in the folder: deleted files stay there.
                names = sorted(set(re.findall(r'\S+\.qml$', text, re.MULTILINE)))
                yield qmldir.parents[name[1].count('.') + 1], [qmldir.parent / file for file in names]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qmllint', required=True, type=Path)
    parser.add_argument('--build', required=True, type=Path)
    arguments = parser.parse_args()

    found = list(modules(arguments.build))
    files = [str(file) for _, listed in found for file in listed]
    if not files:
        print(f'No QML modules in {arguments.build}. Build first.')
        return 1
    imports = [option for path in sorted({path for path, _ in found}) for option in ('-I', str(path))]
    run = subprocess.run([arguments.qmllint, '--json', '-', *imports, *files], capture_output=True, encoding='utf-8')
    problems = [
        f"{Path(file['filename']).name}:{warning.get('line', 0)}: {warning['message']}"
        for file in json.loads(run.stdout)['files'] for warning in file['warnings']
        if READ.match(warning['message'])
    ]
    if problems:
        print('\n'.join(problems))
        return 1
    print(f'QML check passed: {len(files)} files in {len(found)} modules.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
