---
name: nt-prove
description: Formal and exhaustive verification of nt_core invariants (Frama-C WP/Eva, CBMC when installed; exhaustive, model-based and mutation tests always). Records scope and assumptions; never overclaims.
---
Check tools first: `which frama-c cbmc z3 alt-ergo`. If any is missing, the result is "not proved"; record it in STATUS blockers (owner installs, e.g. `sudo apt install frama-c-base cbmc z3 alt-ergo`) and do the always-available part.

Always available (evidence, not proof):
- Exhaustive: when the domain is enumerable (code points 0..0x110000; every byte at every offset in a bounded window), compare against a reference implementation in `tests/core/test_core.c` (see `test_wcwidth_exhaustive`).
- Model-based: a test-side model plus an invariant check after every operation (see `test_sb_model`: exact content, capacity, pairwise physical disjointness).
- Mutation: seed one bug per invariant (off-by-one in a bound, a removed guard), confirm the test fails, restore (`cp` from a backup in $SCRATCH; never `git checkout` user work). Record the mutations tried.
- Fuzz: `fuzz_term` under ASan/UBSan for 60–90 s on any parser/grid change.

When the tools exist:
- Frama-C WP: write ACSL contracts (requires/ensures/assigns, loop invariant/assigns/variant) next to the function, or in `proofs/acsl/*.h` for headers; run
  `frama-c -wp -wp-rte -wp-prover alt-ergo,z3 -wp-timeout 30 -cpp-extra-args="-Iinclude -Isrc/core -D_GNU_SOURCE" src/core/<file>.c -wp-fct <fn> -then -report`.
  Every goal must be Valid. Timeout, Unknown or Failed means NOT proved: list them.
- Frama-C Eva for absence of run-time errors: `frama-c -eva -eva-precision 3 -main <harness> ...`, with a harness in `proofs/eva/` that bounds sizes explicitly. Alarms must be zero or explained.
- CBMC bounded model checking: harness `proofs/cbmc/<fn>_harness.c` with nondeterministic inputs (`nondet_*`) and `__CPROVER_assume` bounds; run
  `cbmc proofs/cbmc/<fn>_harness.c src/core/<deps>.c -Iinclude -Isrc/core --bounds-check --pointer-check --signed-overflow-check --unsigned-overflow-check --unwind N --unwinding-assertions`.
  "VERIFICATION SUCCESSFUL" with unwinding assertions is a proof only up to the stated bounds; say "bounded to N".

Recording (required): `docs/verification/<topic>.md` gets the property, scope (function, bounds, configuration), tool and version, exact command, result, assumptions (allocator model, compiler, memcpy/memset stubs, no concurrency) and unresolved goals. Keep failed attempts. Invariants derived by hand stay labelled "proof sketch, checked by tests" (as in `docs/verification/RESOURCE_MODEL.md`) until a tool proves them.

Priority targets: `air_sb_push` invariants 1–7, `mark_intern` termination and table bound, `air_wcwidth` index ranges (stage1 < 0x1100, block < AIR_WW_NBLOCKS), parser parameter accumulation (no overflow, count ≤ AIR_MAX_PARAMS), `air_resp_push` ring bounds, layout tree transformations (src/layout).
