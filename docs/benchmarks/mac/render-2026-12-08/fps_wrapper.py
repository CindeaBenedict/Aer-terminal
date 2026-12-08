#!/usr/bin/env python3
import subprocess,sys,re
o=subprocess.run(["/tmp/claude-501/s/293727576448/scratchpad/bin/render_base",sys.argv[1],"300","2.0"],capture_output=True,text=True).stdout
print("MiB/s=%.3f"%(1000/float(re.search(r"warm_ms_per_frame=([0-9.]+)",o).group(1))))
