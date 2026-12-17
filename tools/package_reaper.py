#!/usr/bin/env python3
"""Build zips laid out like REAPER's resource folder. Unzip one into the folder that
REAPER's Options > Show REAPER resource path opens, then restart REAPER.

  python3 tools/package_reaper.py                       # web interface + Lua script
  python3 tools/package_reaper.py --extension FILE      # native extension (.dll or .so)

ReaPack installs the same files from index.xml.
"""
import argparse
import zipfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
licences = {'credits.txt': 'dist/kit/credits.txt', 'COPYING.txt': 'dist/kit/COPYING.txt',
            'NotoMusic-license.txt': 'dist/NotoMusic-license.txt'}

parser = argparse.ArgumentParser()
parser.add_argument('--extension', type=Path, help='built reaper_easymidi-*.dll or .so')
parser.add_argument('--out', type=Path)
args = parser.parse_args()

if args.extension:
    platform = 'windows-x64' if args.extension.suffix == '.dll' else 'linux-' + args.extension.stem.split('-')[-1]
    out = args.out or root / 'build' / f'easy-midi-extension-{platform}.zip'
    files = {'UserPlugins/' + args.extension.name: args.extension,
             'Data/easy_midi/index.html': root / 'dist/index.html',
             'Data/easy_midi/kit/kit.js': root / 'dist/kit/kit.js',
             **{'Data/easy_midi/' + k: root / v for k, v in licences.items()}}
else:
    out = args.out or root / 'build' / 'easy-midi-reaper.zip'
    files = {'Scripts/Easy Midi/Easy Midi.lua': root / 'reaper/Easy Midi.lua',
             'reaper_www_root/easy_midi.html': root / 'dist/index.html',
             'reaper_www_root/easy_midi_kit.js': root / 'dist/kit/kit.js',
             **{'Scripts/Easy Midi/' + k: root / v for k, v in licences.items()}}

out.parent.mkdir(parents=True, exist_ok=True)
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for name, source in files.items():
        z.write(source, name)
print(out)
