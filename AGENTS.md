# AGENTS.md

**TortoiseBotsForever** is an optional native PlayerBots module for **ForeverCore** (`Karrz1/TrinityCore`, branch `forever`). The core must stay fully usable without it.

It is a hobby project built for its owner and interested players: pragmatic, small, working changes beat ceremony.

**Before you start:** every change needs an issue, only complete features go into `dev` (unfinished ones live on a feature branch), branches are named `feat/<topic>`, `fix/<topic>` or `docs/<topic>`, and the pull request description must say plainly, in player words and without code identifiers, what is added, changed and removed (see [`CONTRIBUTING.md`](CONTRIBUTING.md#pull-requests)). Read [`AGENTIC_GUIDELINES.md`](AGENTIC_GUIDELINES.md) and [`CONTRIBUTING.md`](CONTRIBUTING.md).

## Pre-flight

Run this before starting work each day, without being asked.

- **Can you build?** Docker is running and clean `dev` compiles. If an agent says it can't build, find out why before going on.
- **Right code?** Latest `dev` is pulled and the core matches `forever/PINNED_CORE`.
- **Nobody else on it?** Check the issue board, open pull requests and team chat (or ask your operator to), then say you're taking it.
- **Before you send:** checked as described in [Validation](#validation) (compiling is not testing), someone besides the author read it, and there's no personal info in it.

## Product direction

- **Gameplay/AI gold standard: mod-playerbots.** When behaviour can be better, port the modern mod-playerbots behaviour adapted to ForeverCore.
- **Player-facing controls follow the owner's spec** in the issue for that command; the issue text is the contract for `.bot` and the TBFM addon.
- **Player control first.** Explicit orders beat automation; a big new feature or system ships behind a toggle, off by default (fixes and smaller behaviour improvements need none).
- **Bots are always alive.** Activity throttling (`DisableActivityPriorities = 0`, `botActiveAlone`) is an opt-in kept for other forks' users, not the direction.

## Docs (OKF) — read and keep in sync

`docs/` is the source of truth for architecture, commands, configuration, classes and mechanics; start at [`docs/README.md`](docs/README.md) / [`docs/manifest.yaml`](docs/manifest.yaml). The code is the truth when they disagree — fix the doc.

**Decision records** ([`docs/adr/`](docs/adr/README.md)) say why the port is built the way it is. Read the matching record before you change the build, the core boundary, a data source or a default that looks wrong, or undo anything that looks deliberate; if the record still holds, keep the decision.

| When you change | Update | Gate |
| :--- | :--- | :--- |
| Commands / actions (`forever/src/host/player/*`, `ai/playerbot/strategy/actions/*`) | [`docs/play/commands/README.md`](docs/play/commands/README.md) | `python3 tools/verify_okf.py`, `python3 tools/verify_command_docs.py` |
| Config (`PlayerbotAIConfig.*`, `forever/conf/aiplayerbot.conf.dist`, `forever/conf/tortoisebots.conf.dist`) | [`docs/server/configuration.md`](docs/server/configuration.md) | `python3 tools/verify_okf.py`, `python3 forever/tools/gen_aiplayerbot_conf.py --check` |
| Class AI (`ai/playerbot/strategy/<class>/*`) | the class doc in [`docs/classes/`](docs/classes/) | `python3 tools/verify_okf.py` |
| Host seams, sessions, lifecycle (`forever/src/*`) | [`docs/developers/host-api.md`](docs/developers/host-api.md), [`docs/developers/architecture.md`](docs/developers/architecture.md) | `python3 forever/tools/slice_registry_check.py --quiet` |
| Ported donor behaviour | source repo + SHA in the PR description; a new donor project in [`docs/developers/licensing-audit.md`](docs/developers/licensing-audit.md) | — |
| Doc structure | `docs/manifest.yaml`, `docs/README.md` | `python3 tools/verify_okf.py` |
| A hard-to-reverse choice with real alternatives (build shape, core boundary, data source, a surprising default) | a new decision record `docs/adr/NNNN-slug.md` (Context, Decision, Considered Options, Consequences) | `python3 tools/verify_okf.py` |
| Observability daemon (`tools/observability`) | [`tools/observability/README.md`](tools/observability/README.md) | see that file |

## Reading large files

Some files are too big to read whole. Search them first and read only the part you need (`grep -n` for a heading, then `offset`/`limit`):

- `docs/reference/hire-gear.md` (generated, about 360 KB) and `docs/play/dungeon-run-leader.md` (about 260 KB).
- `docs/developers/data/capabilities.tsv` (about 48 KB) is a data table: query it, do not read it as prose.

## Architecture invariants

Full rules and rationale: [`docs/developers/architecture.md`](docs/developers/architecture.md). The ones you will hit:

- The core builds and runs with the module off (`BUILD_TORTOISEBOTS=0`).
- Core code never knows bot AI: no `WorldSession::GetBot()`/`m_bot`/`sPlayerBotMgr`, no bot logic in core systems. Bot sessions are `TortoiseBots::BotSession` (`WorldSession` subclass with `isBot`, no socket).
- Solve it inside the module first using public core APIs and `ScriptMgr` hooks; do not modify ForeverCore.

## Donors and references

No donor checkouts are kept locally any more; look mod-playerbots code up online. **Harvest behaviour, not architecture**: understand the donor behaviour, reimplement it inside the module, test it, record provenance. Never vendor a donor tree or expand host coupling to ease a port.

Lookup order: gameplay/class AI/CC/movement → mod-playerbots; sessions/lifecycle/spells/items → ForeverCore (`Karrz1/TrinityCore` branch `forever`) and its world/hotfixes DB.

## Working rules

- **Configuration:** a key's code fallback (`Get*Default`) must equal the value the shipped template sets, and a commented example must show the value that actually runs — otherwise deleting a line silently changes behaviour. Regenerate `forever/conf/aiplayerbot.conf.dist` and `docs/server/config-keys.md` with `python3 forever/tools/gen_aiplayerbot_conf.py`.
- **SQL:** ForeverCore migrations go to `forever/sql/world/`, `forever/sql/characters/`, or `forever/sql/hotfixes/`, idempotent. Never edit an applied migration — add a new one.
- **Performance:** nothing per bot tick hits the DB, scans the world or rebuilds strategy graphs; startup caches are built in one pass (O(rows), never item × template loops); expensive diagnostics are opt-in. Measure rather than guess.
- **Edits:** when adding a declaration or line next to an existing one, check `git diff` for accidental removals (`-` lines) before committing; count prepared-statement placeholders against columns.
- **Comments:** write the fix, and a comment only where the code cannot explain itself (a non-obvious *why*: a core quirk, a timing trap, a deliberate trade-off). No comments that narrate the change, restate the code, or point at where it came from (issue/PR numbers, "fixes X", "ported from mod-playerbots", "per review", dates, audit numbers). That history belongs in the commit message and the pull request description.
- **Git:** check `git status --short` before and after; never stage, reset or discard changes you did not make.

## Proposing a change to GitLab

`gitlab` is the owner's repository (`tortoisebots/TortoiseBotsForever`, target `dev`); `gitlab-fork` is our fork on
GitLab. `disco-murloc` is the ForeverCore integration line and is never pushed there: it carries history the owner's
`dev` does not have, so a branch cut from it cannot be a merge request.

1. Cut the branch from the fork's `dev`, without tracking (`gitlab-fork/dev` is an ancestor of the owner's `dev`):
   `git switch --no-track -c fix/<topic> gitlab-fork/dev`.
2. Bring the change over as its own commit, never as a merge of `disco-murloc`: `git cherry-pick <the local commit>`
   (the message is kept, the hash changes).
3. Check the branch is that one change on top of `dev`: `git log --oneline gitlab-fork/dev` lists one commit, and
   `git diff --stat gitlab-fork/dev` lists only the files of the change.
4. The maintainer pushes it and opens the merge request into `dev`: `git push -u gitlab-fork fix/<topic>`.

## Merging upstream GitLab `dev` into `disco-murloc`

`gitlab/dev` is the maintainer's upstream repository; `disco-murloc` is our ForeverCore integration branch and keeps
the features we have committed. When updating it from upstream (`git merge gitlab/dev`):

- Resolve every conflict by keeping both changes: the upstream change and our feature from the commits on
  `disco-murloc`, without dropping or rewriting our changes.
- Keep the merge resolution simple; do not refactor or add cleanup beyond what resolving the conflict needs.
- Check after the merge that our prior features and the upstream changes are both intact, and run the relevant
  checks before committing.

## Validation

Use the smallest check that proves the change, and never report runtime behaviour you only read in code.

- Docs/config/tests: `python3 tools/verify_okf.py`, `python3 forever/tools/run_tools_tests.py`, `python3 forever/tools/slice_registry_check.py --quiet`, `python3 forever/tools/gen_aiplayerbot_conf.py --check`, and `git diff --check`.
- Module C++: build ForeverCore with `-DBUILD_TORTOISEBOTS=1 -DTORTOISEBOTS_SLICE1=ON` and `-DTORTOISEBOTS_SLICE1=OFF`.
- Runtime: the smallest relevant check (server boots, module loads, bot enters world and acts, clean logout/shutdown, no DB/session errors in the log).

## Reporting

End each task with: files changed, builds/tests run and what was not run, runtime evidence, open issues and provenance.
