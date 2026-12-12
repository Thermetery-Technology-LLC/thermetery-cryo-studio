# Drives the real cryostudio window (--plate-demo) on DISPLAY :1: X screenshots of its window
# (xwd -> PNG) at given times, and optional XTest clicks at window-relative points.
# Usage: shot3.py <tag> <frames> <plan> <exe> <design> <outdir> [extra app args]
#   (shot2.py with the binary, the design and the output folder as arguments, and the app's resident
#   memory read from /proc at every event; plan item  r@T  reads the memory only)
#   plan: comma list of  s@T  (screenshot at T s)  or  c@T@X@Y  (click window point X,Y at T s)
import subprocess, sys, time, os, re, tempfile, ctypes
sys.path.insert(0, os.path.dirname(__file__))
from xwd2png import convert
SCR=os.path.dirname(os.path.abspath(__file__))
ENV=dict(os.environ,DISPLAY=':1')
tag=sys.argv[1]; frames=sys.argv[2]; plan=sys.argv[3].split(','); EXE=sys.argv[4]; DESIGN=sys.argv[5]; OUT=sys.argv[6]; extra=sys.argv[7:]
os.makedirs(OUT,exist_ok=True)
def rss():
    try:
        for l in open(f'/proc/{p.pid}/status'):
            if l.startswith('VmRSS:'): return int(l.split()[1])
    except Exception: return -1
    return -1
x11=ctypes.CDLL('libX11.so.6'); xt=ctypes.CDLL('libXtst.so.6')
x11.XOpenDisplay.restype=ctypes.c_void_p; x11.XOpenDisplay.argtypes=[ctypes.c_char_p]
dpy=x11.XOpenDisplay(b':1')
xt.XTestFakeMotionEvent.argtypes=[ctypes.c_void_p,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_ulong]
xt.XTestFakeButtonEvent.argtypes=[ctypes.c_void_p,ctypes.c_uint,ctypes.c_int,ctypes.c_ulong]
x11.XFlush.argtypes=[ctypes.c_void_p]
state=tempfile.mkdtemp(prefix='cryo-state-')
args=[EXE,'--plate-demo',DESIGN,'--frames',frames,'--state-dir',state]+extra
log=open(f'{OUT}/{tag}.log','w'); log.write('command: '+' '.join(args)+'\n'); log.flush()
t0=time.monotonic()
p=subprocess.Popen(args,stdout=log,stderr=subprocess.STDOUT,env=ENV,cwd=state)
events=[]
def winid():
    tree=subprocess.run(['xwininfo','-root','-tree'],capture_output=True,text=True,env=ENV).stdout
    for l in tree.splitlines():
        m=re.search(r'(0x[0-9a-f]+) "[^"]*Cryo Studio": \("Cryo Studio"',l)
        if m: return m.group(1)  # the client window (not mutter's frame)
    return None
def origin(wid):
    info=subprocess.run(['xwininfo','-id',wid],capture_output=True,text=True,env=ENV).stdout
    x=int(re.search(r'Absolute upper-left X:\s+(-?\d+)',info).group(1)); y=int(re.search(r'Absolute upper-left Y:\s+(-?\d+)',info).group(1))
    return x,y
for item in plan:
    parts=item.split('@'); t=float(parts[1])
    while time.monotonic()-t0<t and p.poll() is None: time.sleep(0.01)
    if p.poll() is not None: events.append(f'app exited before {item}'); break
    wid=winid()
    if not wid: events.append(f'no window at {t}'); continue
    if parts[0]=='r':
        events.append(f'memory at {time.monotonic()-t0:.2f} s: VmRSS {rss()} kB'); continue
    if parts[0]=='s':
        xwd=f'{SCR}/{tag}.xwd'
        subprocess.run(['xwd','-silent','-id',wid,'-out',xwd],check=True,env=ENV)
        n=sum(1 for e in events if e.startswith('screenshot')); png=f'{OUT}/{tag}-{n:02d}-at{time.monotonic()-t0:.2f}s.png'; convert(xwd,png)
        events.append(f'screenshot {png} at {time.monotonic()-t0:.2f} s; VmRSS {rss()} kB')
    else:
        ox,oy=origin(wid); X=ox+int(parts[2]); Y=oy+int(parts[3])
        xt.XTestFakeMotionEvent(dpy,-1,X,Y,0); x11.XFlush(dpy); time.sleep(0.15)
        xt.XTestFakeButtonEvent(dpy,1,1,0); x11.XFlush(dpy); time.sleep(0.08)
        xt.XTestFakeButtonEvent(dpy,1,0,0); x11.XFlush(dpy)
        events.append(f'click at window ({parts[2]},{parts[3]}) = root ({X},{Y}) at {time.monotonic()-t0:.2f} s; VmRSS {rss()} kB')
rc=p.wait(); wall=time.monotonic()-t0
log.write('\n'.join(events)+f'\napp exit {rc}, wall {wall:.2f} s (from launch)\n'); log.close()
print(open(f'{OUT}/{tag}.log').read())
