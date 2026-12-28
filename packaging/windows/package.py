"""Build and check a portable x64 ZIP with native Windows Python 3.12.

python packaging/windows/package.py --prefix C:\\msys64\\ucrt64 --build build --out dist
"""
from argparse import ArgumentParser
import hashlib
import json
import mmap
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
import struct
import subprocess
import tempfile
import zipfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PIXBUF = Path('lib/gdk-pixbuf-2.0/2.10.0')


def copy(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)


def imports(path):
    """Read the PE32+ import and delay-import tables without loading the DLL."""
    with path.open('rb') as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as pe:
        def read(fmt, offset):
            return struct.unpack_from('<' + fmt, pe, offset)

        header, = read('I', 0x3c)
        signature, machine, count, size = read('4sHH12xH', header)
        optional = header + 24
        if pe[:2] != b'MZ' or signature != b'PE\0\0' or machine != 0x8664 or read('H', optional) != (0x20b,):
            raise ValueError(f'Expected a Windows x64 binary: {path}')
        sections = [read('III', optional + size + 40 * i + 12) for i in range(count)]

        def offset(rva):
            for address, length, raw in sections:
                if address <= rva < address + length:
                    return raw + rva - address
            raise ValueError(f'Invalid import address in {path}')

        for index, stride, name_field in [(1, 20, 12), (13, 32, 4)]:
            if index >= read('I', optional + 108)[0]:
                continue
            rva, length = read('II', optional + 112 + 8 * index)
            if not rva:
                continue
            start = offset(rva)
            for entry in range(start, start + length, stride):
                name, = read('I', entry + name_field)
                if not name:
                    break
                pos = offset(name)
                end = pe.find(b'\0', pos, pos + 260)
                if end <= pos:
                    raise ValueError(f'Invalid import name in {path}')
                dll = pe[pos:end].decode('ascii').lower()
                # System imports can also be drivers, e.g. GTK's WINSPOOL.DRV.
                if PureWindowsPath(dll).name != dll or ':' in dll or dll == '..':
                    raise ValueError(f'Unexpected import {dll} in {path}')
                yield dll


def dependencies(prefix, stage, system32, overrides):
    available = {p.name.lower(): p for p in (prefix / 'bin').glob('*.dll')}
    pending = list(stage.glob('*.exe')) + list(stage.rglob('*.dll'))
    seen = set()
    while pending:
        binary = pending.pop()
        for dll in imports(binary):
            if dll in seen or (dll.endswith('.dll') and dll.startswith(('api-ms-win-', 'ext-ms-win-'))):
                continue
            seen.add(dll)
            if dll not in available or dll in ('opengl32.dll', 'glu32.dll'):
                if (system32 / dll).is_file():
                    continue
                raise FileNotFoundError(f'{binary.name} requires {dll}, missing from {prefix / "bin"}')
            source = overrides.get(dll, available[dll])
            target = stage / available[dll].name
            copy(source, target)
            pending.append(target)
    missing = overrides.keys() - seen
    if missing:
        raise ValueError(f'This build does not import {sorted(missing)}')


def gtk(prefix, stage):
    tools = prefix / 'bin'
    for helper in ('gspawn-win64-helper.exe', 'gspawn-win64-helper-console.exe'):
        copy(tools / helper, stage / helper)
    copy(HERE / 'fonts.conf', stage / 'etc/fonts/fonts.conf')
    copy(HERE / 'settings.ini', stage / 'etc/gtk-3.0/settings.ini')

    # Compile only GTK's settings, even when the build machine has other GNOME apps.
    schemas = Path('share/glib-2.0/schemas')
    scratch = stage.parent / 'schemas'
    for source in (prefix / schemas).glob('org.gtk.Settings.*.gschema.xml'):
        copy(source, scratch / source.name)
    subprocess.run([tools / 'glib-compile-schemas.exe', '--strict', scratch], check=True)
    copy(scratch / 'gschemas.compiled', stage / schemas / 'gschemas.compiled')

    # Windows GdkPixbuf resolves relative cache entries from the DLL's prefix.
    cache = []
    for kind in ('png', 'svg'):
        loader = next((prefix / PIXBUF / 'loaders').glob(f'*pixbufloader[-_]{kind}.dll'), None)
        if loader is None:
            raise FileNotFoundError(f'Missing {kind} loader under {prefix / PIXBUF}')
        relative = loader.relative_to(prefix)
        copy(loader, stage / relative)
        entry = subprocess.check_output([tools / 'gdk-pixbuf-query-loaders.exe', loader], encoding='utf-8')
        match = re.search(r'^"[^"]+\.dll"$', entry, re.MULTILINE)
        if not match:
            raise RuntimeError(f'Could not query {loader}')
        cache.append(f'"{relative.as_posix()}"' + entry[match.end():].rstrip() + '\n\n')
    (stage / PIXBUF / 'loaders.cache').write_text(''.join(cache), encoding='utf-8', newline='\n')

    # GTK 3 embeds the Adwaita CSS. Keep the icon indexes and the control icons.
    for theme in ('Adwaita', 'hicolor'):
        index = Path('share/icons') / theme / 'index.theme'
        copy(prefix / index, stage / index)
    for folder in ('symbolic/actions', 'symbolic/status', 'symbolic/ui', 'scalable/status'):
        directory = Path('share/icons/Adwaita') / folder
        for icon in (prefix / directory).glob('*.svg'):
            copy(icon, stage / directory / icon.name)
    for domain in ('gtk30', 'gtk30-properties', 'glib20', 'gdk-pixbuf'):
        catalog = Path(f'share/locale/zh_CN/LC_MESSAGES/{domain}.mo')
        if (prefix / catalog).is_file():
            copy(prefix / catalog, stage / catalog)


def occt(prefix, stage):
    destination = Path('share/opencascade/resources')
    resources = prefix / destination
    if not resources.is_dir():
        resources = next((prefix / 'share').glob('opencascade-*/resources'), resources)
    for name in ('XSTEPResource', 'XSMessage', 'SHMessage', 'StdResource', 'UnitsAPI'):
        shutil.copytree(resources / name, stage / destination / name)


def notices(prefix, stage, overrides):
    for name in ('copyright', 'SW-NOTICES.txt'):
        copy(ROOT / 'packaging' / name, stage / name)
    licenses = Path('share/licenses')
    sources = ['MSYS2 UCRT64 packages', 'https://packages.msys2.org/packages/',
               'Source packages: https://mirror.msys2.org/mingw/sources/', '']
    for library in overrides.values():
        with library.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        sources.extend([f'{library.name} is a local build replacing the MSYS2 binary.',
                        'Build configuration: packaging/cad-runtime/CMakeLists.txt in the Qinglan 3D source.',
                        f'SHA-256: {digest}', ''])
    manifest = stage / 'MSYS2.txt'
    db = prefix.parent / 'var/lib/pacman/local'
    records = sorted(db.glob('mingw-w64-ucrt-x86_64-*/files'))
    if not records:
        # A standalone prefix lacks pacman's file-to-package mapping.
        shutil.copytree(prefix / licenses, stage / licenses)
        manifest.write_text('\n'.join(sources) + 'Package database unavailable. See share/licenses.\n',
                            encoding='utf-8')
        return
    used = {'ucrt64/include/glm/glm.hpp', 'ucrt64/include/pugixml.hpp'}
    for file in stage.rglob('*'):
        if not file.is_file():
            continue
        relative = file.relative_to(stage).as_posix()
        used.add('ucrt64/' + ('bin/' if file.parent == stage else '') + relative.lower())
    for files in records:
        paths = files.read_text(encoding='utf-8').splitlines()
        if used.isdisjoint(map(str.lower, paths)):
            continue
        desc = files.with_name('desc').read_text(encoding='utf-8')
        fields = {key: value.strip().replace('\n', ', ') for key, value in
                  re.findall(r'%([A-Z]+)%\n([^%]+)', desc)}
        sources.append(f'{fields["NAME"]} {fields["VERSION"]}  {fields.get("LICENSE", "")}')
        for path in paths:
            if path.startswith('ucrt64/share/licenses/') and not path.endswith('/'):
                relative = path.removeprefix('ucrt64/')
                if not (prefix / relative).is_dir():
                    copy(prefix / relative, stage / relative)
    # MSYS2 ships the gcc-libs runtime exception in the compiler package.
    for name in ('COPYING3', 'COPYING.RUNTIME'):
        notice = licenses / 'gcc' / name
        if (prefix / notice).is_file():
            copy(prefix / notice, stage / notice)
    manifest.write_text('\n'.join(sources) + '\n', encoding='utf-8')


def verify(stage, version, system32):
    env = {key: os.environ[key] for key in ('SystemRoot', 'WINDIR', 'TEMP', 'TMP', 'LOCALAPPDATA',
                                             'APPDATA', 'USERPROFILE') if key in os.environ}
    env['PATH'] = str(system32)

    def run(*args):
        return subprocess.check_output([stage / 'qinglan3d.exe', *args], cwd=stage.parent,
                                       env=env, encoding='utf-8', timeout=120).strip()

    if run('--version') != f'qinglan3d {version}':
        raise RuntimeError('The build version differs from the package version')
    sample = json.loads(run('--inspect', '--sample', '--no-cache'))
    if sample['parts'] != 27 or sample['triangles'] <= 0:
        raise RuntimeError(f'Unexpected sample assembly: {sample}')
    print('Verified portable sample:', sample['parts'], 'parts,', sample['triangles'], 'triangles')


def package(prefix, build, out, version, runtime=None):
    system32 = Path(os.environ['SystemRoot']) / 'System32'
    overrides = {name.lower(): runtime / name for name in ('libTKService.dll', 'libtiff-6.dll')} if runtime else {}
    out.mkdir(parents=True, exist_ok=True)
    cache = build / 'CMakeCache.txt'
    preview = cache.is_file() and 'QL_PREVIEW:BOOL=ON' in cache.read_text(encoding='utf-8').splitlines()
    stem = 'qinglan3d-ui-preview-windows-x64' if preview else f'qinglan3d-{version}-windows-x64'
    archive = out / (stem + '.zip')
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp) / stem
        for name in ('qinglan3d.exe', 'qinglan3d-reader.exe', 'assets/qinglan3d.svg',
                     'assets/theme.css', 'assets/QL-32.step', 'assets/QL-32.png'):
            copy(build / name, stage / name)
        if preview:
            copy(ROOT / 'README.md', stage / 'README.md')
            for image in (ROOT / 'docs').glob('*.png'):
                copy(image, stage / 'docs' / image.name)
        gtk(prefix, stage)
        occt(prefix, stage)
        dependencies(prefix, stage, system32, overrides)
        notices(prefix, stage, overrides)
        verify(stage, version, system32)
        product = Path(tmp) / archive.name
        with zipfile.ZipFile(product, 'w', zipfile.ZIP_DEFLATED) as output:
            for path in sorted(stage.rglob('*')):
                if path.is_file():
                    output.write(path, path.relative_to(tmp))
        product.replace(archive)
    with archive.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    archive.with_suffix('.zip.sha256').write_text(f'{digest}  {archive.name}\n', encoding='ascii')
    print(archive, digest)


if __name__ == '__main__':
    cli = ArgumentParser(description=__doc__)
    cli.add_argument('--prefix', type=Path, required=True, help='Path to the MSYS2 ucrt64 directory')
    cli.add_argument('--build', type=Path, default=ROOT / 'build')
    cli.add_argument('--out', type=Path, default=ROOT / 'dist')
    cli.add_argument('--runtime', type=Path, help='Directory with the optional lean OCCT and TIFF DLLs')
    cli.add_argument('--version', help='Expected version, defaults to the CMake project version')
    args = cli.parse_args()
    cmake = (ROOT / 'CMakeLists.txt').read_text(encoding='utf-8')
    version = args.version or re.search(r'project\(qinglan3d VERSION ([0-9.]+)', cmake)[1]
    if not re.fullmatch(r'\d+\.\d+\.\d+', version):
        cli.error('Expected a numeric major.minor.patch version')
    package(args.prefix.resolve(), args.build.resolve(), args.out.resolve(), version, args.runtime)
