#!/usr/bin/env python3
"""Build build/easy-midi-reaper.zip, laid out like REAPER's resource folder.

Unzip it into the folder that REAPER's Options > Show REAPER resource path opens.
ReaPack installs the same files from index.xml.
"""
import zipfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
files = {
    'Scripts/Easy Midi/Easy Midi.lua': 'reaper/Easy Midi.lua',
    'reaper_www_root/easy_midi.html': 'dist/index.html',
    'reaper_www_root/easy_midi_kit.js': 'dist/kit/kit.js',
    'Scripts/Easy Midi/credits.txt': 'dist/kit/credits.txt',
    'Scripts/Easy Midi/COPYING.txt': 'dist/kit/COPYING.txt',
    'Scripts/Easy Midi/NotoMusic-license.txt': 'dist/NotoMusic-license.txt',
}
out = root / 'build' / 'easy-midi-reaper.zip'
out.parent.mkdir(exist_ok=True)
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for name, source in files.items():
        z.write(root / source, name)
print(out)
