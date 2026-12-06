#!/usr/bin/env python3
"""Interleaved competitor startup + idle-memory benchmark.
Usage: python3 -I tools/bench/competitors.py OUT.json ROUNDS NAME=CMDPREFIX...
  CMDPREFIX is a shell-quoted argv prefix that runs the command appended after it, e.g.
  air='build/air-release-clang/src/app/air -e'  zt='/path/zt -e'
  kitty='kitty --detach=no -o confirm_os_window_close=0'
Per round, in random order, each terminal is launched through launch_ns and runs stamp_ns:
  cmd_ms : launch (immediately before execve) -> command start inside the terminal.
  pss    : after 3 s idle, PSS of the terminal's processes (the stamp_ns child and other
           descendants that are not the terminal binary are excluded), total and excluding
           window pixel buffers (memfd:/dev/shm/wl_shm mappings, which depend on window size).
Requires LAUNCH_NS and STAMP_NS env vars (static binaries from tools/bench/src). Run on a quiet
machine; terminals are run one at a time; CPUs 0-5 (P-cores) via taskset."""
import json, os, random, re, shlex, statistics as st, subprocess, sys, tempfile, time

out, rounds, specs = sys.argv[1], int(sys.argv[2]), sys.argv[3:]
terms = [(s.split('=', 1)[0], shlex.split(s.split('=', 1)[1])) for s in specs]
LN, SN = os.environ['LAUNCH_NS'], os.environ['STAMP_NS']
rng = random.Random(3)
res = {n: {'cmd_ms': [], 'pss_kb': [], 'pss_nobuf_kb': [], 'buf_rss_kb': []} for n, _ in terms}

def descendants(pid):
    kids, todo = [], [pid]
    while todo:
        p = todo.pop()
        try:
            for c in open(f'/proc/{p}/task/{p}/children').read().split():
                kids.append(int(c)); todo.append(int(c))
        except OSError:
            pass
    return kids

def mem(pid):
    tot = buf = bufrss = 0
    name = None
    try:
        for l in open(f'/proc/{pid}/smaps'):
            if re.match(r'^[0-9a-f]+-[0-9a-f]+ ', l):
                p = l.split(); name = p[5] if len(p) > 5 else ''
            elif l.startswith('Pss:'):
                v = int(l.split()[1]); tot += v
                if re.search(r'memfd:|/dev/shm|wl_shm|SYSV', name or ''): buf += v
            elif l.startswith('Rss:') and re.search(r'memfd:|/dev/shm|wl_shm|SYSV', name or ''):
                bufrss += int(l.split()[1])
    except OSError:
        pass
    return tot, buf, bufrss

for r in range(rounds):
    order = list(terms); rng.shuffle(order)
    for name, prefix in order:
        d = tempfile.mkdtemp()
        s0, s1 = os.path.join(d, 's0'), os.path.join(d, 's1')
        argv = ['taskset', '-c', '0-5', LN, s0] + prefix + [SN, s1, '6']
        p = subprocess.Popen(argv, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        t_end = time.time() + 5
        while not os.path.exists(s1) and time.time() < t_end: time.sleep(0.005)
        if os.path.exists(s1):
            res[name]['cmd_ms'].append((int(open(s1).read()) - int(open(s0).read())) / 1e6)
        time.sleep(3)
        # taskset execs launch_ns which execs the terminal: p.pid is the terminal process.
        exe = os.path.realpath(f'/proc/{p.pid}/exe') if os.path.exists(f'/proc/{p.pid}') else ''
        pids = [p.pid] + [k for k in descendants(p.pid)
                          if os.path.exists(f'/proc/{k}/exe') and os.path.realpath(f'/proc/{k}/exe') == exe]
        tot = buf = bufrss = 0
        for q in pids:
            a, b, c = mem(q); tot += a; buf += b; bufrss += c
        res[name]['pss_kb'].append(tot); res[name]['pss_nobuf_kb'].append(tot - buf); res[name]['buf_rss_kb'].append(bufrss)
        p.terminate()
        try: p.wait(timeout=5)
        except subprocess.TimeoutExpired: p.kill(); p.wait()
        time.sleep(0.5)

json.dump(res, open(out, 'w'), indent=1)
print(f"{'term':10} {'cmd median ms':>14} {'min':>7} {'PSS kB':>8} {'PSS-bufs kB':>12} {'buf RSS kB':>11}  n")
for n, _ in terms:
    x = res[n]
    if not x['cmd_ms']: print(f'{n:10} no data'); continue
    print(f"{n:10} {st.median(x['cmd_ms']):14.2f} {min(x['cmd_ms']):7.2f} {st.median(x['pss_kb']):8.0f} "
          f"{st.median(x['pss_nobuf_kb']):12.0f} {st.median(x['buf_rss_kb']):11.0f}  {len(x['cmd_ms'])}")
