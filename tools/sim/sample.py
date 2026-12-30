# Sampling profiler through the simulator's debugger port.
# usage: sample.py <start_after_seconds> <samples> <out.txt>
import socket, sys, time, random

def cs(d): return '%02x' % (sum(d.encode()) & 255)

class R:
    def __init__(s):
        for i in range(100):
            try:
                s.s = socket.create_connection(('127.0.0.1', 24689), timeout=60); break
            except OSError: time.sleep(0.2)
        s.buf = b''
    def send(s, d): s.s.sendall(('$%s#%s' % (d, cs(d))).encode())
    def recv(s):
        while True:
            i = s.buf.find(b'$')
            if i >= 0:
                j = s.buf.find(b'#', i)
                if j >= 0 and len(s.buf) >= j + 3:
                    d = s.buf[i + 1:j]; s.buf = s.buf[j + 3:]
                    s.s.sendall(b'+')
                    return d.decode('latin-1')
            x = s.s.recv(65536)
            if not x: raise EOFError
            s.buf += x
    def cmd(s, d): s.send(d); return s.recv()

r = R()
r.cmd('?')
def regs():
    g = r.cmd('g')
    return [int.from_bytes(bytes.fromhex(g[i*8:i*8+8]), 'little') for i in range(16)]
def mem(a, n):
    m = r.cmd('m%x,%x' % (a, n))
    return bytes.fromhex(m) if len(m) == 2 * n else b''

start, samples, out = float(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
r.send('c')
time.sleep(start)
f = open(out, 'w')
for k in range(samples):
    time.sleep(0.25 + random.random() * 0.2)
    for attempt in range(6):
        r.s.sendall(b'\x03')
        r.s.settimeout(5)
        try:
            r.recv()                        # stop reply
            break
        except OSError:
            print('no stop reply, sample', k, 'attempt', attempt, flush=True)
    else:
        break
    r.s.settimeout(30)
    th = []
    q = r.cmd('qfThreadInfo')
    while q.startswith('m'):
        th += q[1:].split(','); q = r.cmd('qsThreadInfo')
    r.cmd('Hg%s' % th[0])
    g = regs()
    sp, lr, pc = g[13], g[14], g[15]
    stack = mem(sp, 6144) or mem(sp, 2048) or mem(sp, 512)
    f.write(' '.join('%x' % v for v in g) + ' ' + stack.hex() + '\n')
    r.send('c')
f.close()
