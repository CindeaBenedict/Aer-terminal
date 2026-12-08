import os,random,statistics as st,subprocess,sys,time,json
S=os.path.dirname(os.path.abspath(sys.argv[0])); W=sys.argv[1]; runs=int(sys.argv[2])
AER="/Users/bene/Aer-terminal/build/aer-release-clang/src/app/aer.app/Contents/MacOS/aer"
def osa(s): return subprocess.run(["osascript","-e",s],capture_output=True,text=True).stdout.strip()
def wait(res,t=180):
    t0=time.time()
    while time.time()-t0<t:
        if os.path.exists(res) and os.path.getsize(res)>0: time.sleep(0.3); return int(open(res).read())/1e6
        time.sleep(0.1)
    raise SystemExit("timeout "+res)
def run(term,i):
    res=f"{S}/cmp-{term}-{i}.res"; sh=f"{S}/cmp-{term}-{i}.sh"
    if os.path.exists(res): os.unlink(res)
    open(sh,"w").write(f"#!/bin/zsh -f\nexec {S}/cmp.sh {W} {res}\n"); os.chmod(sh,0o755)
    if term=="aer":
        subprocess.run([AER,"-e",sh],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=180); return wait(res)
    if term=="terminal":
        wid=osa('tell application "Terminal" to id of window 1 of (do script "")' if False else 'tell application "Terminal"\nset t to do script ""\nreturn id of (first window whose selected tab is t)\nend tell')
        time.sleep(2)
        for _ in range(120):  # type only once the login shell sits at its prompt (startup files done)
            if osa(f'tell application "Terminal" to get busy of selected tab of window id {wid}')=="false" and "╰─" in osa(f'tell application "Terminal" to get contents of selected tab of window id {wid}'): break
            time.sleep(0.5)
        time.sleep(1)
        osa(f'tell application "Terminal" to do script "exec {sh}" in window id {wid}')
        v=wait(res); time.sleep(0.5); osa(f'tell application "Terminal" to close window id {wid}'); return v
    if term=="iterm":
        osa(f'tell application "iTerm" to create window with default profile command "{sh}"'); return wait(res)
terms=["aer","terminal","iterm"]; data={t:[] for t in terms}; rng=random.Random(3)
for t in terms: run(t,"warm")
for i in range(runs):
    o=terms[:]; rng.shuffle(o)
    for t in o: data[t].append(run(t,i)); time.sleep(0.5)
mb=os.path.getsize(W)/1048576
for t,v in data.items(): print(f"{os.path.basename(W):7} {t:9} median {st.median(v):8.1f} ms ({mb/(st.median(v)/1e3):6.1f} MiB/s) min {min(v):8.1f} max {max(v):8.1f}")
json.dump(data,open(f"{S}/cmp-{os.path.basename(W)}.json","w"))
