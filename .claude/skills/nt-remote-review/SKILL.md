---
name: nt-remote-review
description: Threat-model QR pairing, remote session permissions and secure transport.
---
Inventory trust boundaries and secrets. Use existing cryptographic libraries, verified host identity, expiring single-use pairing, explicit authorization, revocable per-device capabilities and replay defense. Read-only default and visible remote input ownership. Test malformed frames, stale approvals, slow consumers and disconnection. Never expose an unauthenticated command service; request independent review before release.
