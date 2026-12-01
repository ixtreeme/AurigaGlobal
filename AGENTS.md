# Server and Unity development

For gameplay work, implement the relevant server and Unity changes together in
one work unit. Keep packet layouts, codecs, network handlers and the client
action in sync so the result can be tested locally. A domain/SQL foundation is
a checkpoint, not a completed playable feature.

Validate both sides before reporting a gameplay feature complete: appropriate
native tests, Unity compilation and validators, and the relevant local game
flow. State clearly which checks were actually run and what remains untested.

## Active workspaces

- Primary server workspace: `D:/AurigaGlobal/LiveWork/AurigaGlobal`, Git branch
  `main`; preserve its pending changes and do not switch its branch.
- This task's server worktree:
  `C:/Users/ixtre/.codex/worktrees/map-system-to-ecs/AurigaGlobal`, Git branch
  `map-system-to-ecs`, explicitly requested by the user for the map ECS migration.
  Build on the inherited tick scheduler and adaptive multithreading work.
- Unity: `D:/Auriga-Unity6/SRC/AurigaUnity-20261103`, Unity Version Control branch
  `/main`. Use the project's pinned Unity 6.3 Editor
  (currently `6000.3.27f1`). Use `cm` for this workspace's version control.
- Continue this task and Unity development on the branches listed above. The
  mission engine branches are the source history for the 20261103 transition.

The previous `D:/Auriga-Unity6/SRC/AurigaUnity` workspace and the older
`D:/Auriga-Unity/SRC/AurigaUnity` and
`D:/Auriga-Unity másolata/SRC/AurigaUnity` workspaces contain local pending
changes. Preserve those changes; use the active Unity 6.3 workspace for this
server/client integration work.

## Deferred architecture context

The user agreed on a channel-scoped map runtime inspired by
`D:/IxtreemeWorld`: one GameServer process per CH, dynamic simulation zones
and a worker pool, replacing manual map-to-core assignment. The user asked
to start the map ECS migration on this branch while retaining the current tick
and multithreading improvements. CH process consolidation, dynamic zone
split/merge and parallel world mutation remain later checkpoints. See
[the migration checkpoint](docs/adr/map_system_ecs_migration.md) and
[the saved direction](docs/adr/channel_zone_runtime_direction.md) for scope,
source references, current limitations and open decisions.
