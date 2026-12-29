import sys, time
from Xlib import X, XK, display
from Xlib.ext import xtest
d = display.Display()
def code(name):
    return d.keysym_to_keycode(XK.string_to_keysym(name))
def click():
    xtest.fake_input(d, X.MotionNotify, x=512, y=300); d.sync(); time.sleep(0.3)
    xtest.fake_input(d, X.ButtonPress, 1); xtest.fake_input(d, X.ButtonRelease, 1); d.sync(); time.sleep(0.3)
def press(names, hold):
    ks = [code(n) for n in names.split('+')]
    for k in ks: xtest.fake_input(d, X.KeyPress, k)
    d.sync(); time.sleep(hold)
    for k in ks: xtest.fake_input(d, X.KeyRelease, k)
    d.sync()
if sys.argv[1] == 'click': click()
else: press(sys.argv[1], float(sys.argv[2]) if len(sys.argv) > 2 else 0.4)
