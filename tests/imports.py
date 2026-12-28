"""End-to-end regression test. Uses the actual reader, private cache and generated files."""
import gzip
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

from mesh_fixtures import write_samples


def test(exe, work, profile):
    cache = work / 'cache'
    env = dict(os.environ, XDG_CACHE_HOME=str(cache), XDG_CONFIG_HOME=str(work / 'config'))
    env.pop('QINGLAN3D_NO_CACHE', None)
    env.pop('DISPLAY', None)
    env.pop('WAYLAND_DISPLAY', None)

    def inspect(path, *options, reject=None):
        p = subprocess.run([exe, '--parts', *options, path], env=env, encoding='utf-8',
                           capture_output=True, timeout=25)
        if reject is not None:
            assert p.returncode == 1 and reject in p.stderr, (path, p)
            return
        assert p.returncode == 0 and not p.stderr, (path, p)
        d = json.loads(p.stdout)
        assert d['parts'] == len(d['instances']) > 0 and d['meshes'] > 0, d
        assert d['triangles'] or d['lines'], d
        return d

    folder = work / '示例 模型'
    write_samples(folder)
    files = [p for p in folder.iterdir() if p.suffix not in {'.bin', '.mtl'}]
    assert len(files) == 14
    for path in files:
        d = inspect(path, '--no-cache')
        assert not d['cached'] and d['format'].lower() == path.suffix[1:]
        if path.stem == 'pair':
            assert d['parts'] == 2 and d['meshes'] == 1 and d['unit'] == 'mm'
            assert abs(d['size'][0] - 50) < .001
        elif path.stem.startswith('line'):
            assert d['triangles'] == 0 and d['lines'] in (1, 2)
        elif path.suffix == '.x3d':
            assert d['triangles'] == 12
        else:
            assert sorted(d['size']) == [0, 10, 20] and d['unit'] == ('mm' if path.suffix == '.dae' else '')
        if path.suffix == '.stl':
            assert (d['triangles'], d['lines']) == (2, 4)
    upper = folder / '中文 零件.StL'
    upper.write_bytes((folder / 'ascii.stl').read_bytes())
    assert not inspect(upper)['cached'] and inspect(upper)['cached']
    entries = list((cache / profile / 'models').glob('*.qlm'))
    assert len(entries) == 1 and entries[0].is_file(), entries
    assert not (cache / ('qinglan3d' if profile == 'qinglan3d-preview' else 'qinglan3d-preview')).exists()
    if os.name != 'nt':  # NTFS permissions are inherited ACLs, not POSIX mode bits.
        assert entries[0].stat().st_mode & 0o077 == 0
    entries[0].write_bytes(b'truncated')
    assert not inspect(upper)['cached'] and inspect(upper)['cached']
    upper.write_bytes(upper.read_bytes().replace(b'20 ', b'30 '))
    d = inspect(upper)
    assert not d['cached'] and d['size'][0] == 30
    assert not inspect(upper, '--refresh')['cached'] and not inspect(upper, '--no-cache')['cached']
    assert not inspect(folder / 'pair.gltf')['cached'] and not inspect(folder / 'pair.gltf')['cached']

    step = (Path(__file__).resolve().parents[1] / 'assets/QL-32.step').read_bytes()
    ep = folder / 'model.EP'
    for source, expected in [(step, 'STEP'), ((folder / 'binary.stl').read_bytes(), 'STL'),
                             ((folder / 'ascii.stl').read_bytes(), 'STL'), ((folder / 'pair.glb').read_bytes(), 'GLB')]:
        ep.write_bytes(source)
        assert inspect(ep)['format'] == expected
    raw = folder / '试验.STP'
    raw.write_bytes(step)
    fast = inspect(raw)
    assert not fast['cached'] and inspect(raw)['cached']
    assert fast['parts'] == 27 and fast['meshes'] == 13 and fast['size'] == [164, 116, 112]
    assert {i['name'] for i in fast['instances']} >= {'Ribbed cast housing', 'Bored spindle'}
    fine = inspect(raw, '--fine')
    assert not fine['cached'] and fine['triangles'] > fast['triangles']
    assert inspect(raw, '--fine')['cached']
    zip_path = folder / '中文 装配.STPZ'
    with zipfile.ZipFile(zip_path, 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('装配/轴承座.step', step)
    gz_path = folder / 'demo.stepz'
    gz_path.write_bytes(gzip.compress(step))
    for archive in [zip_path, gz_path]:
        assert inspect(archive)['size'] == fast['size']
    for ext, message in [('ep', '.ep'), ('eprt', 'eDrawings'), ('easm', 'eDrawings'),
                         ('edrw', 'eDrawings'), ('sldprt', 'SOLIDWORKS'), ('sldasm', 'SOLIDWORKS'),
                         ('step', 'STEP'), ('stl', 'STL'), ('zzz', '不支持')]:
        bad = folder / ('invalid.' + ext)
        bad.write_bytes(b'not a CAD model')
        inspect(bad, reject=message)
    empty = folder / 'empty.stl'
    empty.touch()
    inspect(empty, reject='为空')
    inspect(folder / 'absent.stp', reject='无法读取')
    protected = folder / 'existing.png'
    protected.write_bytes(b'unchanged')
    p = subprocess.run([exe, '--sample', '--snapshot', protected], env=env, capture_output=True)
    assert p.returncode == 1 and protected.read_bytes() == b'unchanged'
    print('Imports, instances, units, EP detection, cache recovery and failure cases passed')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ql-test-') as root:
        test(Path(sys.argv[1]).resolve(), Path(root), sys.argv[2] if len(sys.argv) > 2 else 'qinglan3d')
