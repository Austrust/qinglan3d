"""Time the first completed model frame of fresh processes on a shared display."""
from argparse import ArgumentParser
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess
from tempfile import TemporaryDirectory


def benchmark(exe, models, runs):
    with TemporaryDirectory(prefix='ql-timing-') as directory:
        root = Path(directory)
        env = dict(os.environ, XDG_CONFIG_HOME=str(root / 'profile'), XDG_CACHE_HOME=str(root / 'cache'),
                   GSETTINGS_BACKEND='memory')
        env.pop('QINGLAN3D_NO_CACHE', None)
        for model in models:
            timings = {'refresh': [], 'reopen': []}
            for n in range(runs):
                for action, options in [('refresh', ['--refresh']), ('reopen', [])]:
                    image = root / f'{model.name}-{n}-{action}.png'
                    result = subprocess.run([exe, '--trace', *options, '--snapshot', image, model],
                                            capture_output=True, encoding='utf-8', errors='replace', timeout=120, env=env)
                    match = re.search(r'load_ms=(\S+) first_frame_ms=(\S+) cached=(\d) gpu=(.*)', result.stderr)
                    if result.returncode or not match or not image.is_file() or image.stat().st_size < 100:
                        raise RuntimeError(f'{model.name}: {result.stderr}')
                    load, frame, cached, renderer = match.groups()
                    timings[action].append((float(load), float(frame), int(cached)))
            report = {'file': model.name, 'bytes': model.stat().st_size, 'runs': runs, 'renderer': renderer}
            for name, rows in timings.items():
                loads, frames, hits = zip(*rows)
                report[name] = {'median_load_ms': median(loads), 'median_frame_ms': median(frames),
                                'frame_ms': list(frames), 'hits': sum(hits)}
            print(json.dumps(report, ensure_ascii=False), flush=True)


if __name__ == '__main__':
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('--exe', default='build/qinglan3d')
    parser.add_argument('--runs', type=int, default=5)
    parser.add_argument('models', type=Path, nargs='+')
    args = parser.parse_args()
    if args.runs < 1:
        parser.error('Need at least one run')
    benchmark(args.exe, args.models, args.runs)
