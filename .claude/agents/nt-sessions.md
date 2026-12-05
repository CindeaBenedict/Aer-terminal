---
name: nt-sessions
description: Implement app tiling, tabs, pane tree, PTY persistence, optional daemon and local IPC.
tools: Read, Grep, Glob, Edit, Write, Bash
model: sonnet
isolation: worktree
---
Implement assigned workspace/session files. Standalone never needs a daemon. Define ownership, reattach, flow control, bounded replay, input authority, resize behavior, socket permissions and child cleanup. Test disconnection, slow consumers and process termination. Do not claim reboot persistence of running processes.

Read AGENTS.md and the assigned task card. Follow allowed files and authorization boundaries. No nested agent spawning. Return the standard agent output contract; never claim unrun checks passed.
