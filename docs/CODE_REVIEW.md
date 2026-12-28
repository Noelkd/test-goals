# test-goals — full code review

Reviewed at commit `2d2a00b` ("Speech bubbles over chatting pairs…"), working tree clean.
Scope: everything under `src/`, `tests/`, `assets/` and the build files (~11 100 lines C++20 + 30 XML files).
Method: full read of the sim/world/game sources, `-Wall -Wextra` syntax pass over every translation unit,
headless probe programs linked against `libgoalsim.a`, the scripted `--demo` screenshot tour inspected with vision,
the test suite at both horizons (`TEST_GOALS_DAYS=10` and the 30-day default), plus targeted probes for the
market, police, chat and food systems.

(Line numbers are for `2d2a00b`; function names are given so they stay findable after edits.)

---

## 1. Verdict

A healthy, unusually clean prototype. The architecture is sound and matches the brief (headless sim library,
XML-driven jobs/needs/economy, thin raylib client). The compiler pass is nearly silent (2 warnings out of 11 k lines
with `-Wall -Wextra`), the 9 test groups pass, world generation is deterministic and fast (0.16 s, 3 498 buildings,
10 521 agents), and the renderer produces a coherent Daggerfall-style scene.

The real weaknesses are not in the architecture but at the **edges**:
hard-coded capacity limits that quietly disagree with the "jobs are XML" promise, a latent atom-table crash,
a chat state that can freeze a pedestrian, an economy balance that sits exactly on the test's pass line,
an overloaded `playerBuy` name, and **zero test coverage for everything built in the last three sessions**
(markets, police beats, street chats, eat-out, speech bubbles).

Nothing here is a rewrite. The 8 items in §6 are each ≤ 1 hour.

---

## 2. Findings

| ID | Sev | Where | Issue |
|---|---|---|---|
| F1 | High | `sim.cpp:832` / `sim.cpp:1191` `startMove` vs `agentTick` §6 | A plaza/tavern chatter (not moving) who is given a new destination (`go(home)`, `go(work)`…) calls `startMove`, and the movement section then **pauses them mid-street** for the rest of `chatUntil` (up to 8 sim minutes). |
| F2 | High | `render.h:79`, `render.cpp:349`, `sim.h:120` | Hard-coded `workSprite_[16][2]`, `npcSprite_.assign(16,-1)`, `Player::joined[32]` vs `jobs.count()` (loader allows 48). A 17th job in XML silently loses its work animation; the sprite atlas `npc_` names are fixed to 11 jobs (pre-existing pattern). |
| F3 | High | `goal.h:18-21`, `goal.cpp:35-53`, `Bits::test` | `intern()` returns `kNoAtom (0xFFFF)` when the table (1536 atoms) is full and `Bits::test(kNoAtom)` throws `std::out_of_range`. Parse sites checked (`goal.cpp:289,298` return load errors) but any runtime `G(atom)`/`B(atom)` evaluation on `kNoAtom` crashes at tick time inside a worker thread → `std::terminate`. |
| F4 | Med | `sim.cpp:869-890` `doEat`, `sim.cpp:903+` `doBuyFood`, `eat_out` in `execVerb` | Unit mismatch in food accounting: `doEat` books `econ.mealFoodUnits` (0.45 **food units**) to `foodCons`, `eat_out` books one whole unit's **nutrition** of the first stocked food, production books **nutrition**. `DayStats.foodConsumed` under-reports by ~15 %. |
| F5 | Med | `tests/test_main.cpp:490`, `sim.cpp` economy | Economy test is **horizon-flaky**: `TEST_GOALS_DAYS=10 … economy_sustainability` FAILS (`day 11 prod 4416 < cons 4712`), the 30-day default PASSES (`day 31 prod 4799 > cons 4696`). The assertion `last.foodProduced >= last.foodConsumed` compares one noisy day while production climbs with farm skill (4080 → 4799) and consumption is flat. Food days hover at 38.4 (stable), so the economy is fine — the test is not. |
| F6 | Med | `sim.cpp:1655` & `1880` | Two `Sim::playerBuy` overloads: `(int stallBuildingIdx, msg)` (used by the Market panel) and `(int res, float qty, msg)` (never called anywhere). Confusing pair; the 3-arg one is dead API. |
| F7 | Med | `sim.cpp:1655` `playerBuy` | Buying **non-food** wares at a stall deducts coins and stock but stores nothing (only `rd.food` increments `player.meals`). The market panel offers the Buy button for timber/iron/planks with no effect. |
| F8 | Med | `tests/test_main.cpp` | No assertions for the newest systems: `pickStall`, `stallRes`/`marketStalls`, `playerBuy(stall)`, `playerEat`, `streetChats` (`chatUntil/chatWith`), `patrolDuty`/`startPatrolLeg`, `V_eat_out`/`dine_out`, `larder_ok` thresholds. Regression risk is real: three bugs in this area in the last sessions were only caught by probes. |
| F9 | Low | `tests/test_main.cpp:252` | `for (volatile int spin = 0; spin < 4000; ++spin)` → `-Wvolatile` (deprecated in C++20). Use a plain loop + `std::atomic_signal_fence(std::memory_order_seq_cst)` or an `std::atomic<int>::load(release)`. |
| F10 | Low | `worldgen.cpp:452` | `int made = 0;` set but never read (dead write; the actual counter is elsewhere). |
| F11 | Low | `sim.cpp:1411-1424` `startPatrolLeg` | `streetPath(sid, from, to, nodes)` already ends with `to`, then `a.path.push_back(streets[to].p)` appends it again → redundant waypoint per patrol leg (collinear, harmless, wasteful). |
| F12 | Low | `sim.h:195` | Stray comment `// empty if promotion is possible now` glued to the `playerEat` declaration (copy-paste debris). |
| F13 | Low | `ui.h` / `app.cpp:845-850` | `ui::panel/panelTitle/bar/dim` take `Rectangle` but callers pass `{W, H}` using only `.x/.y` as screen size. Works by convention, reads like a bug to a newcomer. Prefer an explicit `Size` or at least a comment at the declaration. |
| F14 | Low | `sprites.cpp` | Narrowing-conversion warnings in the `ImageDraw*` aggregate-brace calls (`Color` is `unsigned char`, ints are passed) — ~10 warnings at `-Wextra`, no behavioural effect. |
| F15 | Info | repo root | `build_configure.log`, `build_game.log` sit untracked-but-unignored? (`.gitignore` has `*.log` → they are ignored, fine.) No CI workflow; no save/load; `README.md` is 1.6 kB (fine, the user likes it brief). |
| F16 | Info | `assets/agents/*.xml` | `<knowledge><fact>…` is parsed and stored but never used by any rule. Good as documentation, but it invites the reader to believe it has semantics. Either use it (e.g. expose `K(...)` percepts) or comment it as inert. |
| F17 | Low | `worldgen.cpp` market-stall loop (`spec.res = chosen; tryPlace`) | A stall that fails `tryPlace` is dropped silently: Port Vorordale gets 6 of its 7 planned stalls, and the missing one is **Meat** (the 4th food), so no stall sells meat there. Fix: retry the failed stall at ±1 ring angle and at `rr * 0.55 / 0.72` before giving up, and let the worldgen test assert one stall per food in every settlement. |

No memory-safety issues found: no raw `new/delete` in `src/`, no unbounded recursion, `ThreadPool::run` waits with a predicate under a mutex (no lost-wakeup), `Sim` joins its watcher thread and `ThreadPool` joins its workers in their destructors, `App` joins the generation thread on close.

---

## 3. Detail on the important findings

### F1 — chatter freeze (behaviour bug, easy to reproduce)
`streetChats` (sim.cpp:1455) now pairs **standing** agents on the plaza/tavern as well as walkers, and writes
`chatUntil/chatWith/chatYaw` on both. Movement (`agentTick`, sim.cpp:830-838) is:

```cpp
if (a.moving) {
  if (a.chatUntil > m) { a.yaw = a.chatYaw; a.activity = ACT_social; }   // frozen, facing partner
  else { if (a.activity == ACT_social) a.activity = ACT_walk; advanceMovement(a, m); }
}
```

It assumes the chat started *while walking*. A plaza chatter has `chatUntil` up to 8 minutes in the future; the
moment its goal changes (e.g. `on_shift` → `a(go(work))` → `startMove`) it gets `moving = true` and is then frozen
until the chat expires — mid-street, facing the plaza, with a lone speech bubble. Fix (one line, in `startMove`,
after the early-outs): `a.chatUntil = 0; a.chatWith = 0;` — starting a journey ends any standing conversation.
(Optional refinement: keep the walker-walker pause, which is the intended behaviour.)

### F2 — capacity constants vs XML-driven jobs
`Render` indexes `workSprite_[job][frame]` and `npcSprite_[job]` with `job < 16` selected in `setWorld`;
`Player::joined[32]` is indexed by job. The job loader accepts up to 48 (`loadRuleSet`, `J > 48` error).
Today: 11 jobs → fine. Next job added via XML: `setWorld` returns without writing `workSprite_[11]` for the
new index if someone forgets, and `a.job < (int)npcSprite_.size()` is false for job ≥ 16 → the NPC draws with
the generic sprite and no work animation. Fix: `npcSprite_.assign(jobs.count(), -1)`, `workSprite_` as
`std::vector<std::array<int,2>>`, `Player::joined` as `std::bitset<48>` or `std::array<bool,48>`; in `setWorld`
log a warning when `npc_<id>` is missing.

### F3 — atom table overflow
`MAX_ATOMS = 1536`, current use 84. Hot reload can add atoms repeatedly (intern never frees), so a long editing
session with renames could creep toward the cap. Parse paths error out (`c.fail("atom table full")`), but
`Bits::test(kNoAtom)` is called from `Cond::eval` and `runGoalProgram` on every tick → `std::bitset::test` throws
`std::out_of_range` inside a worker → process dies with no message. Minimal hardening: make
`Sim::gHas(a)` wrap `a != kNoAtom && bits.test(a)` (or add `Bits::safe(atom)`), and assert in `applyReload`
that every atom in the loaded programs/rules is `< MAX_ATOMS`. Also consider `intern` returning a reserved
"overflow" atom id that is always false instead of kNoAtom.

### F4/F5 — food accounting and the horizon-flaky test
Two different unit systems meet in `ThreadDelta::foodCons`:
* production (`doWork` → `td.foodProd[sid] += out.qty * nutrition * eff`),
* `eat_out` (consumes 1 unit of the first stocked food, adds `rd.nutrition`),
* `doEat` (adds `econ.mealFoodUnits` = 0.45, i.e. **units**, not nutrition; a home meal from meat is thus
  under-counted relative to one bought at the tavern).

Consequences: `DayStats.foodConsumed` is ~15 % low, and the test's last-day comparison is a coin flip depending on
where in the production ramp (skill 0 → 85) the run stops. Observed:
```
day  6 pop=3262 foodDays=39.3 prod=4080 cons=4706 hunger=23.1 health=100 promo=44
day 11 pop=3262 foodDays=38.4 prod=4416 cons=4712   <-- 10-day test fails here
day 31 pop=3262 foodDays=38.4 prod=4799 cons=4696   <-- 30-day test passes here
```
Suggested: book `doEat` in the same units (`td.foodCons[sid] += econ.mealFoodUnits * (avg nutrition of the larder)` —
or simply multiply `mealFoodUnits` by the larder's mean nutrition when the larder is topped up), then change the
test to a robust invariant: `foodDays(end) >= 0.85 * foodDays(start)` and `avgHealth > 85`, `pop` unchanged.

### F6/F7 — market API
`playerBuy(res, qty)` looks like the natural "buy from the market" API for a future shop UI (and for
`playerDoCommission` costs). The stall version was named identically, hiding the older one. Rename the old one
`playerBuyResource`, and either give the stall panel a tiny goods tally on `Player` (e.g. `std::array<int,16>
goods`) or disable the button for non-foods with a tooltip ("only food can be carried").

### F8 — tests
Suggested five cheap tests (headless, no rendering):
1. `worldgen_stalls`: every settlement has ≥ `foods+3` stalls, every food has a stall with `stallRes`, `marketStalls` all valid, and `pickStall(a, true)` returns a food stall for a sample of agents.
2. `player_market`: `playerBuy(stall)` deducts price, reduces stock, adds a meal for a food stall; `playerEat` reduces hunger once and fails on an empty satchel.
3. `street_chats`: run 5 minutes at 07:40 in a small world, assert ≥ 1 pair with mutual `chatWith` and `chatUntil > minute`.
4. `police_beats`: at 10:00, patrolling officers (`patrolDuty && inShift`) are moving/at the plaza with `loc == LOC_none`, stationed ones have `loc == LOC_work`; order accrues.
5. `dine_out`: set an agent's hunger ≥ 45 at 17:00 away from home with `larder_ok` and coin → it adopts `dine_out`, reaches LOC_tavern, `ACT_eat` appears, `foodCons` rises.

---

## 4. Renderer review

Solid: single dynamic `spriteMesh_` rebuilt per frame from a `std::vector` of quads (no per-sprite draw calls),
`kMaxSpriteQuads = 9000` guard, fog by distance, sky/day-night computed once per frame, sprite pass with
depth test off + explicit restore, terrain chunk meshes uploaded once. Text/UI is immediate-mode and cheap.

Observations:
* `bb` grows as `trees + buildings sprites + NPCs + bubbles (×2 per chatter) + smoke (×3 per forge)`. In a
  mid-size town at 07:45 the demo trace shows `sprites≈2900` (over the old 7000 cap → raised to 9000). A big
  city viewed from the centre (4200 pop, Stoneelkeep) could push past 9000 and silently truncate; consider
  culling bubbles/dots to the nearest ~600 chatters, or raising `kMaxSpriteQuads` to 12000 (49 000 verts, still
  under 65 535) and logging when the cap is hit.
* `drawWorld` recomputes `atlas_->find("smoke1")`-style lookups only in `setWorld` ✓. Trees still `find()` per
  tree per frame (atlas lookup is a hash map lookup) — fine at current counts.
* The speech-bubble dots billboard works but needs the "nudge toward camera" hack (0.09 m) because the sprite
  material uses default depth func; acceptable, documented in the notes.
* `workSprite_` / `npcSprite_` limits → F2.
* Building meshes: per-structure tweaks (`isForge`, `isOpenShop`, `isStore`, stalls with wares + colour board,
  guild trade signs) are keyed on `spriteName` string prefixes; adding a new sprite name simply falls back to the
  generic block — fine, but the smoke emitters and chimney positions are coupled by magic offsets; keep them
  adjacent (the notes warn about it).

## 5. Performance review

* Tick: 1.5 ms with 3 262 agents on 16 threads (30 days = ~68 s in the test). Agents dominate; the spatial hash
  in `streetChats` is rebuilt per minute (cheap, ~0.05 ms) — fine.
* `worldgen`: 0.16 s for 1088² — noise + A* dominates. `spatialAdd` bucketing is O(1) per building.
* Rendering: the demo tour's shots are sub-second; no profiling evidence of trouble at 1440×890.
* `Render`'s NPC loop is O(agents) with a squared-distance check per agent — fine to 50 k.

## 6. Prioritised backlog (small → big)

1. F1 chat freeze (1 line in `startMove`).
2. F2 size vector capacity from `jobs.count()` (30 min).
3. F3 safe `Bits::test` wrapper + atom-count check in `applyReload` (30 min).
4. F9–F14 hygiene: `volatile` spin, unused `made`, duplicate patrol waypoint, stray comment, rename
   `playerBuy(res,qty)` → `playerBuyResource`, stale `ui` comment, silence the narrowing warnings (1 h).
5. F8 the five tests above (2 h).
6. F4 normalise food units + F5 make the economy test assert a trend, not one day (1 h).
7. F7 goods purchases: tally or restrict the Buy button (30 min). F17 stall placement retries + the one-stall-per-food assertion (30 min).
8. **Feature queue (not bugs):** the **jobs board** (the user's standing request: NPCs post jobs, the player
   accepts them for standing/coin — natural fit: a new `<jobs-board>` structure in guild halls, a modal listing
   `<board>` entries from `assets/jobs/*.xml`, and a `playerAcceptJob` + `playerFinishJob` pair that reuses
   `playerDoCommission` bookkeeping). Later: save/load, CI (`cmake --build` + `test_goals_tests.exe`), weather.

## 7. Appendix — verified during the review

```
$ g++ -std=c++20 -fsyntax-only -Wall -Wextra -I src src/{core,sim,world}/*.cpp tests/test_main.cpp
  -> 2 warnings total: worldgen.cpp:452 unused 'made'; tests/test_main.cpp:252 volatile++
$ ./build/test_goals_tests.exe                         -> 3575 checks, 0 failures (9/9 groups, ~70 s)
$ TEST_GOALS_DAYS=10 ./build/test_goals_tests.exe assets economy_sustainability
                                                      -> 13 checks, 1 failure (test_main.cpp:490, see F5)
$ ./build/test_goals_sim.exe --size 640 --quiet        -> worldgen OK, map.ppm
$ TEST_GOALS_TRACE=1 ./build/test_goals.exe --demo out/demo --seed 20260214
                                                      -> 11 PNGs; trace: shot 12_commute sprites=2661 npcs=437,
                                                         shot 08_map sprites=2835 npcs=633
probes linked against libgoalsim.a:
  default seed 20260214: 10521 agents, 3498 buildings, 6 settlements, foodDays 40.0 at t0 for every settlement
  market: Port Vorordale 6 stalls (of 7 planned — see F17): Grain 12 000 @2, Vegetables 6 000 @2, Fish 3 000 @4,
          Timber 1 320 @3, Iron 360 @4, Planks 150 @6; playerBuy/playerEat OK (50 coins -> 48 for grain; hunger 70 -> 15)
  police: 98 in port, 65 patrolDuty; 11:35 -> 22 moving, 15 at the station (others off shift)
  street life (seed 4242 small world): walkers peak 2340, chatting peak 1438, at stalls peak 19 (around 07:00)
```
Eye-checked demo shots (`out/demo/`): plaza packed with coloured speech bubbles and market stalls, forge yard
with furnace glow + anvils + working smiths, market panel over a vegetable stall, morning commute with bubbles.

---

## 8. Resolution (commit after `668b1c7`)

Every finding F1–F17 and backlog items 1–8 (except the "later" save/load and weather notes) has been carried out.

| Finding | Status | What changed |
|---|---|---|
| F1 chat freeze | Fixed | `Sim::startMove` clears `chatUntil`/`chatWith` when a standing agent sets off; regression test `chat_freeze`. |
| F2 job capacity | Fixed | `npcSprite_` / `workSprite_` are sized from `jobs.count()` (passed to `WorldRenderer::setWorld`), missing `npc_<id>` logs a warning; `Player::joined` is `std::array<bool, 48>`; HUD counts the array. |
| F3 atom overflow | Fixed | `goal::holds` / `goal::assign` guard `kNoAtom` and out-of-range ids in condition eval and interpreter actions; `goal::validateAtoms` runs at load time; test `safe_atom_guards`. |
| F4 food units | Fixed | Tavern `eat_out` now consumes one meal in food units (`mealFoodUnits / nutrition` items) and books `mealFoodUnits`, the same as `doEat`; `dine_out` asserts the ledger delta. |
| F5 horizon-flaky economy test | Fixed | Single-day `prod >= cons` replaced by a stock trend (`foodDays >= 0.85 * start`) plus a 7-day average production/consumption assertion; passes at 10 and 30 days. |
| F6 overloaded `playerBuy` | Fixed | Bulk API renamed `playerBuyResource`; market stall purchase keeps the short name. |
| F7 goods purchases | Fixed | `Player::goods` tally indexed by resource; stall purchases of non-foods are kept and shown under "In your pack" in the market panel and jobs board. |
| F8 missing tests | Fixed | New tests: `worldgen_stalls`, `player_market`, `street_chats`, `chat_freeze`, `police_beats`, `dine_out`, `jobs_board`, `safe_atom_guards` (17 groups total). |
| F9 volatile spin | Fixed | Plain loop + `std::atomic_signal_fence`. |
| F10 unused `made` | Fixed | Removed the dead counter in `worldgen.cpp`. |
| F11 duplicate patrol waypoint | Fixed | Removed the extra `push_back` after `streetPath`. |
| F12 stray comment | Fixed | Removed from the `playerEat` declaration. |
| F13 `{W, H}` Rectangle convention | Fixed | `ScreenSize {w, h}` type used by every `App::draw*` overlay helper; `ui.h` comment clarifies real rectangles. |
| F14 narrowing warnings | Fixed | Casts in `sprites.cpp` (`LnEx`, `Speck`, facade tiles). |
| F15 CI / save-load | CI added | `.github/workflows/ci.yml` (headless build + tests on Ubuntu and Windows). Save/load remains future work. |
| F16 inert knowledge facts | Documented | `assets/agents/README.md` + comment in `goal.h`: facts are documentary; `K(atom)` exists but takes a plain atom and no shipped rule uses it. |
| F17 dropped stall | Fixed | Stall placement retries neighbouring angles and radii and logs a failure; `worldgen_stalls` asserts one stall per food in every settlement, including the default seed (Port Vorordale now keeps its Meat stall). |

Renderer/perf observation: `kMaxSpriteQuads` raised to 12 000 (48 000 verts, under the 16-bit index limit) with a
one-time warning when the cap is hit.

Backlog item 8: the **jobs board** is implemented. Each `assets/jobs/*.xml` carries a `<board>` with `<posting>` entries
(item, qty, reward-coin, reward-standing, optional min-rank). Guild hall panel button / `B` opens the board modal;
`Sim::playerAcceptJob` / `playerFinishJob` / `playerAbandonJob` handle one active posting at a time; wares are bought
at market stalls and delivered at the hall. Tested by `jobs_board`. Demo tour now captures `13_jobs_board.png`.

Still not built (explicitly "later" in the original review): save/load and weather. Demo shot `11_market.png` also
captures the market panel again (the commute step waited for the pending screenshot before rewinding the clock).
