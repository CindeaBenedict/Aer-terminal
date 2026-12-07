# P1c steps 1–2 (row metadata, OSC 133): core throughput A/B

Base ae73582, candidate = that commit + P1c-1/2. clang Release, `bench_core`, suite v1 (checksums verified),
`python3 -I tools/bench/ab.py BASE CAND OUT.json $SUITE/{ascii,sgr,unicode,scroll,mixed,holdout} --runs N --cpu 2`.
Environment: `env-p1c12.txt`. Background load: owner's Firefox and gnome-shell (~25 % CPU each), governor
powersave. Only interleaved ratios are meaningful; absolute MiB/s differ between files.

| File | Candidate | Result |
|---|---|---|
| ab-p1c12.json (15 runs) | agent version: meta ring permuted with the row pointers | unicode 0.980, scroll 0.987, holdout 0.987: regression |
| ab-p1c12-phys.json (15 runs) | meta by physical row, divide per access | **discarded**: machine state changed mid-run (CIs 0.8–1.8); kept raw |
| ab-p1c12-phys-r2.json (31 runs) | same | ascii 0.975, unicode 0.966, scroll 0.972, mixed 0.977: regression |
| ab-p1c12-rmul.json (31 runs) | physical row by multiply-shift, one lookup per scrolled row (**integrated**) | ascii 0.982 [0.461, 0.993]; the others show no meaningful change |

Callgrind (4 MB prefix of ascii / unicode, deterministic instruction counts): base 149.6 M / 271.5 M;
first candidate 155.3 M / 277.6 M; integrated 153.5 M / 275.0 M (+2.6 % / +1.3 %).
Line-level profile: the remainder is the metadata read and clear per scrolled line (~28 instructions,
including spills around `aer_sb_push`) plus storing the word in the history line (~14).

Accepted as the cost of a required feature: per-row metadata (wrap, OSC 133 marks; later the
decoration/hyperlink hint) without growing the 12-byte cell.
