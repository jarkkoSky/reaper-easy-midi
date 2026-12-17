"""Run: python3 tests/release_version_test.py"""
import shutil, subprocess, sys, tempfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(root / 'tools'))
import release_version as rv

assert rv.bump((0, 1, 0), 'minor') == (0, 2, 0)
assert rv.bump((0, 2, 3), 'patch') == (0, 2, 4)
assert rv.bump((0, 2, 3), 'major') == (1, 0, 0)

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    git = lambda *a: subprocess.run(['git', *a], cwd=tmp, check=True, capture_output=True)
    git('init', '-q'); git('-c', 'user.name=t', '-c', 'user.email=t@t', 'commit', '-q', '--allow-empty', '-m', 'x')
    assert rv.latest_tag(tmp) == (0, 1, 0), 'no tags yet: count from 0.1.0'
    for tag in ['v0.2.0', 'v0.10.1', 'v0.9.9', 'not-a-version', 'v1.0.0-rc1']:
        git('tag', tag)
    assert rv.latest_tag(tmp) == (0, 10, 1), 'numeric order, plain vX.Y.Z only'

    for f in ['index.xml', 'reaper/Easy Midi.lua', 'native/CMakeLists.txt']:
        (tmp / f).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(root / f, tmp / f)
    assert rv.apply((1, 2, 3), 'Fixed ]]> things', '2027-01-02T03:04:05Z', tmp) == '1.2.3'
    index = (tmp / 'index.xml').read_text()
    assert index.count('<version name="1.2.3" author="jarkkoSky" time="2027-01-02T03:04:05Z">') == 2
    assert index.count('/releases/download/v1.2.3/') == 2 and index.count('/raw/v1.2.3/') == 11
    assert '/raw/main/' not in index and 'v0.2.0' not in index
    assert index.count('<changelog><![CDATA[Fixed ]]]]><![CDATA[> things]]></changelog>') == 2
    assert '-- @version 1.2.3\n' in (tmp / 'reaper/Easy Midi.lua').read_text()
    assert 'project(reaper_easymidi VERSION 1.2.3 ' in (tmp / 'native/CMakeLists.txt').read_text()
    # Running it again (e.g. a retried release) still finds every place.
    rv.apply((1, 2, 4), '', '2027-01-02T03:04:05Z', tmp)
    index = (tmp / 'index.xml').read_text()
    assert index.count('/raw/v1.2.4/') == 11
    assert index.count('<changelog><![CDATA[Version 1.2.4. The GitHub release lists what changed.]]></changelog>') == 2, 'no notes: no stale changelog'
print('release version tests passed')
