"""Smoke-test the signed app away from its build tree and Homebrew environment."""
from argparse import ArgumentParser
from pathlib import Path
import json
import os
import re
import signal
import shutil
import struct
import subprocess
import tempfile
import time


def run_viewer(args, work, env):
    # GTK opens modules at runtime that are invisible to otool's static checks.
    with subprocess.Popen(args, cwd=work, env=dict(env, DYLD_PRINT_LIBRARIES='1'),
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as proc:
        try:
            stdout, stderr = proc.communicate(timeout=40)
        except subprocess.TimeoutExpired:
            try:
                report = work / 'sample.txt'
                subprocess.run(['/usr/bin/sample', str(proc.pid), '1', '-file', report], timeout=10)
                if report.exists():
                    print(report.read_text(errors='replace').split('Binary Images:')[0][:6000])
            finally:
                proc.kill()
                _, log = proc.communicate()
                print('\n'.join(line for line in log.splitlines() if not line.startswith('dyld['))[-4000:])
            raise
        result = subprocess.CompletedProcess(args, proc.returncode, stdout, stderr)
    for line in result.stderr.splitlines():
        if line.startswith('dyld[') and ('/opt/homebrew/' in line or '/usr/local/' in line):
            raise RuntimeError(f'Loaded a library outside the app: {line}')
        if not line.startswith('dyld[') or result.returncode:
            print(line)
    result.check_returncode()
    return result


def inspect(dmg, work, env):
    mount = work / '只读 磁盘'
    mount.mkdir()
    subprocess.run(['hdiutil', 'attach', '-readonly', '-nobrowse', '-mountpoint', mount, dmg],
                   check=True, timeout=90)
    try:
        app, = mount.glob('*.app')
        subprocess.run(['codesign', '--verify', '--deep', '--strict', app], check=True)
        exe = app / 'Contents/MacOS/qinglan3d'
        result = run_viewer([exe, '--no-cache', '--inspect', '--sample'], work, env)
        print(result.stdout)
        model = json.loads(result.stdout)
        if (model['format'] != 'STEP' or model['parts'] != 27 or model['meshes'] != 13
                or model['size'] != [164, 116, 112] or not model['triangles'] or model['cached']):
            raise RuntimeError('Unexpected QL-32 sample geometry')
    finally:
        subprocess.run(['hdiutil', 'detach', mount], check=True, timeout=60)


def wait_frame(process, log, count):
    deadline = time.monotonic() + 40
    while process.poll() is None and time.monotonic() < deadline:
        report = log.read_text(errors='replace') if log.exists() else ''
        if 'load_error=' in report:
            raise RuntimeError(f'Viewer could not load model {count}')
        if report.count('first_frame_ms=') >= count:
            return
        time.sleep(0.2)
    if process.poll() is None and count > 1:
        report = log.with_suffix('.sample')
        subprocess.run(['/usr/bin/sample', str(process.pid), '1', '-file', report], timeout=10)
        if report.exists():
            print(report.read_text(errors='replace').split('Binary Images:')[0][:6400])
    raise RuntimeError(f'No first frame for model {count} in the test window (exit={process.poll()})')


def gui(app, snapshot, work, env):
    exe = app / 'Contents/MacOS/qinglan3d'
    launch = [exe, '--no-cache', '--sample', '--trace']
    result = run_viewer([*launch, '--snapshot', snapshot], work, env)
    with snapshot.open('rb') as stream:
        header = stream.read(24)
    if (len(header) != 24 or not header.startswith(b'\x89PNG\r\n\x1a\n') or header[12:16] != b'IHDR'
            or min(struct.unpack('>II', header[16:])) < 128 or snapshot.stat().st_size < 1024
            or 'first_frame_ms=' not in result.stderr or 'gl_version=' not in result.stderr):
        raise RuntimeError('Invalid viewport snapshot or missing render trace')

    # LaunchServices should dispatch the open-document event to the same
    # running window. No accessibility permission or simulated input needed.
    model = work / '轴承座 中文.step'
    shutil.copyfile(app / 'Contents/Resources/share/qinglan3d/QL-32.step', model)
    inspect_model = run_viewer([exe, '--no-cache', '--inspect', model], work, env)
    if json.loads(inspect_model.stdout)['parts'] != 27:
        raise RuntimeError('Unexpected model at the Unicode path')
    try:
        check_reopen(launch, app, model, work, env)
    finally:
        check_launch(exe, app, model, work, env)


def check_reopen(launch, app, model, work, env):
    log = work / 'window.log'
    with log.open('wb') as trace, subprocess.Popen(launch, cwd=work, env=env, stderr=trace) as process:
        try:
            wait_frame(process, log, 1)
            for index in range(3):
                target = model if not index else work / f'第二组 装配 {index}.step'
                if index:
                    shutil.copyfile(model, target)
                before = target.stat()
                subprocess.run(['/usr/bin/open', '-a', app, target], check=True, timeout=15)
                try:
                    wait_frame(process, log, index + 2)
                finally:
                    after = target.stat()
                    print('Finder open', index + 1, 'mtime changed:', before.st_mtime_ns != after.st_mtime_ns,
                          'ctime changed:', before.st_ctime_ns != after.st_ctime_ns)
                if log.read_text(errors='replace').count('open_document=running') < index + 1:
                    raise RuntimeError('Missing open-document event in the original process')
        finally:
            print(log.read_text(errors='replace'))
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()


def check_launch(exe, app, model, work, env):
    # Also launch via LaunchServices without passing a model on argv. Only
    # AppKit's file event can supply the path on this first launch.
    log = work / 'launch.log'
    log.touch()
    with subprocess.Popen(['/usr/bin/open', '-n', '-W', '--stderr', log,
                           '--env', 'XDG_CONFIG_HOME=' + env['XDG_CONFIG_HOME'], '-a', app, model,
                           '--args', '--trace', '--no-cache'], cwd=work, env=env) as launcher:
        try:
            wait_frame(launcher, log, 1)
            report = log.read_text(errors='replace')
            if 'open_document=' not in report or 'format=STEP' not in report:
                raise RuntimeError('Missing initial open-document event')
        finally:
            report = log.read_text(errors='replace')
            print(report)
            # The launcher is a separate process. Stop only the viewer which
            # reported its PID in this run's private trace.
            match = re.search(r'^viewer_pid=(\d+)$', report, re.M)
            if match and launcher.poll() is None:
                pid = int(match[1])
                command = subprocess.run(['/bin/ps', '-p', str(pid), '-o', 'command='],
                                         capture_output=True, text=True, timeout=5)
                if command.stdout.strip().startswith(str(exe) + ' '):
                    os.kill(pid, signal.SIGTERM)
            if launcher.poll() is None:
                launcher.terminate()


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--dmg', type=Path, help='Inspect the sample in a read-only disk image')
    mode.add_argument('--app', type=Path, help='Check rendering and file opening in a desktop session')
    parser.add_argument('--snapshot', type=Path, default=Path('build/示例 视图.png'))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='ql-smoke-') as tmp:
        work = Path(tmp).resolve()
        env = {key: os.environ[key] for key in ('HOME', 'LOGNAME', 'USER', 'TMPDIR', '__CF_USER_TEXT_ENCODING')
               if key in os.environ}
        env.update(PATH='/usr/bin:/bin:/usr/sbin:/sbin', LANG='en_US.UTF-8', XDG_CONFIG_HOME=str(work / 'config'),
                   XDG_CACHE_HOME=str(work / 'cache'), XDG_DATA_HOME=str(work / 'data'))
        if args.dmg:
            inspect(args.dmg.resolve(strict=True), work, env)
        else:
            gui(args.app.resolve(strict=True), args.snapshot.resolve(), work, env)
