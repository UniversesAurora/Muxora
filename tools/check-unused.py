#!/usr/bin/env python3
"""Reports files nobody uses. The pre-commit hook runs it.

- A header that no file includes, or a product header that only its own .cpp
  and tests include, unless QML names a type declared in it or a step of the
  plan names the file, as what that step will connect.
- A benchmark program that no script runs: nobody would ever start it.
- A script in tools/ that no other script, hook or document names.
"""
import os
import pathlib
import re
import subprocess
import sys

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
INCLUDE = re.compile(r'#include\s+["<]([^">]+)[">]')
TYPE = re.compile(r'^\s*(?:class|struct)\s+(\w+)', re.MULTILINE)
PROGRAM = re.compile(r'qt_add_executable\(([\w-]+)')


def main():
    listed = subprocess.run(['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard'],
                            cwd=REPOSITORY, capture_output=True, check=True).stdout.decode('utf-8').split('\0')
    texts = {}
    for name in listed:
        path = REPOSITORY / name
        if name.endswith(('.cpp', '.hpp', '.qml', '.ps1', '.py', '.md', '.txt')) or name.startswith('tools/hooks/'):
            if not name.startswith('third_party/') and path.is_file():
                texts[name] = path.read_text(encoding='utf-8-sig')
    problems = []

    includers = {}
    for name, text in texts.items():
        if name.endswith(('.cpp', '.hpp')):
            for included in INCLUDE.findall(text):
                includers.setdefault(os.path.basename(included), set()).add(name)
    qml = '\n'.join(text for name, text in texts.items() if name.endswith('.qml'))
    plan = '\n'.join(text for name, text in texts.items() if name.startswith('docs/plan/'))
    for name, text in texts.items():
        if not name.endswith('.hpp') or name in plan:
            continue
        users = includers.get(os.path.basename(name), set())
        if '/src/' in f'/{name}' and '/tests/' not in name:
            users = {user for user in users if '/tests/' not in user and '/benchmarks/' not in user
                     and os.path.splitext(user)[0] != os.path.splitext(name)[0]}
        if not users and not any(re.search(rf'\b{kind}\b', qml) for kind in TYPE.findall(text)):
            problems.append(f'header that only its own source or tests use: {name}')

    scripts = '\n'.join(text for name, text in texts.items() if name.startswith('tools/'))
    for name, text in texts.items():
        if name.endswith('benchmarks/CMakeLists.txt'):
            problems += [f'benchmark that no script runs: {program}'
                         for program in PROGRAM.findall(text) if program not in scripts]
        # verify.ps1 names some of its scripts without the extension.
        if name.startswith('tools/') and name.endswith(('.ps1', '.py')):
            stem = os.path.splitext(os.path.basename(name))[0]
            if not any(stem in other for user, other in texts.items() if user != name):
                problems.append(f'script that nothing names: {name}')

    for problem in problems:
        print(problem)
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
