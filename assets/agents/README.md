# Agent programs

One XML file per guild, or a shared one: `townsfolk.xml` and `underworld.xml` serve every guild whose job file
says `agent="townsfolk"` / `agent="underworld"`. Each file is hot-reloadable: edit and save, or press `F5` in game.

Sections:

- `<knowledge><fact>…</fact></knowledge>` — **documentation only in the shipped rules.** The facts are
  stored in the program's knowledge base and a `K(atom)` condition can test a plain atom, but no
  shipped rule uses them, and argument-bearing facts such as `staple(grain)` cannot be tested with
  `K(...)` (the parser accepts a single plain atom there). Treat this block as notes, not behaviour.
- `<percept-rules>` — beliefs derived from the agent's percepts each tick (shared file:
  `../common/percept_rules.xml`).
- `<rules>` — goal adoption and dropping (shared file: `../common/rules.xml`).
- `<program>` — action selection, first applicable line wins; role lines come first, then
  `../common/program.xml`.

`drunk.xml` is not a guild but a `<habit>`: its sections are added to the program of whoever is an alcoholic, whatever
their trade. Its program lines are asked before all others, its rules run after them. Its head says how many people it is for.

`<include file="…"/>` is expanded by the loader relative to the including file.
