import sys, time
from Xlib import X, display
from Xlib.ext import xtest
d = display.Display()
xtest.fake_input(d, X.MotionNotify, x=int(sys.argv[1]), y=int(sys.argv[2])); d.sync(); time.sleep(0.2)
xtest.fake_input(d, X.ButtonPress, 1); d.sync(); time.sleep(float(sys.argv[3]))
xtest.fake_input(d, X.ButtonRelease, 1); d.sync()
