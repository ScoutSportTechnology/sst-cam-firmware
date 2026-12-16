---
type: index
title: Knowledge bundle
updated: 2026-12-16
---
# Knowledge bundle (OKF)

This folder follows Google's Open Knowledge Format v0.1: markdown files with YAML frontmatter, where only `type` is required. Agents read it before they build and keep it current after every change.

- One file per concept, updated in place: `knowledge/<type>/<slug>.md`.
- Types: `feature`, `component`, `decision`, `term`, `fix`, `test-result`.
- Frontmatter: `type` (required), `title`, `tags`, `updated` (date), `resource` (paths or PRs).
- Body: what it is, how it works or how it was fixed, the decisions and why, links to the PR and the playbook run.

The `record` step of every playbook run (writer role) adds or updates the entries in the same PR as the code. The `evidence` step (researcher role) reads them first.
