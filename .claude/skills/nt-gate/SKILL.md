---
name: nt-gate
description: Verify the integrated tree before marking a milestone complete.
disable-model-invocation: true
---
Read acceptance criteria and diff. Run tools/aer-check.sh once CMake and tests exist; choose debug/release/sanitize as relevant. Run actual native window tests when required. For hot paths compare matched baseline and candidate with nt-benchmark methodology. For security-sensitive code obtain nt-security review. Report exact commands, exit codes, test counts, benchmark artifact paths and untested items. No release on critical findings. Update status with evidence; no publication.
