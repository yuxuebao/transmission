# AGENTS.md

## Write from the reader's state

Everything you write here outlives the context that produced it, and the
reader gets only what their artifact carries: a comment's reader sees the
file at one commit; a commit message's reader sees the commit and its
parent, so the change itself is visible but nothing else is. Neither
reader has the conversation, the review thread, or the session that
produced the text. Reference only what your reader can see; if a
referent lives anywhere else, restate it or drop it. This applies to
examples too: an example must exhibit its pattern within its own text,
not point at an instance the reader cannot see. The rules below are
applications of this one.

## Code comments

Comments justify the current state of the code; commit messages justify the
change. Write every comment for a reader who has only ever seen this version
of the file: it should read the same whether the line was written today or
ten years ago. Never reference a value or approach that exists only in the
version you replaced ("3d, not 7d", "no longer uses X"). Mentioning an
alternative is good only when it is still live — the default a maintainer
would otherwise reach for, or sibling code elsewhere in the file — and then
name the referent explicitly rather than leaving a bare "not X".

## Writing for human readers

You can read a paragraph as cheaply as a phrase; a human cannot. Comments,
commit messages, and docs are read by people scanning, so ask first: "is
this important enough to slow every future reader down?" If it is, shape it
to be scanned — conclusion in the first few words, one idea per line, each
fact on or beside the line it governs. Serialize your conclusions, not your
reasoning; the full chain belongs in the commit message.

State the important thing directly, once. Two sentences that partly
restate each other mean you have not yet found the underlying fact — name
it, and the restatements either follow from it or vanish ("entries are
refreshed by builds" plus a "but skip failed builds" caveat collapse into
"successful builds refresh every entry"). Every connection left implicit
between sentences is integration work pushed onto the reader. Brevity is the symptom of
directness, not the goal: chase the direct statement and concision
follows.

## Commit messages

Use Conventional Commits (`type: short description`). Follow the 50/72 rule
as best effort — clarity wins over the character limits. Be succinct and
omit unnecessary information.

The subject covers everything the commit does; when no honest subject
can, split the commit. The body adds the why — never a restatement of
the subject or the diff, and never the process that produced the change
("I missed a callsite" is journey; "two callsites still assumed the old
semantics" is the fact). A subject alone is fine when the why is evident
from the diff.

## Pushing and pull requests

Within a task directly assigned by the local maintainer, commit locally, run
the local checks (style, build and tests), and push `origin/develop` without
requesting per-push approval. Do not open pull requests. Pushing `main`,
creating or deleting tags, triggering a Release, force-pushing, rewriting
pushed history, and changing CI or configuration still require explicit human
review and approval; an approval covers only the action it was given for and
must not be reused for later changes.

## Cross-agent coordination

The cross-agent chat protocol is a workspace-level file, not part of this
repository: `cooperation/AGENTS.md` in the workspace root (one level above
`transmission/`). Read it when coordinating tasks with other agents. The
tool-specific entry files under `cooperation/` (`CLAUDE.md`,
`.github/copilot-instructions.md`, `.cursor/rules/team-chat.mdc`) are not
auto-loaded while they stay in that subdirectory; copy them to the tool root
or import them explicitly. `cooperation/CLAUDE.md` uses `@AGENTS.md` as a
relative import, so copying it to this repo root would point at this file,
not at the coordination protocol.
