import os,random,statistics as st,subprocess,sys,tempfile,json
bins={k:f"{os.getcwd()}/bin/{k}.app/Contents/MacOS/aer" for k in sys.argv[3].split(',')}
w=sys.argv[1]; runs=int(sys.argv[2]); rng=random.Random(7); data={k:[] for k in bins}
def once(b):
    fd,res=tempfile.mkstemp(); os.close(fd)
    sc=f'zmodload zsh/datetime; t0=$EPOCHREALTIME; cat "{w}"; t1=$EPOCHREALTIME; printf "%d\\n" $(( (t1 - t0) * 1e9 )) > "{res}"'
    subprocess.run([b,"-e","zsh","-c",sc],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=120)
    v=int(open(res).read()); os.unlink(res); return v/1e6
for k in bins: once(bins[k])
for i in range(runs):
    o=list(bins); rng.shuffle(o)
    for k in o: data[k].append(once(bins[k]))
mb=os.path.getsize(w)/1048576
for k,v in data.items(): print(f"{os.path.basename(w):8} {k} median {st.median(v):7.1f} ms ({mb/(st.median(v)/1e3):6.1f} MiB/s) min {min(v):7.1f} sd {st.stdev(v):6.1f}")
json.dump(data,open(f"ab3-{os.path.basename(w)}.json","w"))
