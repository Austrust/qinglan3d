"""Drive an isolated X11 window and save full-window evidence for visual review."""
from argparse import ArgumentParser
from pathlib import Path
import os
import signal
import subprocess
import tempfile
import time

import gi
gi.require_version('Gdk', '3.0')
gi.require_version('GdkX11', '3.0')
from gi.repository import Gdk, GdkX11


def x(*args):
    return subprocess.check_output(['xdotool', *map(str, args)], text=True, timeout=5).strip()


def drop_file(wid, path):
    """Send a real text/uri-list drag from another GTK window under Xvfb."""
    gi.require_version('Gtk', '3.0')
    from gi.repository import Gtk
    source = Gtk.Window()
    source.move(0, 0)
    source.set_default_size(110, 60)
    source.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, [], Gdk.DragAction.COPY)
    source.drag_source_add_uri_targets()
    source.connect('drag-data-get', lambda w, c, data, info, t: data.set_uris([path.as_uri()]))
    source.show_all()
    try:
        proc = subprocess.Popen(['xdotool', 'sleep', '.15', 'mousemove', '50', '35', 'mousedown', '1',
                                 'sleep', '.12', 'mousemove', '85', '35', 'sleep', '.14',
                                 'mousemove', '--window', wid, '440', '280', 'sleep', '.12',
                                 'mousemove', '--window', wid, '500', '310', 'sleep', '.18',
                                 'mouseup', '1'])
        deadline = time.monotonic() + 10
        while time.monotonic() < deadline:
            while Gtk.events_pending():
                Gtk.main_iteration_do(False)
            if proc.poll() is not None and path.name in x('getwindowname', wid):
                assert proc.returncode == 0
                break
            time.sleep(.01)
        else:
            raise TimeoutError('Drag did not open the selected model')
    finally:
        source.destroy()
        x('windowfocus', '--sync', wid)


def demo(exe, output, source, commands, size):
    output.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(prefix='qinglan-gui-') as cfg:
        env = dict(os.environ, XDG_CONFIG_HOME=cfg, GSETTINGS_BACKEND='memory', GTK_USE_PORTAL='0')
        opts = [] if source == '-' else [source]
        app = subprocess.Popen([exe, '--trace', '--software', *opts], env=env)
        try:
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if app.poll() is not None:
                    raise RuntimeError('app exited early')
                try:
                    wins = x('search', '--onlyvisible', '--pid', app.pid).splitlines()
                    wid = wins[0]
                    if wid:
                        break
                except (IndexError, subprocess.CalledProcessError):
                    pass
                time.sleep(.1)
            else:
                raise TimeoutError('No visible window')
            x('windowfocus', '--sync', wid)
            if size:
                x('windowsize', wid, *size.split('x'))
                x('windowmove', wid, '0', '0')
            win = GdkX11.X11Window.foreign_new_for_display(Gdk.Display.get_default(), int(wid))
            time.sleep(1.1)
            for op in commands:
                if op.startswith('@'):
                    geom = dict(v.split('=', 1) for v in x('getwindowgeometry', '--shell', wid).splitlines())
                    w, h = int(geom['WIDTH']), int(geom['HEIGHT'])
                    image = Gdk.pixbuf_get_from_window(win, 0, 0, w, h)
                    assert image is not None
                    image.savev(str(output / (op[1:] + '.png')), 'png', [], [])
                    print(op, x('getwindowname', wid), w, h, flush=True)
                elif op.startswith('wait='):
                    time.sleep(float(op[5:]))
                elif op.startswith('drag='):
                    a,b,c,d = op[5:].split(',')
                    x('mousemove', '--window', wid, a,b, 'mousedown', 1, 'mousemove', '--window', wid, c,d,
                      'sleep', '.1', 'mouseup', 1)
                elif op.startswith('press='):
                    x('mousemove', '--window', wid, *op[6:].split(','), 'mousedown', 1)
                elif op == 'release':
                    x('mouseup', 1)
                elif op.startswith('drop='):
                    drop_file(wid, Path(op[5:]).resolve(strict=True))
                elif op.startswith('hover='):
                    x('mousemove', '--window', wid, *op[6:].split(','))
                elif op.startswith('clipboard='):
                    gi.require_version('Gtk', '3.0')
                    from gi.repository import Gtk
                    content = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD).wait_for_text()
                    assert content == op[10:], (content, op[10:])
                    print('Clipboard OK', content, flush=True)
                elif op.startswith('click='):
                    x('mousemove','--window',wid,*op[6:].split(','),'click','1')
                elif op.startswith('type='):
                    x('type', '--delay', 20, op[5:])
                elif op == 'focus-dialog':
                    wins = x('search', '--onlyvisible', '--pid', app.pid).splitlines()
                    other = [w for w in wins if w != wid and x('getwindowname', w)]
                    assert other, 'Dialog not found'
                    x('windowfocus', '--sync', other[-1])
                elif op == 'focus-app':
                    x('windowfocus', '--sync', wid)
                elif op.startswith('wheel='):
                    x('click',op[6:])
                else:
                    x('key','--clearmodifiers',op)
                if app.poll() is not None:
                    raise RuntimeError(f'app crashed at {op}')
                time.sleep(.26)
            x('key','--clearmodifiers','ctrl+q')
            assert app.wait(timeout=5) == 0
        finally:
            if app.poll() is None:
                app.send_signal(signal.SIGTERM)
                app.wait(timeout=3)


if __name__ == '__main__':
    cli = ArgumentParser()
    cli.add_argument('--size')
    cli.add_argument('--exe', default='build/qinglan3d')
    cli.add_argument('--out', type=Path, default=Path('results'))
    cli.add_argument('model')
    cli.add_argument('commands', nargs='+')
    args = cli.parse_args()
    demo(args.exe, args.out, args.model, args.commands, args.size)
