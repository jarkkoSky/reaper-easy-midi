"""Sets the version for a new release in every file that names it, and prints it.

Usage: python3 tools/release_version.py patch|minor|major [--notes TEXT] [--time ISO]
The new version is the latest vX.Y.Z git tag bumped by one step. With no tag yet it
counts from 0.1.0, so the first minor release is 0.2.0."""
import argparse, datetime, re, subprocess
from pathlib import Path

root = Path(__file__).resolve().parent.parent


def latest_tag(cwd=root):
    tags = subprocess.run(['git', 'tag', '-l', 'v*'], cwd=cwd, capture_output=True, text=True, check=True).stdout
    versions = [tuple(map(int, m.groups())) for m in re.finditer(r'^v(\d+)\.(\d+)\.(\d+)$', tags, re.M)]
    return max(versions, default=(0, 1, 0))


def bump(version, step):
    major, minor, patch = version
    return {'major': (major + 1, 0, 0), 'minor': (major, minor + 1, 0), 'patch': (major, minor, patch + 1)}[step]


def sub(path, pattern, replacement, count):
    text = path.read_text(encoding='utf-8')
    new, n = re.subn(pattern, replacement, text)
    if n != count:
        raise SystemExit(f'{path.name}: expected {count} match(es) of {pattern!r}, found {n}')
    path.write_text(new, encoding='utf-8')


def apply(version, notes, time, base=root):
    v = '.'.join(map(str, version))
    index = base / 'index.xml'
    sub(index, r'<version name="[^"]*" author="([^"]*)" time="[^"]*">',
        lambda m: f'<version name="{v}" author="{m[1]}" time="{time}">', 2)
    # Every file ReaPack installs comes from the tagged release, so all packages match.
    sub(index, r'/releases/download/v[\d.]+/', f'/releases/download/v{v}/', 2)
    sub(index, r'/raw/(?:main|v[\d.]+)/', f'/raw/v{v}/', 11)
    notes = notes or f'Version {v}. The GitHub release lists what changed.'
    cdata = notes.replace(']]>', ']]]]><![CDATA[>')
    sub(index, r'(?s)<changelog><!\[CDATA\[.*?\]\]></changelog>', lambda m: f'<changelog><![CDATA[{cdata}]]></changelog>', 2)
    sub(base / 'reaper' / 'Easy Midi.lua', r'(?m)^-- @version .*$', f'-- @version {v}', 1)
    sub(base / 'native' / 'CMakeLists.txt', r'(project\(reaper_easymidi VERSION )[\d.]+', lambda m: m[1] + v, 1)
    return v


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('step', choices=['patch', 'minor', 'major'])
    parser.add_argument('--notes', default='')
    parser.add_argument('--time', default=datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ'))
    args = parser.parse_args()
    print(apply(bump(latest_tag(), args.step), args.notes.strip(), args.time))
