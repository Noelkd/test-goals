# test-goals — session notes (handoff for a fresh context window)

Read this first, then `docs/CODE_REVIEW.md`, then the skill reference
`raylib-cpp-3d → references/test-goals-project.md`.

Last commit at time of writing: `2d2a00b` (speech bubbles). Full suite green:
**9 groups, 3575 checks, 0 failures** (`./build/test_goals_tests.exe`, ~70 s).
Caveat: the short variant `TEST_GOALS_DAYS=10 … economy_sustainability` FAILS one
check (`last.foodProduced >= last.foodConsumed`, see §9.4) — the 30-day default passes.

---

## 1. What the project is

`test-goals` is a C++20 / CMake + raylib "living island" life-sim:

* **Simulation** — ~10 500 GOAL agents living in 6 settlements on a procedurally
  generated island (1088×1088 cells × 35 m ≈ 38 km per side). Real 3D building
  meshes, billboard sprite people (Daggerfall style). No rendering in the sim
  library, so it is headless-testable.
* **Game client** — raylib 5.5 (FetchContent), first/third-person walking,
  WASD/Shift/Space, `V` view, `E` interact (guild hall doors, market stalls),
  `R` eat a meal, `M` map, `H` help, `[` `]` sim speed 1×–32×, `Esc` pause.
  Starts with an editor screen (world params, preview map, "Play"), then the game.

Repository: public `https://github.com/Noelkd/test-goals`, branch `main`.
Local checkout `C:\Users\noel\test-goals`; the playable build is copied to
`D:\test-goals\` (`test_goals.exe`, `test_goals_sim.exe`, `assets\`) and the user
launches it from a desktop shortcut.

**Working agreement with the user**
* A "test build" = a git commit + push (they run the exe themselves).
* Whenever long jobs are queued, offer a separate menu of things to work on.
* Prefer 3D buildings, sprite NPCs. Keep sim local (no cloud).
* When a build is ready: `cmake --build build -j 16`, run the demo tour, look at
  the screenshots, then commit, push, and `cp` exe + assets to `D:\test-goals\`.

## 2. Commands

```bash
# build everything (Ninja, build/ is already configured)
cd /c/Users/noel/test-goals && cmake --build build -j 16
cmake --build build -j 16 --target test_goals        # game only

# tests: 9 groups; pass a substring filter as second argument
./build/test_goals_tests.exe                     # ~65 s (economy 30-day test dominates)
TEST_GOALS_DAYS=10 ./build/test_goals_tests.exe assets economy_sustainability   # fast variant
./build/test_goals_tests.exe assets player_guild_progression

# headless world generator / sim runner (prints stage timings, writes out/map.ppm)
./build/test_goals_sim.exe --size 640 --quiet
./build/test_goals_sim.exe --seed 20260214 --days 3

# scripted screenshot tour (10 PNGs + trace) — the main visual QA tool
TEST_GOALS_TRACE=1 ./build/test_goals.exe --demo "C:/Users/noel/test-goals/out/demo" --seed 20260214

# manual play
./build/test_goals.exe --play            # skip editor, generate default seed, spawn at the port dock
./build/test_goals.exe --help            # --assets --params --seed --play --demo DIR --width --height
```
Deploy after a build: `cp -f build/test_goals.exe build/test_goals_sim.exe /d/test-goals/ && cp -rf assets /d/test-goals/`.
Kill a stuck game: `powershell.exe -NoProfile -Command "Get-Process test_goals -ErrorAction SilentlyContinue | Stop-Process -Force"`.

Environment: Windows, `terminal` runs git-bash/MSYS. Native tools need
`C:/...` paths (no MSYS translation). `g++` is WinLibs; probes in
`%LOCALAPPDATA%\hermes\cache\scratch` are built with
`g++ -std=c++20 -O2 -I C:/Users/noel/test-goals/src probe.cpp C:/Users/noel/test-goals/build/libgoalsim.a -lpthread -o probe.exe`
(rebuild the lib first after touching `src/sim|world|core`). Renderer probes need
`-I build/_deps/raylib-src/src src/game/sprites.cpp build/_deps/raylib-build/raylib/libraylib.a -lopengl32 -lgdi32 -lwinmm`.

## 3. Source map (~11 k lines)

| Path | What it does |
|---|---|
| `src/core/xml.{h,cpp}` | Small DOM XML parser (elements, attrs, text, includes resolved by callers). |
| `src/core/util.{h,cpp}` | Paths, `fmt`, `listDir`, `fileMTime`, `findAssetsDir`, logging. |
| `src/core/rng.h` | xoshiro256\*\* + splitmix64; `hash64`, `hashFloat`. |
| `src/core/thread_pool.{h,cpp}` | Persistent pool; `parallelFor(count, grain, fn(item, workerId))`. Falls back to serial when called from inside a worker or nested (`thread_local tlsWorkerId`, `tlsNest`) — this was two deadlocks ago. |
| `src/sim/goal.{h,cpp}` | GOAL interpreter: atom table (`goal::intern`, `MAX_ATOMS = 1536`, `kNoAtom`), `Bits` (std::bitset), conditions (`P(pred)`, `G(goal)`, `and/or/not`, `B(belief)`), actions (`insert/delete/adopt/drop` on beliefs/goals, `a(verb)` external), program lines, `Percept`. |
| `src/sim/jobs.{h,cpp}` | Loads `assets/jobs/*.xml`: jobs, guilds, ranks, structures, production recipes (`per-day`, 8 h workday). |
| `src/sim/economy.{h,cpp}` | Loads `assets/economy/economy.xml`: resources (price, nutrition, food, initialShare), foods, buy-target, larder cap, meal size, relief, wages/tax/order params. |
| `src/sim/needs.{h,cpp}` | Loads `assets/needs/maslow.xml`: 5 levels, deficit/growth needs, goal mappings (also per-job variants like `<goal job="adventurer">explore</goal>`), thresholds. |
| `src/sim/sim.{h,cpp}` (~2050 lines) | The whole living world. `Sim` owns `World`, `agents`, jobs/economy/needs copies, `Player`, day stats, hot-reload watcher thread. Key parts: `createWorld`, `startPlayer`, `minute_` tick (see §4), `agentTick` (percept → needs → rules → program → verbs → movement → patrol), `execVerb` (V_go_\*, V_work, V_eat, V_eat_out, V_buy_food, V_socialize, V_train, V_heal, V_drink, V_patrol hooks…), `advanceMovement`/`startMove`/`locPoint` (street graph A\* paths), `doWork`/`doBuyFood`/`doEat`, `streetChats`/`acquainted`, `pickStall`/`startPatrolLeg`/`policePatrolTick`, guild/progression (`playerJoinGuild`, `promotionBlocker`, `playerCommission`, `guildHallNearPlayer`), `playerBuy`/`playerEat`, hot reload (`watcherLoop` 600 ms mtime poll → `applyReload` → `pollReload()` at tick start). |
| `src/sim/sim_main.cpp` | Headless runner/CLI. |
| `src/world/world.{h,cpp}` | `World` data: heightmap, settlements (centre, radius, population, plaza, street graph nodes/edges, `guildHall[]`, `marketStalls[]`), buildings (`Building`: kind, structureId, spriteName, pos, rot, w/d/h, door, doorNode, stalls, `stallRes`, settlement), spatial hash `spatialAdd`/`buildingsNear`, `heightAt`, `buildingAt`, `paintMap` (PPM). |
| `src/world/worldgen.{h,cpp}` (~1700 lines) | Procedural island: noise heightmap, coastline, rivers (A\* carving), forests, A\* roads → settlements (1 city, 5 towns, port on the coast), plaza + street graph, house plots by wealth, guild halls & workplaces (spirals/rings around the plaza), farms in the belt `R*1.09 + 22`, market stalls ring (`max(foods+3, pop/320)`, foods first then goods), granaries stocked with `initialFoodDays × pop`. Logs stage timings `[ 36%] Raising the land …`. |
| `src/game/ui.{h,cpp}` | Immediate-mode widgets in the game's pixel theme: `panel`, `panelTitle`, `button`, `label`, `labelf`, `bar`, `wrapText`, `dim`, theme colours `ui::th.*`. |
| `src/game/sprites.{h,cpp}` (~900 lines) | Procedural pixel-art atlas (8 cols × 12 rows, 96×128 cells, 768×1536): trees, rocks, crops, animals, stalls, **per-job NPC sprites + two working frames `npc_<job>_w1/w2`**, `smoke1/2`, `bubble`, `bubble_d1..d3`, plus a small facade/roof tile atlas. `SpriteAtlas::build/find/info`; `SpriteInfo{uv(bbox inside atlas), aspect}` via `GetImageAlphaBorder`. |
| `src/game/render.{h,cpp}` (~1250 lines) | 3D renderer: terrain chunk meshes (GLSL, per-chunk vertex colours, roads), water plane, sky + day/night `Lighting`, 3D buildings (`addBuilding`: generic block per kind, poky/hall variants, roofs, forge chimneys + furnace glow, open-front workshops, granary loading dock, stalls with wares & coloured board, guild trade signs), trees, **sprite billboard batch** (`drawWorld` → `bb`, `SpriteInfo` → world quads, depth-tested sprites, lamps), smoke puffs from forges, NPC billboards with work-frame animation and speech bubbles, `ZoneMesh`/`buildBuildings`/`buildSpriteMesh` (collision/door outlines + sprite mesh helpers). |
| `src/game/app.{h,cpp}` (~1500 lines) | App shell: CLI options, editor screen, generation thread + progress, game loop, `updatePlayer` (walk/jump/collide, third-person orbit camera), `teleport`, modals (`Guild`, `Map`, `Pause`, `Help`, `Market`), HUD (top-left status + hunger/meals, bottom-left NPC & guild cards, bottom-right market ticker, prompts), `interact()` (guild hall door → Guild panel, stall → Market panel), `stallNearPlayer()`, toasts, demo harness (`--demo`: a `demoStep_` state machine driving teleports + `shot(name)` 10 PNGs), `TRACE(...)` gated by `TEST_GOALS_TRACE`. |
| `src/game/main.cpp` | entry point. |
| `tests/test_main.cpp` | Own CHECK/CHECK_EQ/TEST macros; tests: xml_basics, goal_conditions, goal_interpreter, rng_and_pool, assets_load, worldgen_invariants_and_determinism, economy_sustainability (30 days, slow), hot_reload, player_guild_progression. Uses `TEST_GOALS_DAYS`. |

## 4. The sim tick (order matters)

Minute-resolution clock: `minute_` counts from day 0 00:00, `kMinutesPerDay = 1440`.
`Sim::tick()` per minute:
1. `pollReload()` (hot reload of XML rules).
2. Snapshot market stocks, then `pool.parallelFor(agents, grain=48, agentTick)`.
3. Merge per-worker `ThreadDelta` (stock, production, consumption, coin, tax, treasury, order, promotions, deaths…).
4. Day rollover at `minute_ % 1440 == 0`: `finishDay()` → `DayStats` (pop, hunger, health, prod/cons, coin, order, meals, promos, deaths), treasury/tax settlement, births/immigration hooks.
5. `streetChats(m)` — pairs acquaintances within 3.2 m: walkers on the move **and** people standing on the plaza/tavern; sets `chatUntil = m + 4..8`, `chatWith`, `chatYaw`, +belonging/+purpose.
6. `player.hunger += 100 / 1440`; `minute_++`.

`agentTick(a)` order: (1) cooldown/busy housekeeping → (2) `fillPercepts` + **commuter widening**: `PA_is_shift` becomes true 35 min before the real shift (`inShift(a, ((m+35)/60)%24)`) so people leave home on time → (3) `deriveNeedsGoals` (Maslow: only the lowest level with a deficit injects goals; pre-emption drops higher goals) → (4) `runGoalProgram`: percept rules → beliefs, then goal rules, then program lines → external verbs executed in order → (5) `execVerb` (many verbs gated on `a.loc`: eat only at `LOC_home`, buy only at `LOC_plaza`/stall, train in guild, drink at home/work/well/tavern, eat_out at tavern 2 coins…) → (6) movement: if `a.chatUntil > m` the walker freezes, faces the partner and shows `ACT_social`, else `advanceMovement` (waypoint following, arrival sets `loc = moveTo`, keeps `locBuilding` for stalls, then **arrival scatter** along the building frontage ±`min(w,14)/2+0.6`, ±1.3 m depth) → (7) patrol: patrolling police (`patrolDuty && isShift`) tick `policePatrolTick` and `startPatrolLeg` whenever idle.

`advanceMovement` arrival rules: home/work → `locBuilding = homeB/workB`; plaza/market keep the stall when `moveBuilding >= 0`; `LOC_guild/tavern/healer/temple/well` keep the building; scatter is skipped for plaza/market.

Spawns: populations `share` per job (`assets/jobs/*.xml`); `a.rng` seeded per agent; `patrolDuty = job=="police" && rng < 0.68`; larder starts ~2.2–3.8 food units; coin ~180.

## 5. XML asset model (all hot-reloadable)

* `assets/jobs/NN_*.xml` — `<job id name colour share wage civic description>`; `<guild id name join-fee commission-item/qty/standing hall-sprite>` + `<ranks><rank name standing fee skill requires-structure/>`; `<structures><structure id name sprite width depth height capacity cost-coin cost-wood cost-iron guild-hall min-rank>`; `<production><recipe id structure verb inputs outputs per-day/>` (per-day flows at 8 h × 100 % efficiency; inputs/outputs are `res:qty`).
  11 jobs: government, army, police, fire, farm, blacksmith, carpenter, wizard, necromancer, explorer, adventurer.
* `assets/agents/<job>.xml` — `<agent id job label>` with `<knowledge><fact>` (no direct effect yet, documentation), `<percept-rules>`, `<rules>`, `<program>` each including `../common/*.xml` and adding job lines (socialise at plaza, train in guild, request_advance).
* `assets/common/percept_rules.xml` — agent state → percepts (`P(...)`) → beliefs (`B`: `at_home`, `at_work`, `at_tavern`, `larder_ok` (≥2.6 on, <2.0 off), `on_shift`, `night` …).
* `assets/common/rules.xml` — goal management (adopt/drop `work` on shift, `buy_food` when `not larder_ok`, `dine_out` when hungry & stocked & coin ≥ 3 & 11:00–21:00, `sleep`, `socialize`, `train`, …).
* `assets/common/program.xml` — action selection: sleep/rest/warm → drink → buy_food (go market / buy) → **dine_out (eat_out at tavern, else go tavern)** → eat (at home; go home) → socialize → … → work (at work / go work) → idle. Role files prepend their lines.
* `assets/economy/economy.xml` — resources, foods, prices, nutrition, `initialShare`, buy-target, larder cap, meal size, relief, tax, wages, order.
* `assets/needs/maslow.xml` — 5 levels × needs (hunger, thirst, fatigue, warmth, health | security | belonging | esteem | purpose) with thresholds and `<goal>` mappings (belonging→socialize, esteem→train/advance_guild, purpose→study/explore).
* `assets/params/default.xml` — worldgen params: seed 20260214, size 1088, cell 35 m, 1 city (pop 4200) + 5 towns (950–1550), island-radius 0.93, coast-roughness 0.55, mountains 0.6, forest 0.45, farm-belt 0.6, rivers 6 (width 2.2), road-network 0.7, min-town-spacing 0.13, initial-food-days 40, initial-goods-days 60. The editor edits these live and can save a params XML.

## 6. Renderer facts worth knowing

* `matVP = MatrixMultiply(matView, matProj)` (raymath order; the projection×view experiment was wrong).
* Main loop: `ClearBackground({0,0,0,255})` → `renderer_.drawSky` → 3D pass → **sprite pass with `rlDisableDepthTest()` … `rlEnableDepthTest()`** around it (this is what made NPCs visible).
* Sprites: one dynamic mesh (`spriteMesh_`, `kMaxSpriteQuads = 9000`) rebuilt every frame from `bb` (vector of quads) in `drawWorld`. `lamp(yBase, h, w, spriteIdx, x, z, r, g, b, radius, fwdBias)`.
* Atlas: `ImageDraw(&atlas, a.im, {0,0,slotW,slotH}, {col*slotW,row*slotH,slotW,slotH}, WHITE)` — a 2-field dst literal silently draws nothing (empty atlas → invisible sprites).
* NPC sprites: `npc_<job>` idle + `npc_<job>_w1/w2` work frames; `workSprite_[job][2]` resolved in `setWorld`; animated when `activity == ACT_work && loc == LOC_work` (plus police patrol uses ACT_walk).
* Smoke: `idxSmoke_[2]` resolved in `setWorld`; emitted per forge/grand_forge/engine_house within 420 m — keep the chimney offsets in `addBuilding` in sync with the emitters.
* Speech bubbles: billboard `bubble` tinted from a 12-colour palette indexed by `(min(id,chatWith)*2654435761u) ^ (max*40503u+12345u) % 12`; typing dots `bubble_d1..d3` are sized in the bubble's pixel frame (`px = bh / bs.uv.height`) and nudged 0.09 m toward the camera so they pass the depth test in front of the bubble.
* Trees fallback to a generic billboard (`fade/npcRadius`); the demo trace prints sprite/tree/NPC counts per shot.

## 7. Demo harness (`--demo DIR`)

State machine `demoStep_` in `App::update()` with `demoReal_` timer, `shot(name)` sets `pendingShot_`/`pendingShotT_ = 0.14 s` (frame-lag: 0.02 s captured the pre-teleport frame); the PNG is taken after `EndDrawing()` when `pendingShotGo_`. Screenshots are written to the cwd and moved into `demoDir_` at the end (`ChangeDirectory` is called at init so raylib's storage path is the demo dir).
Shots: `01_generating`, `02_editor_preview`, `03_first_person_dock`, `04_third_person_dock`, `05_town_plaza` (walks round the square until a clear spot), `06_countryside_road`, `07_guild_hall`, `10_workshop` (forge yard), `11_market` (Market panel open at a veg stall), `12_commute` (clock wound to 07:00 at 8× to catch walkers chatting), `08_map`, `09_editor_after_play`.

## 8. Hard-won pitfalls (do not re-learn)

* ThreadPool nested `parallelFor` deadlocks → serial fallback in `run()`.
* `World::spatialAdd` must bucket with the same cell/bucket maths as `buildingsNear`.
* Screenshots land in the cwd; take them after `EndDrawing()`; allow >2 frames of lag.
* `TakeScreenshot`/frame timing: give the state change 0.14 s before the shot.
* Atlas blit dst rect needs width+height (see §6).
* Sprite pass must run with depth test off, and the background must be cleared before the sky.
* `advanceMovement` clears `locBuilding` for plaza/market unless `moveBuilding >= 0` (stall).
* `moveBuilding` is only stored for home/work/guild/tavern/healer/temple/well **and plaza** — add any new destination there or the building is lost on arrival.
* XML `larder_ok` thresholds (2.6 on / 2.0 off) + `doBuyFood` tops up **to** `buyTarget` (not `+buyTarget`), otherwise nobody shops.
* raylib non-WindowsApps ffmpeg: not relevant to this repo. Windows `terminal` is bash.

## 9. Open issues / queued work

From the review (`docs/CODE_REVIEW.md`), highest value first:
1. **Chat-freeze bug** — a plaza chatter (non-moving) who adopts a new goal (e.g. work) calls `startMove`, then the movement section pauses them for the remaining `chatUntil` (up to 8 min) mid-street. Fix: in `startMove` clear `chatUntil/chatWith` when the agent was not already moving.
2. **Hard-coded limits** — `npcSprite_[16]`, `workSprite_[16][2]`, `Player::joined[32]`, `test_goals` atlas `npc_` names: size them from `jobs.count()` (max 48 jobs allowed by the loader).
3. **Goal atom overflow** — `goal::intern` returns `kNoAtom (0xFFFF)`; `Bits::test(kNoAtom)` throws `std::out_of_range`. Add a safe `test` guard (`if (atom == kNoAtom) return false`) so a huge ruleset fails soft at load instead of crashing at tick time.
4. **Economy is on a knife-edge and the test is horizon-sensitive** — `doEat` books `mealFoodUnits` (0.45 food units) as consumption while production and `eat_out` book nutrition-weighted units (a small unit mismatch), and farm output scales with skill/promotions. Result: day 6 prod 4080 < cons 4706, day 11 prod 4416 < cons 4712 (10-day test FAILS at `last.foodProduced >= last.foodConsumed`), day 31 prod 4799 > cons 4696 (30-day test passes). Food days sit at ~38.4 (stable). Fix: normalise units, then assert a stock trend (e.g. `foodDays[end] >= 0.85 * foodDays[start]`) or a multi-day average instead of the last single day.
5. **Player goods purchases do nothing** — buying timber/iron/planks at a stall takes the coins, reduces stock and stores nothing (only foods become meals). Restrict the Buy button to foods or add a small inventory.
6. **Stall placement can drop a stall silently** — `tryPlace` failures in the stall loop are ignored; Port Vorordale is missing its Meat stall (6 of 7). Retry at neighbouring angles/radii and test one stall per food per settlement.
7. **Missing tests** for the newest systems: stalls (`pickStall`), `playerBuy`/`playerEat`, `streetChats`/`chatWith`, `patrolDuty`, `eat_out`/`dine_out`. The suite passes but asserts none of it.
8. **No CI, no save/load.**
9. **Queued feature requests from earlier sessions that are still NOT built:** a **jobs board** (NPC postings, the player accepting jobs for standing/coin), and "police patrols" + "markets" are done. Also mentioned: explorer/adventurer exploring beyond town (exists only as a state), weather, night lighting balance.
10. Low: unused `made` in `worldgen.cpp:452`; `volatile` spin in `tests/test_main.cpp:252` (C++20 deprecation); narrowing-conversion warnings in `sprites.cpp`; `ui::*` take `Rectangle` but only use `.x/.y` as screen W/H in `{W,H}` literals; `startPatrolLeg` pushes the target node twice.

## 10. Verified numbers / seeds

* Default seed `20260214`: 10 521 agents, 6 settlements (Port Vorordale 1397, Stoneelkeep 4200 city, Ashfall 1348, Stoneenfield 1364, Quenelfield 1205, Quenfall 1007), 3 498 buildings, generation ~0.16 s.
* Test world (probe params seed 4242, size 640, cell 35, city 1100, towns 330–470): 3 262 agents; morning street peak ~2 300 walkers, ~1 400 chatting at once; shoppers at stalls peak ~19; police 98 in the port, 65 on patrol duty (on one shift ≈ 22 walking, 15 at the station).
* Economy test (probe world, 3 262 agents): day 6 foodDays 39.3 prod 4080 cons 4706 hunger 23.1 health 100; day 11 38.4 / 4416 / 4712; day 31 38.4 / 4799 / 4696, coin 1368.9, order 100, pop 3262, mid-morning 3130/3152 at work; 10 days take ~24 s (1.5 ms/tick, 16 threads), 30 days ~68 s.
* Speech-bubble palette (in `render.cpp` `kChatCol`, 12 colours) must stay in sync if extended.
