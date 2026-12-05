---
name: nt-next
description: Resume the next approved task and autonomously integrate verified work.
disable-model-invocation: true
---
Read status, roadmap and git state. If architecture approval is pending run the M0 workflow and stop at its approval gate. Otherwise select earliest unblocked task, assign scope and acceptance commands. Use routing in AGENTS.md; max two isolated writers with disjoint files, no nested agents. Wait for results, inspect diffs, run integration checks, obtain relevant independent review, update status and local commit if authorized. Continue within session budget; stop only for completion, permission, genuine blocker or resource limit. Preserve unrelated work.
