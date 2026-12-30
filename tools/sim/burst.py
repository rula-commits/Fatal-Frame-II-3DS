# walk forward and grab the top screen as fast as possible; report half-and-half pictures
import time, numpy as np
from Xlib import X, XK, display
from Xlib.ext import xtest
d = display.Display(); root = d.screen().root
up = d.keysym_to_keycode(XK.string_to_keysym('Up'))
def grab():
    im = root.get_image(352, 193, 320, 240, X.ZPixmap, 0xffffffff)
    return np.frombuffer(im.data, np.uint8).reshape(240, 320, 4)[:, :, :3].astype(np.int16)
xtest.fake_input(d, X.KeyPress, up); d.sync(); time.sleep(0.8)
frames = []
t0 = time.time()
while time.time() - t0 < 4:
    f = grab()
    if not frames or np.abs(f - frames[-1]).mean() > 0.3:
        frames.append(f)
    time.sleep(0.01)
xtest.fake_input(d, X.KeyRelease, up); d.sync()
mixes = 0
for a, b, c in zip(frames, frames[1:], frames[2:]):
    whole = np.abs(a - c).mean()
    if whole > 2 and np.abs(b - (a + c) / 2).mean() < whole * 0.12:
        mixes += 1
np.save('frames.npy', np.stack(frames))
r=sorted(round(float(np.abs(b-(a+c)/2).mean()/max(np.abs(a-c).mean(),1e-3)),2) for a,b,c in zip(frames,frames[1:],frames[2:]))
print('lowest ratios', r[:30])
d1=[round(float(np.abs(a-b).mean()),1) for a,b in zip(frames,frames[1:])]
print('steps', d1[:30])
print('distinct pictures', len(frames), ' half-and-half', mixes)
