#!/usr/bin/env python3
"""A scripted tour of the game's screens at 1920x1080 under Wine (docs/ENGINE_TOUR.md).

    python3 tools/engine_tour.py GAMEDIR [OUTDIR] [--size WxH] [--args "-sdl -hud"]

GAMEDIR holds the player's own 1.14d MPQs and at least two characters in the second slot's place (nothing from it
is committed); build/Game.exe is copied in as Game64.exe. The game runs with `-sdl -seed 1234` on a fresh Xvfb
display (:91, 1920x1080), so the window is fullscreen and Rogue Encampment's layout is the same every run. Every
step's screenshot goes to OUTDIR (default /tmp/engine_tour), with a contact sheet (tour.png). The report lists
the faults in the Wine log and the IblisCrash.txt entries of the run; it fails if the game faulted or exited early.
--size runs it on a display of that size (default 1920x1080) and --args replaces the game's flags (default
`-sdl`; `-seed 1234` is always added). Coordinates are written for 1920x1080 and moved to the size and flags in use:
menus are 800x600 scaled to fit, the game's frame fills the screen (`-hud`: 600 rows at the screen's shape, scaled),
side panels sit at the frame's edges and centre vertically, and the belt and control panel at its bottom centre.
Needs Xvfb, python-xlib and ImageMagick.
"""
import os, re, shutil, subprocess, sys, time
from Xlib import X, XK, display
from Xlib.ext import xtest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ARGS = sys.argv[1:]
SIZE, FLAGS = '1920x1080', '-sdl'
for opt in ('--size', '--args'):
    if opt in ARGS:
        i = ARGS.index(opt)
        if opt == '--size':
            SIZE = ARGS[i + 1]
        else:
            FLAGS = ARGS[i + 1]
        del ARGS[i:i + 2]
GAMEDIR = ARGS[0]
OUT = ARGS[1] if len(ARGS) > 1 else '/tmp/engine_tour'
W, H = map(int, SIZE.split('x'))
# The game's frame: the screen's own size, or with -hud 600 rows at its shape (at least 800 wide), scaled to fill.
# Under SDL the default is the classic zoom, -hud's scaled game, at every size. The HUD layer: -hudlayer; off with
# -nohudlayer (docs/ENGINE_HUD_LAYER.md). The frame below assumes a -res of the screen's shape.
_F = FLAGS.split()
# SDL is the default renderer (since 2026-12-05) unless a 1.14d renderer is named.
_SDL = not any(f in _F for f in ('-nosdl', '-3dfx', '-d3d', '-opengl'))
_HUD = '-hud' in _F or (_SDL and '-hudlayer' not in _F and '-nohudlayer' not in _F)
LAYER = '-nohudlayer' not in _F and '-hudlayer' in _F
if (_HUD or LAYER) and H > 600:
    FW, FH = max(800, (W * 600 // H) & ~1), 600
else:
    _K = max(1, min(W // 800, H // 600)) if _SDL else 1   # Native under SDL: a whole-number scale (0660)
    FW, FH = (W // _K) & ~1, H // _K
FS = W / FW

def menu(x, y):
    """A point of an 800x600 menu given at 1920x1080 (scaled 1.8, 240 px bars), on this screen."""
    mx, my = (x - 240) / 1.8, y / 1.8
    s = min(W / 800, H / 600)
    return round((W - 800 * s) / 2 + mx * s), round((H - 600 * s) / 2 + my * s)

def frame(x, y):
    return round(x * FS), round(y * FS)

def world(x, y):
    """A point given at 1920x1080 as an offset from the screen's centre (the player), in world pixels: the frame's
    own, or with the HUD layer the world layer's (drawn at the screen's size)."""
    if LAYER:
        return round(W / 2 + (x - 960)), round(H / 2 + (y - 540))
    return frame(FW / 2 + (x - 960), FH / 2 + (y - 540))

def right_panel(x, y):
    return frame(FW - (1920 - x), (FH - 600) / 2 + (y - 240))

def left_panel(x, y):
    return frame(x, (FH - 600) / 2 + (y - 240))

def centre(x, y):
    """A point of the screen's middle (the Esc menu), given at 1920x1080."""
    return frame(FW / 2 + (x - 960), (FH - 600) / 2 + (y - 240))

def bottom(x800, y800):
    """A point of the bottom centre (belt, control panel) in 800x600 coordinates."""
    return frame((FW - 800) / 2 + x800, FH - 600 + y800)
DPY = ':91'
os.makedirs(OUT, exist_ok=True)
for f in os.listdir(OUT):
    if f.endswith('.png'):
        os.remove(os.path.join(OUT, f))
shutil.copy(os.environ.get('IBLIS_TOUR_EXE', os.path.join(ROOT, 'build', 'Game.exe')), os.path.join(GAMEDIR, 'Game64.exe'))
crashlog = os.path.join(GAMEDIR, 'IblisCrash.txt')
if os.path.exists(crashlog):
    os.remove(crashlog)

# The Video Options menu's saved resolution would replace the screen's own size: the tour starts without it.
subprocess.run(['wine', 'reg', 'delete', r'HKCU\Software\Blizzard Entertainment\Diablo II', '/v', 'Iblis Resolution', '/f'],
               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
subprocess.run(['wineserver', '-w'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
subprocess.run(['pkill', '-f', 'Xvfb %s ' % DPY])
time.sleep(1)
xvfb = subprocess.Popen(['Xvfb', DPY, '-screen', '0', '%sx24' % SIZE], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(2)
env = dict(os.environ, DISPLAY=DPY, WINEDEBUG='-all,+seh')
log = open(os.path.join(OUT, 'wine.log'), 'w')
game = subprocess.Popen(['wine', 'Game64.exe'] + FLAGS.split() + ['-seed', '1234'], cwd=GAMEDIR, env=env, stdout=log, stderr=subprocess.STDOUT)
d = display.Display(DPY)
shots = []

def alive():
    return game.poll() is None

def wait(s):
    time.sleep(s)

def key(name):
    c = d.keysym_to_keycode(XK.string_to_keysym(name))
    xtest.fake_input(d, X.KeyPress, c); d.sync(); time.sleep(0.08)
    xtest.fake_input(d, X.KeyRelease, c); d.sync(); time.sleep(0.25)

def click(p, y=None):
    x, y = p if y is None else (p, y)
    return _click(x, y)

def _click(x, y):
    xtest.fake_input(d, X.MotionNotify, x=x, y=y); d.sync(); time.sleep(0.3)
    xtest.fake_input(d, X.ButtonPress, 1); d.sync(); time.sleep(0.12)
    xtest.fake_input(d, X.ButtonRelease, 1); d.sync(); time.sleep(0.3)

def move(p, y=None):
    x, y = p if y is None else (p, y)
    return _move(x, y)

def _move(x, y):
    xtest.fake_input(d, X.MotionNotify, x=x, y=y); d.sync(); time.sleep(0.3)

def shot(name):
    if not alive():
        return
    p = os.path.join(OUT, '%02d_%s.png' % (len(shots), name))
    subprocess.run(['import', '-window', 'root', p], env=env)
    shots.append(p)

# (step name, actions). Coordinates are for the fullscreen 1920x1080 window and seed 1234.
tour = [
    ('menu', lambda: wait(40)),
    ('char_select', lambda: (click(menu(960, 553)), wait(6))),
    ('class_screen', lambda: (click(menu(450, 896)), wait(6))),
    ('back_to_select', lambda: (key('Escape'), wait(4))),
    ('town', lambda: (click(menu(1000, 220)), wait(1), click(menu(1482, 998)), wait(30))),
    ('belt_hover', lambda: (move(bottom(436, 577)), wait(1))),
    ('inventory', lambda: (key('i'), wait(1))),
    ('inventory_character', lambda: (key('c'), wait(1))),
    ('character_skilltree', lambda: (key('i'), key('t'), wait(1))),
    ('skilltree_only', lambda: (key('c'), wait(1))),
    ('quests', lambda: (key('t'), key('q'), wait(1))),
    ('party', lambda: (key('q'), key('p'), wait(1))),
    ('help', lambda: (key('p'), key('h'), wait(1))),
    ('automap', lambda: (key('h'), key('Tab'), wait(1))),
    ('automap_inventory', lambda: (key('i'), wait(1))),
    ('message_log', lambda: (key('i'), key('Tab'), key('m'), wait(1))),
    ('skill_select', lambda: (key('m'), key('s'), wait(1))),
    ('stash', lambda: (key('s'), click(world(828, 462)), wait(4))),
    ('stash_item_held', lambda: (click(right_panel(1890, 628)), wait(1), move(left_panel(120, 400)), wait(1))),
    ('stash_item_placed', lambda: (click(left_panel(122, 402)), wait(1), move(world(1300, 900)), wait(1))),
    ('stash_item_back', lambda: (click(left_panel(122, 402)), wait(1), click(right_panel(1890, 628)), wait(1))),
    ('esc_menu', lambda: (key('Escape'), wait(1), key('Escape'), wait(1))),
    ('saved_and_exited', lambda: (click(centre(960, 497)), wait(10))),
]

for name, act in tour:
    if not alive():
        print('game exited before step', name)
        break
    act()
    shot(name)

ok = alive()
subprocess.run(['pkill', '-f', 'Game64.exe'])
time.sleep(2)
xvfb.terminate()
log.close()

faults = [l.strip() for l in open(os.path.join(OUT, 'wine.log'), errors='replace')
          if ('dispatch_exception code=c' in l or 'handle_syscall_fault code=c' in l)]
entries = []
if os.path.exists(crashlog):
    entries = [l.rstrip() for l in open(crashlog, errors='replace') if re.match(r'^\d{4}-', l)]
if shots:
    subprocess.run(['montage'] + shots + ['-tile', '4x', '-geometry', '480x270+3+3', '-title', 'engine tour %s %s' % (SIZE, FLAGS),
                                          os.path.join(OUT, 'tour.png')])
print('%d of %d steps, %s' % (len(shots), len(tour), 'game ran to the end' if ok else 'GAME EXITED EARLY'))
print('faults in the Wine log: %d' % len(faults))
for f in faults[:10]:
    print('  ' + f)
print('IblisCrash.txt entries: %d' % len(entries))
for e in entries[:10]:
    print('  ' + e)
print('screenshots and tour.png in', OUT)
sys.exit(0 if ok and len(shots) == len(tour) and not faults else 1)
