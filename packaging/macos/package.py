"""Build the native Apple Silicon app and a drag-to-Applications disk image."""
from argparse import ArgumentParser
from pathlib import Path
import hashlib
import json
import platform
import plistlib
import re
import shutil
import tempfile

from macho import Bundle, output, run


ROOT = Path(__file__).resolve().parents[2]
NAME = '轻览 3D'
FORMATS = {
    'STEP': 'step stp stepz stpz', 'IGES': 'igs iges', 'Open CASCADE': 'brep brp',
    'FreeCAD': 'fcstd', 'SOLIDWORKS': 'sldprt sldasm',
    '3D mesh': 'stl obj ply 3mf glb gltf dae fbx 3ds off dxf x3d',
}


def write_info(contents, version, minimum):
    info = {
        'CFBundleName': NAME, 'CFBundleDisplayName': NAME,
        'CFBundleIdentifier': 'io.github.austrust.qinglan3d',
        'CFBundleInfoDictionaryVersion': '6.0', 'CFBundlePackageType': 'APPL',
        'CFBundleExecutable': 'qinglan3d', 'CFBundleIconFile': 'qinglan3d.icns',
        'CFBundleShortVersionString': version, 'CFBundleVersion': version,
        'CFBundleDevelopmentRegion': 'zh_CN', 'NSHighResolutionCapable': True,
        'LSMinimumSystemVersion': '.'.join(map(str, minimum)),
        'LSApplicationCategoryType': 'public.app-category.graphics-design',
        'CFBundleDocumentTypes': [
            {'CFBundleTypeName': name, 'CFBundleTypeExtensions': extensions.split(),
             'CFBundleTypeRole': 'Viewer', 'LSHandlerRank': 'Alternate'}
            for name, extensions in FORMATS.items()
        ],
    }
    plist = contents / 'Info.plist'
    plist.write_bytes(plistlib.dumps(info))
    run('plutil', '-lint', plist)


def make_icon(share, temp):
    icons = temp / 'qinglan3d.iconset'
    icons.mkdir()
    svg = share / 'qinglan3d/qinglan3d.svg'
    for size in (16, 32, 128, 256, 512):
        for scale in (1, 2):
            suffix = '@2x' if scale == 2 else ''
            pixels = str(size * scale)
            run('rsvg-convert', '-w', pixels, '-h', pixels, '-o',
                icons / f'icon_{size}x{size}{suffix}.png', svg)
    run('iconutil', '-c', 'icns', '-o', share.parent / 'qinglan3d.icns', icons)


def module_cache(bundle, pattern, query, module, cache):
    # Homebrew provides both .so symlinks and .dylib files for some loaders.
    paths = {p.resolve() for p in bundle.prefix.glob(pattern) if p.suffix in ('.so', '.dylib')}
    if len(paths) != 1:
        raise RuntimeError(f'Expected one Homebrew {module} module, found {paths}')
    source = paths.pop()
    library = bundle.add(source)
    lines = [line for line in output(query, source).splitlines() if line and not line.startswith('#')]
    if len(lines) < 2 or not lines[0].startswith('"/') or not lines[1].startswith(f'"{module}"'):
        raise RuntimeError(f'Unexpected {query} output for {source}: {lines}')
    lines[0] = f'"@executable_path/../Frameworks/{library.name}"'
    # Do not carry the build machine's gettext directory in the IM registry.
    lines[1] = re.sub(r'"/[^"]*/locale"', '""', lines[1])
    cache.parent.mkdir(parents=True, exist_ok=True)
    cache.write_text('\n'.join(lines) + '\n\n', encoding='utf-8')


def resources(bundle, share, temp):
    opt = bundle.prefix / 'opt'
    assets = share / 'qinglan3d'
    assets.mkdir(parents=True)
    for name in ('QL-32.step', 'QL-32.png', 'qinglan3d.svg', 'theme.css'):
        shutil.copyfile(bundle.build / 'assets' / name, assets / name)
    make_icon(share, temp)

    # Keep only the files used by the exchange readers. DRAW, shaders, samples
    # and textures in the OCCT installation are unrelated to our renderer.
    occt = Path('share/opencascade/resources')
    for directory in ('StdResource', 'SHMessage', 'XSMessage', 'XSTEPResource'):
        shutil.copytree(opt / 'opencascade' / occt / directory, share.parent / occt / directory)

    schemas = temp / 'schemas'
    schemas.mkdir()
    for formula in ('gtk+3', 'gsettings-desktop-schemas'):
        source = opt / formula / 'share/glib-2.0/schemas'
        for schema in source.glob('*.xml'):
            shutil.copyfile(schema, schemas / schema.name)
    compiled = share / 'glib-2.0/schemas'
    compiled.mkdir(parents=True)
    run('glib-compile-schemas', '--strict', '--targetdir', compiled, schemas)
    data = (compiled / 'gschemas.compiled').read_bytes()
    if any(name not in data for name in (b'org.gtk.Settings.FileChooser', b'org.gnome.desktop.interface')):
        raise RuntimeError('Missing GTK file chooser or desktop settings schemas')

    # PNG and JPEG are built into Homebrew's GdkPixbuf. GTK's own theme and
    # fallback icons are GResources. Only SVG and the Quartz IM need modules.
    module_cache(bundle, 'opt/librsvg/lib/gdk-pixbuf-*/*/loaders/*svg*',
                 'gdk-pixbuf-query-loaders', 'svg', share / 'gdk-pixbuf-2.0/loaders.cache')
    module_cache(bundle, 'opt/gtk+3/lib/gtk-3.0/*/immodules/im-quartz.*',
                 'gtk-query-immodules-3.0', 'quartz', share / 'gtk-3.0/immodules.cache')
    icons = share / 'icons/hicolor'
    (icons / 'scalable/apps').mkdir(parents=True)
    shutil.copyfile(opt / 'hicolor-icon-theme/share/icons/hicolor/index.theme', icons / 'index.theme')
    shutil.copyfile(assets / 'qinglan3d.svg', icons / 'scalable/apps/qinglan3d.svg')
    fonts = share.parent / 'etc/fonts'
    fonts.mkdir(parents=True)
    (fonts / 'fonts.conf').write_text('''<?xml version="1.0"?>
<fontconfig>
  <dir>/System/Library/Fonts</dir>
  <dir>/Library/Fonts</dir>
  <dir>~/Library/Fonts</dir>
  <cachedir prefix="xdg">fontconfig</cachedir>
</fontconfig>
''', encoding='utf-8')


def notices(bundle, dest):
    dest.mkdir()
    for name in ('copyright', 'SW-NOTICES.txt'):
        shutil.copyfile(ROOT / 'packaging' / name, dest / name)
    cellar = Path(output('brew', '--cellar')).resolve()
    kegs = {(bundle.prefix / 'opt' / name).resolve(strict=True)
            for name in ('glm', 'hicolor-icon-theme', 'gsettings-desktop-schemas')}
    for source, target in bundle.copied.items():
        if target.parent == bundle.frameworks:
            name, version, *_ = source.relative_to(cellar).parts
            kegs.add(cellar / name / version)
    packages = sorted({keg.parent.name for keg in kegs})
    metadata = json.loads(output('brew', 'info', '--json=v2', '--formula', *packages))['formulae']
    formulas = {item['name']: item for item in metadata}
    lines = ['Shared libraries, headers and data from Homebrew',
             'The bundled dynamic libraries have local install names and ad hoc signatures.',
             'See the accompanying notices and upstream source links for license terms.', '']
    for keg in sorted(kegs):
        name = keg.parent.name
        item = formulas[name]
        lines += [f"{name} {keg.name}   {item['license']}", item['homepage'],
                  f'https://formulae.brew.sh/formula/{name}']
        if keg.name.split('_')[0] == item['versions']['stable']:
            lines.append(item['urls']['stable']['url'])
        lines.append('')
        for folder in (keg, keg / 'share/doc' / name, keg / 'share/licenses' / name):
            if folder.is_dir():
                for path in folder.iterdir():
                    if path.is_file() and re.search('licen[cs]e|copying|copyright|notice|exception|lgpl', path.name, re.I):
                        target = dest / name / path.relative_to(keg)
                        target.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(path, target)
    (dest / 'THIRD-PARTY.txt').write_text('\n'.join(lines), encoding='utf-8')
    print(f'Collected notices for {len(kegs)} Homebrew packages')


def package(build, dest):
    version = re.search(r'project\(qinglan3d VERSION ([0-9.]+)', (ROOT / 'CMakeLists.txt').read_text())[1]
    if output(build / 'qinglan3d', '--version') != f'qinglan3d {version}':
        raise RuntimeError('Rebuild the project before packaging')
    dest.mkdir(parents=True, exist_ok=True)
    app = dest / f'{NAME}.app'
    dmg = dest / f'qinglan3d-{version}-macos-arm64.dmg'
    checksum = dmg.with_suffix('.dmg.sha256')
    if any(path.exists() or path.is_symlink() for path in (app, dmg, checksum)):
        raise FileExistsError('Choose an unused --dest for this build')
    with tempfile.TemporaryDirectory(prefix='ql-mac-', dir=dest) as tmp:
        temp = Path(tmp)
        image = temp / 'image'
        staging = image / app.name
        contents = staging / 'Contents'
        bundle = Bundle(contents, build, Path(output('brew', '--prefix')))
        for program in ('qinglan3d', 'qinglan3d-reader'):
            bundle.add(build / program, executable=True)
        resources(bundle, contents / 'Resources/share', temp)
        notices(bundle, contents / 'Resources/Licenses')
        write_info(contents, version, bundle.minimum)
        bundle.verify()
        print(f'Verified {len(bundle.copied)} arm64 images, minimum macOS {bundle.minimum}')
        # Sign nested code before sealing the app. No certificate or keychain.
        for path in sorted(bundle.frameworks.iterdir()) + [bundle.binaries / 'qinglan3d-reader', staging]:
            run('codesign', '--force', '--sign', '-', '--timestamp=none', path)
        run('codesign', '--verify', '--deep', '--strict', staging)
        (image / 'Applications').symlink_to('/Applications', target_is_directory=True)
        run('hdiutil', 'create', '-fs', 'HFS+', '-format', 'UDZO', '-volname', NAME,
            '-srcfolder', image, temp / dmg.name)
        run('hdiutil', 'verify', temp / dmg.name)
        staging.rename(app)
        (temp / dmg.name).rename(dmg)
    digest = hashlib.sha256()
    with dmg.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(chunk)
    checksum.write_text(f'{digest.hexdigest()}  {dmg.name}\n', encoding='utf-8')
    print(app, dmg, sep='\n')


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--build', type=Path, default=ROOT / 'build')
    parser.add_argument('--dest', type=Path, default=ROOT / 'dist')
    args = parser.parse_args()
    if (platform.system(), platform.machine()) != ('Darwin', 'arm64'):
        parser.error('Package this build on an Apple Silicon Mac')
    package(args.build.resolve(), args.dest.resolve())
