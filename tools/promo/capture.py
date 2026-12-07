"""Record aer's own rendered frames (AER_SCREENSHOT) while a scripted input (AER_DEBUG_KEYS) runs.

usage: capture.py OUTDIR "KEYS" [--cmd CMD] [--config FILE] [--secs N]
Writes OUTDIR/NNNNN.npy (device-pixel RGB) and OUTDIR/frames.json ([t_ms, file] per new frame,
t measured from the first committed frame) and OUTDIR/keys.txt. The window shows on screen; keep it
visible (Mutter throttles hidden windows). The pointer is not part of the frame: compose.py draws it.
"""
import json, os, subprocess, sys, time, argparse, shutil
import numpy as np

ap = argparse.ArgumentParser()
ap.add_argument("out"); ap.add_argument("keys")
ap.add_argument("--cmd", default=None); ap.add_argument("--config", default=None)
ap.add_argument("--secs", type=float, default=20); ap.add_argument("--aer", default="build/aer-release-gcc/src/app/aer")
ap.add_argument("--home", default=None)
a = ap.parse_args()
shutil.rmtree(a.out, ignore_errors=True); os.makedirs(a.out)
live = os.path.join(a.out, "live.ppm")
env = dict(os.environ, AER_SCREENSHOT=live, AER_DEBUG_KEYS=a.keys)
cfgdir = os.path.join(a.out, "xdg"); os.makedirs(os.path.join(cfgdir, "aer"))
if a.config: shutil.copy(a.config, os.path.join(cfgdir, "aer", "aer.conf"))
env["XDG_CONFIG_HOME"] = cfgdir
if a.home: env["HOME"] = a.home
argv = [os.path.abspath(a.aer)] + (["-e", "sh", "-c", a.cmd] if a.cmd else [])
proc = subprocess.Popen(argv, env=env, cwd=a.home or None)
frames, last, t0, n = [], None, None, 0
end = time.monotonic() + a.secs
while time.monotonic() < end and proc.poll() is None:
    try:
        st = os.stat(live)
    except FileNotFoundError:
        time.sleep(0.001); continue
    key = (st.st_mtime_ns, st.st_size)
    if key == last: time.sleep(0.002); continue
    try:
        d = open(live, "rb").read()
        hdr = d.split(b"\n", 3); w, h = map(int, hdr[1].split())
        px = hdr[3]
        if len(px) != w * h * 3: time.sleep(0.001); continue  # being written
        st2 = os.stat(live)
        if (st2.st_mtime_ns, st2.st_size) != key: continue
    except (ValueError, IndexError, FileNotFoundError):
        continue
    last = key
    now = time.monotonic()
    if t0 is None: t0 = now
    np.save(os.path.join(a.out, "%05d.npy" % n), np.frombuffer(px, np.uint8).reshape(h, w, 3))
    frames.append([round((now - t0) * 1000, 2), "%05d.npy" % n]); n += 1
proc.terminate()
try: proc.wait(2)
except subprocess.TimeoutExpired: proc.kill()
json.dump(frames, open(os.path.join(a.out, "frames.json"), "w"))
open(os.path.join(a.out, "keys.txt"), "w").write(a.keys)
print("frames", n, "size", frames and np.load(os.path.join(a.out, frames[-1][1])).shape)
