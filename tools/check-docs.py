#!/usr/bin/env python3
"""Checks the Markdown documents, or one commit message.

Without arguments, reports and exits with 1 when any is found:
- relative links whose file or heading anchor does not exist. Only files
  known to Git count, with the exact case, as in a fresh clone;
- documents that cannot be reached by following links from README.md or
  AGENTS.md (the documentation index is reached from README.md);
- absolute Windows paths with concrete directory names, which would expose
  a machine's local layout in this public repository;
- repository paths in backticks that do not exist, except in designs and
  plans, which name files that are still to be written;
- dates, which tell a story instead of a present fact. The changelog may
  have them, and so may code spans, for example a protocol version;
- statements that something is not done yet, outside the plan and the
  changelog. The plan says it once and others link to its step: when the
  finished step is deleted, the broken links show what to update;
- AGENTS.md or another rule document over its size limit. Remove what no
  longer helps, or move or split what does; do not cut useful rules to fit.

With --staged, checks what is about to be committed instead of the working
tree. With --commit-message, checks the message's title and machine paths;
the scopes come from the table in CONTRIBUTING.md. tools/hooks runs both.

Usage: python tools/check-docs.py [--staged | --commit-message <file>]
"""
import pathlib
import posixpath
import re
import subprocess
import sys
import unicodedata
import urllib.parse
from collections import deque

REPOSITORY = pathlib.Path(__file__).resolve().parent.parent
# Not part of the documentation set: the Claude bridge file and license texts.
UNINDEXED = {'CLAUDE.md'}
UNINDEXED_PREFIXES = ('third_party/licenses/',)
PLANNED_PREFIXES = ('docs/design/', 'docs/plan/')
# In characters. Every session reads AGENTS.md in full, so it stays short. The
# other rules are read when needed; their limit only catches runaway growth.
AGENTS_LIMIT = 5000
RULES_LIMIT = 10000
RULES = re.compile(r'docs/(?:notes/)?(?!lua-guide)[^/]+\.md')  # The Lua guide is a manual.
DATE = re.compile(r'(?<![\d/-])20\d\d-[01]\d(?:-[0-3]\d)?(?![\d-])')
# Only wordings about the project's own progress. "尚未" alone also describes
# behavior, as in a click that has not run yet.
NOT_DONE = re.compile(r'(?:尚未|还没有?|还未|暂未|仍未)(?:实现|接入|提供|支持)|目前的实现|留待|^(?:状态：)?(?:设计稿|规划|草案|已实现|未开始)[，。].*', re.MULTILINE)
CODE_SPAN = re.compile(r'```.*?```|`[^`\n]*`', re.DOTALL)
MAY_HOLD_PROGRESS = ('docs/plan.md', 'docs/plan/', 'CHANGELOG.md', *UNINDEXED_PREFIXES)
REPOSITORY_PATH = re.compile(r'`((?:modules|src|tools|docs|third_party)/[A-Za-z0-9_./-]+)`')
TITLE = re.compile(r'^(?:(?:fixup|squash)! )?([^\s:,]+)(?:, ([^\s:,]+))?: \S')
LINK = re.compile(r'\]\((?!https?:|mailto:)([^)\s]+)\)')
MACHINE_PATH = re.compile(r'(?<![A-Za-z0-9])[A-Za-z]:[\\/]+[^\s`"\'<>|*?，。；、（）()]+')
# Placeholders in examples, and locations that are the same on every Windows machine.
NEUTRAL_PATH = re.compile(r'[A-Za-z]:[\\/]+(?:path\b|\.\.\.|…|(?:Windows|Users[\\/]+u)[\\/`"])', re.IGNORECASE)
HEADING = re.compile(r'^#{1,6}\s+(.*)$')
SLUG_CATEGORIES = {'Lu', 'Ll', 'Lt', 'Lm', 'Lo', 'Nd', 'Nl', 'No'}


staged_texts = None


def git(*arguments, **options):
    return subprocess.run(['git', *arguments], cwd=REPOSITORY, capture_output=True, check=True, **options).stdout


def list_files(*options):
    return [name for name in git('ls-files', '-z', *options).decode('utf-8').split('\0') if name]


def load_staged(names):
    output = git('cat-file', '--batch', input=''.join(f':{name}\n' for name in names).encode('utf-8'))
    texts, position = {}, 0
    for name in names:
        end = output.index(b'\n', position)
        size = int(output[position:end].split()[-1])
        texts[name] = output[end + 1:end + 1 + size].decode('utf-8-sig')
        position = end + size + 2
    return texts


def read(name):
    if staged_texts is not None:
        return staged_texts[name]
    return (REPOSITORY / name).read_text(encoding='utf-8-sig')


def machine_paths(text):
    return [match.group(0) for match in MACHINE_PATH.finditer(text) if not NEUTRAL_PATH.match(text, match.start())]


def slug(heading):
    # GitHub's anchors: lower case, spaces become hyphens, and only letters,
    # digits, hyphens and underscores are kept.
    kept = []
    for character in heading.strip().lower():
        if character == ' ':
            kept.append('-')
        elif character in '-_' or unicodedata.category(character) in SLUG_CATEGORIES:
            kept.append(character)
    return ''.join(kept)


anchor_cache = {}


def anchors(relative):
    if relative in anchor_cache:
        return anchor_cache[relative]
    found, counts, fence = set(), {}, False
    for line in read(relative).splitlines():
        if line.startswith('```'):
            fence = not fence
            continue
        match = None if fence else HEADING.match(line)
        if not match:
            continue
        name = slug(match.group(1).replace('`', ''))
        count = counts.get(name, 0)
        counts[name] = count + 1
        found.add(name if count == 0 else f'{name}-{count}')
    anchor_cache[relative] = found
    return found


def resolve(origin, target):
    return posixpath.normpath(posixpath.join(posixpath.dirname(origin), target))


def size_limit(name):
    if name == 'AGENTS.md':
        return AGENTS_LIMIT
    return RULES_LIMIT if RULES.fullmatch(name) else None


def allowed_scopes():
    # The rows of the scope table; the row of a scope with parts, written as
    # `scope/<...>`, names the parts in its second column.
    scopes = set()
    for line in read('CONTRIBUTING.md').splitlines():
        match = re.match(r'\| (`[^|]*)\|([^|]*)\|$', line)
        if not match:
            continue
        first, second = match.groups()
        for scope in re.findall(r'`([^`]+)`', first):
            if '/<' in scope:
                scopes.update(scope[:scope.index('<')] + part for part in re.findall(r'`([a-z0-9-]+)`（', second))
            else:
                scopes.add(scope)
    return scopes


def check_message(path):
    global staged_texts
    staged_texts = load_staged(['CONTRIBUTING.md'])
    with open(path, encoding='utf-8-sig') as file:
        lines = [line.rstrip() for line in file if not line.startswith('#')]
    title = next((line for line in lines if line), '')
    problems = [f'machine path: {found}' for found in machine_paths('\n'.join(lines))]
    if not title.startswith('Revert "'):
        match = TITLE.match(title)
        if not match:
            problems.append(f'the title needs a scope, as in "docs: Summary": {title}')
        else:
            allowed = allowed_scopes()
            problems.extend(f'scope "{scope}" is not in the table of CONTRIBUTING.md'
                            for scope in match.groups() if scope and scope not in allowed)
        if len(title) > 75:
            problems.append(f'the title has {len(title)} characters, the limit is 75: {title}')
    for problem in problems:
        print(problem)
    return 1 if problems else 0


def main(staged):
    global staged_texts
    if staged:
        repository_files = list_files()
    else:
        repository_files = [name for name in list_files('--cached', '--others', '--exclude-standard')
                            if (REPOSITORY / name).is_file()]
    files = [name for name in repository_files if name.endswith('.md')]
    if staged:
        staged_texts = load_staged(files)
    existing = {'.', *repository_files}
    for name in repository_files:
        existing.update(str(parent) for parent in pathlib.PurePosixPath(name).parents)
    problems, links = [], {}

    for name in files:
        text = read(name)
        targets = []
        for match in LINK.finditer(text):
            path, _, fragment = match.group(1).partition('#')
            target = resolve(name, urllib.parse.unquote(path)) if path else name
            if target not in existing:
                problems.append(f'missing link target: {name} -> {match.group(1)}')
                continue
            targets.append(target)
            if fragment and target.endswith('.md') and urllib.parse.unquote(fragment) not in anchors(target):
                problems.append(f'missing anchor: {name} -> {match.group(1)}')
        links[name] = targets
        problems.extend(f'machine path: {name} -> {found}' for found in machine_paths(text))
        if not name.startswith(PLANNED_PREFIXES):
            for match in REPOSITORY_PATH.finditer(text):
                if match.group(1).rstrip('/') not in existing:
                    problems.append(f'missing repository path: {name} -> {match.group(1)}')
        prose = CODE_SPAN.sub('', text)
        if name != 'CHANGELOG.md' and not name.startswith(UNINDEXED_PREFIXES):
            problems.extend(f'date: {name} -> {match.group(0)}' for match in DATE.finditer(prose))
        if not name.startswith(MAY_HOLD_PROGRESS):
            problems.extend(f'not done yet, belongs in the plan: {name} -> {match.group(0)[:40]}'
                            for match in NOT_DONE.finditer(prose))
        limit = size_limit(name)
        if limit and len(text) > limit:
            problems.append(f'too long: {name} has {len(text)} characters, the limit is {limit}')

    reached, queue = set(), deque(['README.md', 'AGENTS.md'])
    while queue:
        name = queue.popleft()
        if name in reached:
            continue
        reached.add(name)
        queue.extend(target for target in links.get(name, []) if target not in reached)
    for name in files:
        if name in reached or name in UNINDEXED or name.startswith(UNINDEXED_PREFIXES):
            continue
        problems.append(f'not reachable from README.md or AGENTS.md: {name}')

    if problems:
        for problem in problems:
            print(problem)
        print(f'Documentation check failed: {len(problems)} problem(s) in {len(files)} files.')
        return 1
    print(f'Documentation check passed: {len(files)} files.')
    return 0


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8', errors='replace')
    if sys.argv[1:2] == ['--commit-message'] and len(sys.argv) == 3:
        sys.exit(check_message(sys.argv[2]))
    if sys.argv[1:] not in ([], ['--staged']):
        sys.exit(__doc__)
    sys.exit(main(staged=len(sys.argv) > 1))
