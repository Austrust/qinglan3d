"""Package a Fedora RPM, Ubuntu DEB or standalone UI preview and its source archive."""
from argparse import ArgumentParser
from pathlib import Path
import gzip
import hashlib
import os
import platform
import re
import shutil
import subprocess
import tarfile
import tempfile

root = Path(__file__).resolve().parents[1]
deps = ('libc6 (>= 2.38), libgcc-s1, libstdc++6 (>= 13.1), libgtk-3-0t64, '
        'libglib2.0-0t64, libepoxy0, libcairo2, libgdk-pixbuf-2.0-0, libpango-1.0-0, '
        'libpangocairo-1.0-0, librsvg2-2, librsvg2-common, libglu1-mesa, libgl1, '
        'libocct-data-exchange-7.6t64, libocct-foundation-7.6t64, libocct-ocaf-7.6t64, '
        'libocct-modeling-data-7.6t64, libocct-modeling-algorithms-7.6t64, '
        'libocct-visualization-7.6t64, libassimp5, libarchive13t64, libtbb12, '
        'libpugixml1v5, zlib1g, shared-mime-info')


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def build_deb(build, package, version):
    os_info = platform.freedesktop_os_release()
    if platform.machine() != 'x86_64' or os_info['ID'] != 'ubuntu' or os_info['VERSION_ID'] != '24.04':
        raise RuntimeError('Build this Ubuntu 24.04 package on an amd64 Noble system')
    if subprocess.check_output([build / 'qinglan3d', '--version'], text=True).strip() != 'qinglan3d ' + version:
        raise RuntimeError('Rebuild the project before packaging')
    run('desktop-file-validate', root / 'packaging/qinglan3d.desktop')
    with tempfile.TemporaryDirectory(prefix='ql-deb-', dir=build) as tmp:
        stage = Path(tmp)
        run('cmake', '--install', build, '--prefix', '/usr', '--strip', env=dict(os.environ, DESTDIR=tmp))
        for path in (stage / 'usr/bin').iterdir():
            dynamic = subprocess.check_output(['readelf', '-d', path], text=True)
            if 'RUNPATH' in dynamic or 'RPATH' in dynamic:
                raise RuntimeError('Build with -DCMAKE_SKIP_RPATH=YES')
            if 'not found' in subprocess.check_output(['ldd', path], text=True):
                raise RuntimeError(f'Missing runtime dependency for {path.name}')
        files = [f for f in stage.rglob('*') if f.is_file()]
        size = sum((p.stat().st_size + 1023) // 1024 for p in files)
        control = stage / 'DEBIAN'
        control.mkdir()
        (control / 'control').write_text(f'''Package: qinglan3d
Version: {version}
Section: graphics
Priority: optional
Architecture: amd64
Maintainer: Qinglan 3D <qinglan3d@localhost.invalid>
Homepage: https://github.com/Austrust/qinglan3d
Installed-Size: {size}
Depends: {deps}
Recommends: fonts-noto-cjk | fonts-wqy-zenhei | fonts-droid-fallback, libgl1-mesa-dri, desktop-file-utils
Description: Offline CAD and mesh viewer with a Chinese user interface
 Preview STEP, STL, saved SOLIDWORKS display meshes and assemblies.
 Includes sections, measurements, exploded views and mesh splitting.
''', encoding='utf-8')
        for p in [stage, *stage.rglob('*')]:
            p.chmod(0o755 if p.is_dir() or p.parent == stage / 'usr/bin' else 0o644)
        run('dpkg-deb', '--build', '--root-owner-group', '-Zxz', '-z6', stage, package)


def build_preview(build, dest):
    os_info = platform.freedesktop_os_release()
    target = (os_info['ID'], os_info['VERSION_ID'])
    if platform.machine() != 'x86_64' or target not in (('ubuntu', '24.04'), ('fedora', '45')):
        raise RuntimeError('Build previews on Ubuntu 24.04 or Fedora 45 x86-64')
    stem = f'qinglan3d-ui-preview-{target[0]}-{target[1]}-x86_64'
    package = dest / (stem + '.tar.gz')
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        run('cmake', '--install', build, '--prefix', '/usr', '--strip', env=dict(os.environ, DESTDIR=tmp))
        stage = Path(tmp)
        launcher = stage / 'qinglan3d'
        shutil.copyfile(root / 'packaging/run-local.sh', launcher)
        launcher.chmod(0o755)
        run(launcher, '--no-cache', '--inspect', '--sample')
        # Unpack without any desktop file or MIME association that would launch the installed version.
        with tarfile.open(stage / package.name, 'w:gz') as out:
            for path in ('qinglan3d', 'usr/bin', 'usr/share/qinglan3d'):
                out.add(stage / path, f'{stem}/{path}')
            for path in (stage / 'usr/share/doc/qinglan3d').iterdir():
                out.add(path, f'{stem}/{path.name}')
        (stage / package.name).replace(package)
    return package


def build_rpm(tar, version, jobs):
    os_info = platform.freedesktop_os_release()
    if platform.machine() != 'x86_64' or os_info['ID'] != 'fedora' or os_info['VERSION_ID'] != '45':
        raise RuntimeError('Build this RPM on an x86_64 Fedora 45 system')
    with tempfile.TemporaryDirectory(prefix='ql-rpm-') as tmp:
        top = Path(tmp)
        (top / 'SOURCES').mkdir()
        shutil.copyfile(tar, top / 'SOURCES' / tar.name)
        run('rpmbuild', '-bb', '--define', f'_topdir {top}', '--define', f'_smp_build_ncpus {jobs}',
            '--define', '_buildhost builder', root / 'packaging/qinglan3d.spec')
        packages = list((top / 'RPMS/x86_64').glob(f'qinglan3d-{version}-*.fc45.x86_64.rpm'))
        if len(packages) != 1:
            raise RuntimeError('Expected one Fedora 45 x86_64 application package')
        rpm = packages[0]
        run('rpm', '-K', '--nosignature', rpm)
        return Path(shutil.copy(rpm, tar.parent / rpm.name))


def source(tar, version):
    files = ['.gitignore', 'CMakeLists.txt', 'README.md', 'assets/qinglan3d.svg', 'assets/theme.css',
             'assets/QL-32.step', 'assets/QL-32.png', 'packaging/SW-NOTICES.txt', 'packaging/copyright',
             'packaging/qinglan3d.desktop', 'packaging/qinglan3d.xml', 'packaging/package.py',
             'packaging/run-local.sh', 'packaging/qinglan3d.spec', 'docs/viewer.png',
             'docs/measure.png', 'docs/section.png', 'docs/exploded.png', 'docs/xyz.png', 'docs/face-gap.png',
             'docs/diameter.png', 'packaging/cad-runtime/CMakeLists.txt']
    for pattern in ['src/**/*.hpp', 'src/**/*.cpp', 'src/**/*.mm', 'tests/**/*.cpp', 'tests/**/*.py',
                    'packaging/macos/*', 'packaging/windows/*', '.github/workflows/*.yml']:
        files.extend(p.relative_to(root).as_posix() for p in sorted(root.glob(pattern))
                     if p.is_file() and not p.name.startswith('.'))
    epoch = int(os.environ.get('SOURCE_DATE_EPOCH', (root / 'CMakeLists.txt').stat().st_mtime))
    with gzip.GzipFile(tar, 'wb', mtime=epoch) as archive, tarfile.open(fileobj=archive, mode='w') as out:
        for file in files:
            path = root / file
            if not path.is_file() or path.is_symlink():
                raise RuntimeError(f'Invalid release input {file}')
            info = out.gettarinfo(path, f'qinglan3d-{version}/{file}')
            info.uid = info.gid = 0
            info.mtime = epoch
            info.uname = info.gname = 'root'
            info.mode = 0o644
            with path.open('rb') as stream:
                out.addfile(info, stream)


if __name__ == '__main__':
    cli = ArgumentParser()
    cli.add_argument('--build', type=Path, default=root / 'build')
    cli.add_argument('--dest', type=Path, default=root / 'dist')
    cli.add_argument('--format', choices=['deb', 'rpm', 'source', 'preview'],
                     default='rpm' if platform.freedesktop_os_release()['ID'] == 'fedora' else 'deb')
    cli.add_argument('-j', '--jobs', type=int, default=4, help='Parallel build jobs for rpmbuild')
    args = cli.parse_args()
    if args.jobs < 1:
        cli.error('jobs must be positive')
    build, dest = args.build.resolve(), args.dest.resolve()
    dest.mkdir(exist_ok=True, parents=True)
    version = re.search(r'project\(qinglan3d VERSION ([0-9.]+)', (root / 'CMakeLists.txt').read_text())[1]
    if args.format in ('preview', 'deb'):
        preview = 'QL_PREVIEW:BOOL=ON' in (build / 'CMakeCache.txt').read_text().splitlines()
        if preview != (args.format == 'preview'):
            cli.error('Use -DQL_PREVIEW=ON for --format preview and OFF for --format deb')
        if preview:
            version = 'ui-preview'
    tar = dest / f'qinglan3d-{version}-source.tar.gz'
    source(tar, version)
    products = [tar]
    if args.format == 'rpm':
        products.append(build_rpm(tar, version, args.jobs))
    elif args.format == 'preview':
        products.append(build_preview(build, dest))
    elif args.format == 'deb':
        deb = dest / f'qinglan3d_{version}_amd64.deb'
        build_deb(build, deb, version)
        products.append(deb)
    (dest / 'SHA256SUMS').write_text(''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n'
                                            for p in products))
