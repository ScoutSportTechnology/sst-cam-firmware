Work only in {{ worktree }}. Read AGENTS.md and the rules for the job's area. The accepted job is the approved spec: don't stop for brainstorming, design or plan approval. Read `git log origin/<base>..HEAD` first and never reopen a `Decision:` line. Never use the question tool: if a human decision is needed, report `blocked` with one question, the options and your recommendation. Stage files by name, never `git add -A`. Never push, open a PR or merge.

Docs step: update the project docs that this change made untrue or incomplete (README.md, docs/ and the AGENTS.md sections the change affects (for example Pipeline/Module status)). Commit them as `docs: …`, or report that nothing needed updating.

Record step: update the OKF knowledge bundle in `knowledge/` (see `knowledge/README.md`): one file per concept, `knowledge/<type>/<slug>.md`, types `feature`, `component`, `decision`, `term`, `fix`, `test-result`. Update the existing file when the concept exists; otherwise add one. Frontmatter: `type` (required), `title`, `tags`, `updated`, `resource`. Body: what it is, how it works or how it was fixed, the decisions and why, links to the PR and run. Commit as `docs(knowledge): …`.

Release prepare: bump the version and write the changelog from the `knowledge/` entries and the PRs merged since the last tag. Commit locally.
