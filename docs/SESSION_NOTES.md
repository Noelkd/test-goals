# test-goals — session notes (handoff for a fresh context window)

Read this first, then `docs/CODE_REVIEW.md`, then the skill reference
`raylib-cpp-3d → references/test-goals-project.md`.

Latest work: medieval street layout and buildings with rooms (§5b), on branch `feature/medieval-towns`. Before that: 355 trades in 42 guilds, tools, wants, prices, trade between towns and changing trades (§5a). Full suite green
(`./build/test_goals_tests.exe assets`, about two minutes at 16 threads); 120-day headless runs on seeds 20260214 and 777 stay stable.
Both the 30-day default and `TEST_GOALS_DAYS=10 … economy_sustainability` pass; all 17 review
findings F1–F17 are resolved (see §9 and `docs/CODE_REVIEW.md` §8).

---

## 1. What the project is

`test-goals` is a C++20 / CMake + raylib "living island" life-sim:

* **Simulation** — ~10 500 GOAL agents living in 6 settlements on a procedurally
  generated island (1088×1088 cells × 35 m ≈ 38 km per side). Real 3D building
  meshes, animated low-poly people and trees (Morrowind style, all made in code). No rendering in the sim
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
* 3D models are generated in code, with no model files (chosen by Noel). Keep sim local (no cloud).
* When a build is ready: `cmake --build build -j 16`, run the demo tour, look at
  the screenshots, then commit, push, and `cp` exe + assets to `D:\test-goals\`.

## 2. Commands

```bash
# build everything (Ninja, build/ is already configured)
cd /c/Users/noel/test-goals && cmake --build build -j 16
cmake --build build -j 16 --target test_goals        # game only

# tests (several minutes for all); pass a substring filter as second argument
./build/test_goals_tests.exe assets                 # ~55 s (economy 30-day test dominates)
TEST_GOALS_DAYS=10 ./build/test_goals_tests.exe assets economy_sustainability   # fast variant
./build/test_goals_tests.exe assets player_guild_progression

# headless world generator / sim runner (prints stage timings, writes out/map.ppm)
./build/test_goals_sim.exe --size 640 --quiet
./build/test_goals_sim.exe --seed 20260214 --days 3

# scripted screenshot tour (20 PNGs + trace) — the main visual QA tool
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
| `src/core/thread_pool.{h,cpp}` | Persistent pool; `parallelFor(count, grain, fn(item, workerId))`. Falls back to serial when called from inside a worker or nested (`thread_local tlsWorkerId`, `tlsNest`) — this was two deadlocks ago. Idle workers stay awake for 0.2 ms, and the caller waits only for workers that joined the job. |
| `src/world/signposts.{h,cpp}` | `signposts::plant` fills `World::signposts` at the end of world generation, without random numbers: distances by road from every place over the cells with `roadFlag`, a post outside each place where a road leaves and one at each fork. `boardOf` is where the board of a building site stands; what it says is `Planning::board` |
| `src/game/notices.{h,cpp}`, `lettering.{h,cpp}` | Draws both. The wood of a post is made within 420 m of the camera, the painted writing (one texture each) within 90 m; a board is painted anew when its client or builders change. `lettering` holds the strokes of the capitals |
| `src/sim/goal.{h,cpp}` | GOAL interpreter: atom table (`goal::intern`, `MAX_ATOMS = 1536`, `kNoAtom`), `Bits` (std::bitset), conditions (`P(pred)`, `G(goal)`, `and/or/not`, `B(belief)`, `K(atom)`), actions (`insert/delete/adopt/drop` on beliefs/goals, `a(verb)` external), program lines, `Percept`. Safe guards `goal::holds` / `goal::assign` keep `kNoAtom` out of `bitset::test/set`; `goal::validateAtoms` checks a compiled program at load time. |
| `src/sim/jobs.{h,cpp}` | Loads `assets/jobs/*.xml`: jobs, guilds, ranks, structures, **occupations** (`Occupation`, see §5a; old-style `<production>` recipes still load and become one occupation each), and `<board><posting>` jobs-board notices (`BoardPosting`: item, qty, reward-coin, reward-standing, min-rank). |
| `src/sim/economy.{h,cpp}` | Loads `assets/economy/economy.xml`: resources (price, nutrition, food, initialShare), foods, buy-target, larder cap, meal size, relief, wages/tax/order params. |
| `src/sim/needs.{h,cpp}` | Loads `assets/needs/maslow.xml`: 5 levels, deficit/growth needs, goal mappings (also per-job variants like `<goal job="adventurer">explore</goal>`), thresholds. |
| `src/sim/sim.{h,cpp}` (~2050 lines) | The whole living world. `Sim` owns `World`, `agents`, jobs/economy/needs copies, `Player`, day stats, hot-reload watcher thread. Key parts: `createWorld`, `startPlayer`, `minute_` tick (see §4), `notice` and `act` (percept → needs → rules → program → verbs → movement → patrol), `execVerb` (V_go_\*, V_work, V_eat, V_eat_out, V_buy_food, V_socialize, V_train, V_heal, V_drink, V_patrol hooks…), `advanceMovement`/`startMove`/`locPoint` (street graph A\* paths), `doWork`/`doBuyFood`/`doEat`, `streetChats`/`acquainted`, `pickStall`/`startPatrolLeg`/`policePatrolTick`, guild/progression (`playerJoinGuild`, `promotionBlocker`, `playerCommission`, `guildHallNearPlayer`), player market (`playerBuy` stall / `playerBuyResource` bulk, `playerEat`, `Player::goods` pack tally), jobs board (`playerAcceptJob`, `playerFinishJob`, `playerAbandonJob`, `activePosting`), hot reload (`watcherLoop` 600 ms mtime poll → `applyReload` → `pollReload()` at tick start). |
| `src/sim/goods.{h,cpp}` | What makers keep in store, order, fetch, sell and are paid (§5a). |
| `src/sim/arms.{h,cpp}` | The armour of soldiers, archers, the watch and knights: who pays for it, the armouries, what it is worth in a fight and in a battle (`docs/PROFESSIONS.md`, `wears`). |
| `src/sim/heirlooms.{h,cpp}` | What the dead leave, what new villagers start with, and the dealers in used things (§5a). |
| `src/sim/harbour.{h,cpp}` | The spice ship, what she brings and buys, and how much coin the mint strikes (§5a). |
| `src/sim/farming.{h,cpp}`, `fishing.{h,cpp}` | Trades with a working year: `planWork` hands out tasks each night (`teams.cpp`: ploughs, oxen, dung and ditches); fields, barns, boats, weirs and rough sea (`docs/PROFESSIONS.md`). |
| `src/sim/taverns.*` | Who keeps the taverns and lives there, trays, orders, drunkenness and going home (`docs/PROFESSIONS.md`). |
| `src/sim/habit.*`, `assets/agents/drunk.xml` | Rules that some people follow on top of their trade: the alcoholics, how many and who they are (`docs/PROFESSIONS.md`). |
| `src/game/held.*` | `heldBy`: what somebody has in their hands instead of their tool, worked out from the sim every frame. |
| `src/sim/belongings.*`, `src/game/wares.*` | Where the things lie that people own, make and sell, and what each kind looks like (§5a, Things to be seen). |
| `src/sim/cellars.{h,cpp}` | Harvests that are laid up and sold until the next one, and the seed kept back (§5a). |
| `src/sim/foraging.{h,cpp}` | The poor who look for food in the wild, and the names of wild plants (`docs/PROFESSIONS.md`). |
| `src/sim/shows.*` | Performers, the crowd round them and the tips (`docs/PROFESSIONS.md`). |
| `src/sim/workspots.cpp` | Work spots in buildings, on farms and out of doors, and people on call (`docs/PROFESSIONS.md`). |
| `src/sim/crowd.{h,cpp}` | The people one sees. Agents jump up to 87 m per tick, so everybody within 220 m of the player gets a `Body` that walks after its agent every frame at 2.4–3.2 m per real second (at 1×), along the streets, doors and rooms. It only reads the sim: letting agents themselves walk that slowly starved the town. **Drawing, talking and fighting use `Crowd::bodies()/nearest()/bodyOf()`, never `Agent::x, y`.** Call `reset()` after a teleport or a jump in time. Bodies keep out of each other's and the player's way (`stepAround`, `shuffle`) within 110 m: walkers keep right, and somebody whose place is taken stands up to 2.5 m beside it, so test `arrived`, not the distance to the agent. `squeeze` lets them through a crush, so nobody is ever stuck. |
| `src/sim/sim_main.cpp` | Headless runner/CLI. |
| `src/world/world.{h,cpp}` | `World` data: heightmap, settlements (centre, radius, population, plaza, street graph nodes/edges, `guildHall[]`, `marketStalls[]`), buildings (`Building`: kind, structureId, spriteName, pos, rot, w/d/h, door, doorNode, stalls, `stallRes`, settlement), spatial hash `spatialAdd`/`buildingsNear`, `heightAt`, `buildingAt`, `paintMap` (PPM). |
| `src/world/worldgen.{h,cpp}` (~1700 lines) | Procedural island: noise heightmap, coastline, rivers (A\* carving), forests, A\* roads → settlements (1 city, 5 towns, port on the coast), plaza + street graph, house plots by wealth, guild halls & workplaces (spirals/rings around the plaza), villages with farms around them (§5h), market stalls ring (`max(foods+3, pop/320)`, foods first then goods; retries neighbouring angles/radii and logs a failed stall), granaries stocked with `initialFoodDays × pop`. Logs stage timings `[ 36%] Raising the land …`. |
| `src/sim/nobility.{h,cpp}`, `src/game/court_view.cpp` | Noble houses: who rules, taxes, duties, riots; the panel at the manor (§5e). |
| `src/sim/feud.{h,cpp}` | What the houses do to each other: war, prisoners, ransom, murder (§5e). |
| `src/sim/planning.{h,cpp}`, `src/game/planning_view.cpp` | Requests for buildings, lots, builders' work, the bank and its loans (§5g). |
| `src/sim/debts.{h,cpp}` | Small loans to villagers, the collectors' rounds, who loses home and trade (§5g-2). |
| `src/sim/grudges.{h,cpp}` | Quarrels between villagers, and what they refuse each other afterwards (§5g-3). |
| `src/world/{landforms,caves}.{h,cpp}`, `noise.h` | Plains, hills, mountains, river beds and gorges, road grades; caves (§5d). |
| `src/sim/comforts.{h,cpp}` | What laundry, housework, shaves and prayers do, and mourning (§5g-3). |
| `src/sim/expeditions.{h,cpp}`, `src/world/climbs.{h,cpp}`, `src/game/camp_view.cpp` | Adventurers' camps, the rock faces they climb, and how both are drawn (§5g-5). |
| `src/sim/goldfields.{h,cpp}`, `src/world/lodes.{h,cpp}`, `src/game/gold_view.cpp` | Gold: outcrops, scouts, caravans, carts, mints and bars, and how they are drawn (§5g-6). |
| `src/sim/mines.{h,cpp}` | Mines, quarries and clay pits that run out (§5g-7). |
| `src/game/fishing_view.cpp` | Boats, net racks and weirs; the crews are drawn by `WorldRenderer::drawCrews`. |
| `src/world/sightline.{h,cpp}`, `src/game/shade.{h,cpp}` | What can be seen from a place; the shade of mountains and clouds (§6b). |
| `src/game/cave_view.{h,cpp}`, `places.cpp` | Rock walls, mouths and mushrooms of caves; `--at PLACE`, `--hour`, `--shot` (§5d). |
| `src/game/ui.{h,cpp}` | Immediate-mode widgets in the game's pixel theme: `panel`, `panelTitle`, `button`, `label`, `labelf`, `bar`, `wrapText`, `dim`, theme colours `ui::th.*`. Widgets take real screen-space Rectangles; `App::draw*` overlays take `ScreenSize{w,h}`. |
| `src/game/sprites.{h,cpp}` | Billboards (smoke, bubbles) and the painted facade tiles. |
| `src/game/{lighting,lamps,figure,foliage}.{h,cpp}` | Sun, shadows and shared shader code; lanterns, candles and fires (§6a); animated people; plants (§6). |
| `src/game/render.{h,cpp}` | World renderer: terrain, water, sky, buildings and their insides, and the passes that draw them with people and plants (§6). |
| `src/game/app.{h,cpp}` (~1700 lines) | App shell: CLI options, editor screen, generation thread + progress, game loop, `updatePlayer` (walk/jump/collide, third-person orbit camera), `teleport`, modals (`Guild`, `Board`, `Map`, `Pause`, `Help`, `Market`), HUD (top-left status + hunger/meals, bottom-left NPC & guild cards, bottom-right market ticker, prompts), `interact()` (guild hall door → Guild panel, stall → Market panel), `stallNearPlayer()`, toasts, jobs-board modal (`drawBoardPanel`, `B` key), demo harness (`--demo`: a `demoStep_` state machine driving teleports + `shot(name)` 13 PNGs incl. `13_jobs_board.png`), `TRACE(...)` gated by `TEST_GOALS_TRACE`. Overlay helpers take `ScreenSize`. |
| `src/game/main.cpp` | entry point. |
| `tests/test_main.cpp` | Own CHECK/CHECK_EQ/TEST macros. Tests: xml_basics, goal_conditions, goal_interpreter, safe_atom_guards, rng_and_pool, assets_load, worldgen_invariants_and_determinism, worldgen_stalls, player_market, street_chats, indoor_routes_use_the_doors, crowd_walks_without_jumps, people_keep_their_distance, chat_freeze, police_beats, dine_out, lamplighters, jobs_board, economy_sustainability (30 days, slow), hot_reload, player_guild_progression. Uses `TEST_GOALS_DAYS`. |

## 4. The sim tick (order matters)

Minute-resolution clock: `minute_` counts from day 0 00:00, `kMinutesPerDay = 1440`.
`Sim::tick()` per minute:
1. `pollReload()` (hot reload of XML rules).
2. Snapshot market stocks, then each villager's minute in parallel, in chunks of 48: `notice`, `Minds::think`, `act` (docs/GPU.md).
3. Merge per-worker `ThreadDelta` (stock, production, consumption, coin, tax, treasury, order, promotions, deaths…).
4. Day rollover at `minute_ % 1440 == 0`: `finishDay()` → `DayStats` (pop, hunger, health, prod/cons, coin, order, meals, promos, deaths), treasury/tax settlement, births/immigration hooks.
   The steps after it that go over all villagers look for the few they concern with `Sim::sift` (all threads, nothing changed but that villager) and then change things one after the other, in the villagers' order, so the island is the same at every thread count. Scratch buffers there are `static thread_local`, never plain `static`: the tests run two islands in one program.
5. `streetChats(m)` — pairs acquaintances within 3.2 m: walkers on the move **and** people standing on the plaza/tavern; sets `chatUntil = m + 4..8`, `chatWith`, `chatYaw`, +belonging/+purpose.
6. `player.hunger += 100 / 1440`; `minute_++`.

A villager's minute, in order: (1) cooldown/busy housekeeping → (2) `fillPercepts` + **commuter widening**: `PA_is_shift` becomes true 35 min before the real shift (`inShift(a, ((m+35)/60)%24)`) so people leave home on time → then `Minds::think` (src/sim/think.inl): (3) goals from needs (Maslow: only the lowest level with a deficit injects goals; pre-emption drops higher goals) → (4) percept rules → beliefs, then goal rules, then program lines → external verbs, which `act` executes in order → (5) `execVerb` (many verbs gated on `a.loc`: eat only at `LOC_home`, buy only at `LOC_plaza`/stall, train in guild, drink at home/work/well/tavern, eat_out at tavern 2 coins…; a meal is `mealFoodUnits` food units whether at home or at the tavern) → (6) movement: if `a.chatUntil > m` the walker freezes, faces the partner and shows `ACT_social`, else `advanceMovement` (waypoint following, arrival sets `loc = moveTo`, keeps `locBuilding` for stalls, then **arrival scatter** along the building frontage ±`min(w,14)/2+0.6`, ±1.3 m depth) → (7) patrol: patrolling police (`patrolDuty && isShift`) tick `policePatrolTick` and `startPatrolLeg` whenever idle. `startMove` clears `chatUntil/chatWith` for a standing agent (`!a.moving`) before plotting the route, so a plaza chatter sent to work never freezes mid-street.

**Room for visitors.** `go(guild|tavern|temple|plaza)` goes through `Sim::visit`, which only asks; `admitVisitors` answers after the parallel phase, in one thread, against `visitorLimit(building)` (3 m² of the front room each) or `squareLimit(town)`. Who is let in sets off a minute later; who is not gets the percept `no_room(place)` for 30 to 60 minutes. A visit to the guild hall ends after two hours, once a day. Those at `LOC_work` or `LOC_home` never ask but count as people inside. New verbs that send people to a public place must go through `visit` too. Free time is the goal `unwind` (`common/rules.xml`); `Sim::outing` picks where each 90 minutes are spent.

`advanceMovement` arrival rules: home/work → `locBuilding = homeB/workB`; plaza/market keep the stall when `moveBuilding >= 0`; `LOC_guild/tavern/healer/temple/well` keep the building; scatter is skipped for plaza/market.

Spawns: populations `share` per job (`assets/jobs/*.xml`); `a.rng` seeded per agent; `patrolDuty = job=="police" && rng < 0.68`; larder starts ~2.2–3.8 food units; coin ~180.

## 5. XML asset model (all hot-reloadable)

* `assets/jobs/NN_*.xml` — `<job id name colour share wage civic description>`; `<guild id name join-fee commission-item/qty/standing hall-sprite>` + `<ranks><rank name standing fee skill requires-structure/>`; `<structures><structure id name sprite width depth height capacity cost-coin cost-wood cost-iron guild-hall min-rank>`; `<occupations>` (§5a); optional `<board><posting id title item qty reward-coin reward-standing min-rank description/>` — jobs-board notices, trade goods only (food items are rejected by the loader, since bought food becomes a satchel meal).
  A `<job>` file is a **guild**: 42 of them, 35 in `assets/jobs/` and 7 in `assets/jobs/underworld/` (`underworld="true"`). `agent="townsfolk"` / `"underworld"` picks a shared GOAL program when the guild has none of its own; `appointed="true"` means nobody drifts in or out (government, army, police, fire).
* `assets/agents/<job>.xml` — `<agent id job label>` with `<knowledge><fact>` (documentation only; `K(atom)` exists for plain atoms but no shipped rule uses it — see `assets/agents/README.md`), `<percept-rules>`, `<rules>`, `<program>` each including `../common/*.xml` and adding job lines (socialise at plaza, train in guild, request_advance).
* `assets/common/percept_rules.xml` — agent state → percepts (`P(...)`) → beliefs (`B`: `at_home`, `at_work`, `at_tavern`, `larder_ok` (≥2.6 on, <2.0 off), `on_shift`, `night` …).
* `assets/common/rules.xml` — goal management (adopt/drop `work` on shift, `buy_food` when `not larder_ok`, `dine_out` when hungry & stocked & coin ≥ 3 & 11:00–21:00, `sleep`, `socialize`, `train`, …).
* `assets/common/program.xml` — action selection: sleep/rest/warm → drink → buy_food (go market / buy) → **dine_out (eat_out at tavern, else go tavern)** → eat (at home; go home) → socialize → … → work (at work / go work) → idle. Role files prepend their lines.
* `assets/economy/economy.xml` — resources, foods, prices, nutrition, `initialShare`, buy-target, larder cap, meal size, relief, tax, wages, order. Food accounting is in food units: production books `qty * nutrition`, `doEat` books `mealFoodUnits`, and `eat_out` consumes `mealFoodUnits / nutrition` items and books `mealFoodUnits`.
* `assets/needs/maslow.xml` — 5 levels × needs (hunger, thirst, fatigue, warmth, health | security | belonging | esteem | purpose) with thresholds and `<goal>` mappings (belonging→socialize, esteem→train/advance_guild, purpose→study/explore).
* `assets/params/default.xml` — worldgen params: seed 20260214, size 1088, cell 35 m, 1 city (pop 4200) + 5 towns (950–1550), island-radius 0.93, coast-roughness 0.55, mountains 0.6, forest 0.45, farm-belt 0.6, rivers 6 (width 2.2), road-network 0.7, min-town-spacing 0.13, initial-food-days 40, initial-goods-days 60. The editor edits these live and can save a params XML.

### 5a. Trades, tools and the market

* **Occupation** = the job a villager holds (`Agent::occ` → `Jobs::occs`); **JobDef** = the guild (`Agent::job`). No limit on either.
  `<occupation id name at headcount tool inputs outputs shift loot aka/>`: quantities are per 8-hour day; `headcount` is relative within the guild (the shipped files use people per 1000 residents at the start), the guild's `share` sets its part of the population.
* Where a trade is done: `site` (its buildings, the best first), `at` (without one: home, market, street, water, forest, gate, road, wilds, doors, ...), `gear` (a still or a loom at home), `later` (from eleven o'clock). `Agent::workAt`/`workB` say where somebody works now. Guild halls only hold 1-4 seniors a day (`hallDay`). See `docs/PROFESSIONS.md`; `--places` prints it all.
* `at`: `water/forest/market/street` workers have `workB == -1` and a `pitch` (`choosePitch`); home workers have `workB == homeB`.
* `shift`: `day` 8–16, `early` 5–13, `late` 13–21, `night` 19–3, `rota` (three shifts), `lamps` 17–23 and 4–10 (the lamplighters).
* **Tools**: a resource with `tool-days`. `Agent::toolWear` rises while working; at 1 the work goes at 35 % until a new one is bought.
* **Wants**: a resource with `life-days` and `want` (share of people who use it). `Agent::wear[]` runs down each night (`wearOut`); at 0 it counts as demand and is bought on the next market trip (`doShop`). `category="service"` perishes; `larder` feeds the pantry.
* **Each night** (`finishDay`): `settlePrices` (price multiplier 0.4–3 from demand average against stock; food against the granary target), `tradeBetweenTowns` (needs `haulage`), `changeTrades` (a few villagers move to better-paying trades; the last of a craft in the city stays; farmers leave only in October and November, and few do).
* **Goods** (`src/sim/goods.{h,cpp}`): each maker keeps materials and unsold wares in `Agent::store`, which lies in the building `storeB`; the store of a workshop is the sum (`Sim::storeOf`, `storeLevels` for how full it looks).
  `doWork` takes inputs from the store and puts wares into it, and pays makers nothing; with 8 days of wares unsold (farms 40) they stop. Services go to the market's stock and are shared out at night by hours offered.
* **Things to be seen** (`src/sim/belongings.{h,cpp}`): there is no second list. `belongings::lookInto(sim, buildings)` works out from `Agent::wear`, `Agent::store`, the purse and `marketStock`
  what lies in a building or on a stall, and where: on shelves, tables and walls, in chests, under tables. A place is kept for what is worn out, sold or away, so nothing else moves when one thing goes.
  `belongings::take` removes one thing from its owner and from sight (nobody calls it in the game yet; it is there for burglars). `Agent::bought` is what somebody carries home from the market; it lies at home when they are there.
  Where a good is kept: `places()` in belongings.cpp. What it looks like: `looks()` in `src/game/wares.cpp` (boxes, rods and balls in the colours of `Dye`; the same shape on the shelf and in the hand). A new resource
  without an entry goes on a shelf as a small crate. The renderer keeps one mesh per building near the player (`goods_`, `refreshGoods`), looks once a game minute and rebuilds a mesh only when `Inside::look` changed, two a frame at most.
  Written contracts come from `Contracts::lyingIn`: private copies in the owner's chest, records on the shelves of the office, a book on its desk or table. `take` on one calls `Contracts::lose`.
  Other halls and offices where nobody keeps goods have bare shelves.
* **Things to point at** (`src/game/items_view.cpp`): `WorldRenderer::itemAt` finds the thing in the middle of the screen (or under a free mouse) within reach, by a box round its shape. The card shows name, worth, weight, condition and whose it is.
  `Sim::playerTake`, `playerPutBack` and `playerBuyThing` are the only ways the player moves things; what is carried is in `Player::taken`, with the place it came from and whether it was stolen. Things bought go to `Player::goods` and `meals` as before.
  `belongings::ownerOf` says whose a thing is and `mayTake(sim, person, building, thing)` who may help themselves: the owner, the family under the same roof, and in a workshop whoever keeps wares there. Whoever else takes it steals it.
  `belongings::putBack` undoes `take` exactly, or refuses when the owner has got another. Buying from a workshop needs somebody at work there (`Sim::sellerOf`), and the maker gets the coin.
  Weight is `weight` (kg) in `economy.xml`; nobody picks up more once they carry `playerStrength()`, 40 kg or 55 with a backpack. `--at item:kitchen` (`item:stall`, `item:shelf:PLACE`) points at something, `--at pack` shows the bag.
* **Orders**: `placeOrders` (hourly, 6 to 16) orders whatever would not last a day, from the nearest maker who has it at 95 % of the price, else from the market. A free porter or the buyer fetches it (`Agent::fetching`, `LOC_errand`, `runOrders` each minute). The buyer's coin is set aside with the order and the seller gets it at the pickup. `settleOrders` closes what is open at midnight.
* **Where raw materials come from**: hay and hens from the farms (`Farm::stack`, `hens`), charcoal from the colliers, who buy the wood for it, bark from the woodcutters and tar and ash from the colliers (`leaves`, for tanners, boats and nets, and soap), mussels for bait from the fruiterers, gems from miners' lucky finds, wild food from the fruiterers and from the poor themselves (`src/sim/foraging.{h,cpp}`). Dealers only sell what they bought. How to write all this down in XML is in `docs/PROFESSIONS.md`.
* `Occupation::inputs` is not the whole story any more: a task can have its own (`Sim::inputsOf`, `outputsOf`), and an input can have alternatives (`daysIn` counts them all). `Occupation::wares` is everything somebody may ever sell.
* **At night** `sellToMarket`: the stallkeepers buy from makers at 88 % up to 20 days of demand (food: 1.1 x the granary target), and for towns that are short. Farm hands of one farm share their corn.
* **Food** (`economy.xml`, `goods.cpp`): `raw` food (corn) comes last in `Economy::foods()`; people boil it only when the stalls have nothing else. Taverns take from `dishes()`, which has pies, cheese, poultry and salt fish as well, and cook corn last of all.
  `keeps` is the days until a ware goes off. `Sim::spoil` runs each night: whatever is more than `keeps` days of demand is too old, and half of it is thrown away. For food, demand is at least the town's usual share of it (`Economy::dietShare`): with recent sales alone, a dear food sold less, rotted for it and got dearer still, until a small island had no vegetables. A market short of coin pays for food before other wares. Prices and orders aim at shorter stores for such wares (`marketDays`, `foodTarget`).
  `assize` marks flour and bread, whose price follows the corn, and the trades that make them: the margin is too thin for them to pay for a day's corn themselves, so it is advanced (`advanceCorn`) and does not count as spent or earned.
  Nothing that is milled, baked, salted or curdled may weigh more in food than what went in; the test is `food_is_not_made_of_nothing`.
* **Barrels**: `cask` is the barrels to one unit of ale, beer or salt fish. What is used up adds to `Settlement::empties`, and `Sim::returnBarrels` shares them out at night among brewers and salters, less the 8 % that are past use. Coopers make up for those.
* `test_goals_sim` prints lines that start with "Food:" and "thrown away:": corn eaten for want of bread, what went off, and barrels.
* **Nobody starves in silence**: makers without coin get materials from the guild chest, then on the slate from the stallkeepers (`Agent::slate`, paid off with 40 % of every sale); they eat their own unsold food; a town with coin to spare gives alms at night; and the broke look for another trade sooner (`changeTrades`).
* **Town posts** (`Sim::salaried`) are paid by the treasury: guild `wage` x `post-pay` (`fullWage`), of which the town pays the part it can afford (`postWage`). `Sim::budget`
  sets `Settlement::payPart` every night: what usually comes in, and a thirtieth of what is in the chest beyond that, but never more than the chest holds. With an empty chest nobody is paid.
  Before this, towns went on paying, and by day 60 people held some 160 000 coins that were only balanced by the treasuries' debts.
  People with more than 14 coins replace their things sooner (`wearOut`), which is how that coin gets back to the makers.
* **Lost crafts**: of the 16 trades somebody thinks of in `changeTrades`, one is a craft that nobody on the island follows any more, if there is any; and the last of a craft anywhere keeps to it unless they are broke.
* **Leaving the land**: farmers give up only in October and November. While every town has 80 % of its first granary and those who stay grow 10 % more than is asked for, they go as easily as others (`kSafeGranary` and `kSparedHands` in `changeTrades`); otherwise hardly.
* **Crime**: `loot` is about what one robbery brings, and it is always somebody's coin (`Thefts::stalk` and `rob`, see "Stealing and those who see it"). Crime lowers order; the watch raises it with diminishing returns.
* **The guild's purse** (`Planning::purses`; the treasury for an `appointed` guild): the player's joining and promotion fees go into it (`toGuild`), and wages and rewards come out of it (`fromGuild`). The town makes up what is missing with at most a tenth of its treasury, but not for the underworld. What the player hands in is put on the stalls for the guild (`guildSells`), and a shift makes real wares out of real materials (`shiftMakes`).
* Each occupation is dressed by `NpcLook` / `FigureRenderer::setLooks`: guild colour, dress from a hash of the id, tool from `buildTool`.
* See it: `./build/test_goals_sim.exe --days 60 --quiet --market` prints price, stock, demand and output per ware and workers per trade; `--jobs` lists every trade.
* Adding or removing trades or resources needs a restart; changing their numbers hot-reloads.
* **Livestock** (`src/sim/livestock.{h,cpp}`): `Sim::livestock.herds` holds every animal (`Beast`). A herd belongs to one keeper, somebody whose trade has `herd="cattle|sheep|goats"` in `05_farm.xml`; what that trade lists as `outputs` only tells the planner how many keepers are wanted, the goods themselves come from the animals. `Livestock::night` puts the day's milk on the herd (`Herd::milk`), and does shearing (June and July), births (the first 20 days of the year), losses, and `assign`, which finds a keeper among the farmers for a herd that lost its own. After `kGoesWild` nights without one (a small town can run out of farmers) `goWild` moves the herd to `Livestock::wild`: no farm, no market, drawn like the others, wandering a little every night. `changeTrades` never hands out these trades.
  A herd is of one kind and has to look it: `setWorkplace` sends keepers of different kinds to different farms, `giveFarmSpots` keeps the pastures of different kinds `kHerdsApart` from each other, and `placeOfHerd` gives herds in the yard sides of their own, away from another kind next door. The test is `herds_are_of_one_kind`.
* **To the butcher**: `placeDrives` (hourly, 6 to 15 o'clock) lets the butchers of one building share the price of a beast, `runDrives` sends a drover or one of them for it (`LOC_errand`), the keeper is paid on leaving, and the units of `livestock` go to the buyers' stores on arrival. A cow is 8 units, a calf 3, a sheep or a goat 2.
* **Hides and skins**: the hide comes off in `arriveWith`, by the kind of beast (`Recipe::Item::given`: the butcher's work does not make it): `hides` of cattle, `skins` of sheep and goats (and of the hunter's deer), `calfskins`. A third of the bull calves go young (`Livestock::vealAge`, at 20 to 105 days).
* **What dies on the farm**: `Livestock::night` gives the keeper its skin (`Livestock::skinOf`), and the owner of a horse that dies in town is paid for its hide. Nobody eats the meat.
* **Bones and feathers** are `leaves` of butchers and poulterers. Bones go to necromancers, and to paternosters, hafters and sellers of false relics in place of horn or wood. Feathermongers only deal in the poulterers' feathers.
* **Hunting** (`src/sim/hunting.{h,cpp}`, `Sim::hunting`): every wild family on the island is a `Den`, and `gone` says who of it has been killed. `wild::Wildlife` brings the dens round the player to life from this list and writes down whom the player or a villager kills,
  so there is one count for everybody. Trades with `hunts="true"` stand at a den (`giveGround`, from `choosePitch`); `doWork` only notes the work (`Agent::stalked`) and `Hunting::minute` decides, on the main thread, whether it was a hit. An animal near the player that a hunter shoots falls where it stands.
  Hunters spare the last of a family, poachers do not. `back` in `kGame` is how fast a den recovers. `test_goals_sim` prints a line that starts with "Game:".
* **Horses** (`src/sim/stables.{h,cpp}`): on the farm they are a herd like the others (`SK_horses`, keeper `horse_breeder`), but `placeDrives` and the rustlers leave them alone. `Stables::restock` (hourly) sends a dealer (whoever *resells* `horses`: corsour, horsemonger) out for grown ones as a `Drive` without a fee; `arriveWith` hands them to `Stables::bought`. From then on each is a `Horse` in `Sim::stables.all` with an owner (`Agent::horse` holds its `Beast::id`), a building where it stands, shoes, harness and `care`. `horses` therefore are never in a store or on the market's shelves; `onOffer` tells `sellToMarket` how many are for sale, for the price.
  * Who needs one: `Occupation::horse`, which is set for everybody whose `tool` is `carts` or `horses`, or by `horse="true"` (lord, noble, house knight; the house's coffer pays). `customers` (hourly) lets them buy the best value from a dealer as an `Order` with `horse` set, on foot in their own town, else ridden over in the evening (`Horse::arrives`).
  * `Stables::night`: old age (from `kOld` days) and hunger, owners who died or changed trade (`toDealer`), horses a dealer has too many of or cannot feed (`toGrass`: back to a herd of mares, which stops foaling when it is full), then for each horse a day of `livery` (a service made of hay by grooms and palfreymen, paid like any other service through `serviceCoin_`) or else 0.7 hay at home, and shoes (`farriery`) and harness (`saddlery`) after their `life` in `economy.xml`. `refit` sets `Agent::pull`, the factor on the work of the owner, and `toolWear` for trades whose tool is the horse itself.
  * To see them: `src/game/horse_view.cpp`. `Stables::with` says who has a horse with them out of doors (then it is drawn behind their body, before a cart if `carts` are their tool), `standsAt` where it stands otherwise. Trades that stand on the market leave theirs in the stable.
  hides → tanner → `tanned` → currier → `leather` for shoes, saddles and belts. skins → fellmonger → `pelts` (and wool) → tawyers → `white_leather` for gloves, purses and hose, or → parchment maker → `parchment`. calfskins → parchment maker → `vellum` for limners and scribes. Skinners and tawyers of furs take skins with the wool on.
* **Old clothes and paper** (`src/sim/clothes.*`): `wearOut` brings `garments` to 0, `doShop` buys new ones or, for want of coin, `ResourceDef::second` (`old_clothes`, which nobody wants for their own sake).
  `Clothes::renew` puts the old ones into `Agent::bundle` as `cast_offs` (can be mended) or `rags`. It runs in the parallel part of the tick and touches nobody else; `minute` hands bundles to the dealers, `night` sends to the market what no dealer took.
  Demand is counted when clothes wear out, for the kind they can pay for then, and again in `doShop` if they end up with the other kind (`Agent::looksForSecond`); otherwise tailors look less wanted than they are.
  rags → papermaker (one post in the city, at the `paper_mill`) → `paper`, which scriveners, court-hand writers, clerks, filazers and printers take instead of parchment. Contracts, books by hand and the lawyers stay with parchment and vellum. The island uses 5 to 15 sheets a day, work for one to three people.
* **Cloth**: weavers → `grey_cloth` ("Raw Cloth") → fuller → `fulled_cloth` → shearman, tenter, friser, calender, clothworker → `cloth` ("Plain Cloth"), or → dyer → `dyed_cloth`. One in, one out at each step; the test `cloth_is_fulled_and_then_dyed` checks it.
  Tailors make `garments` of the one and `dyed_garments` of the other. Dyers take `dyestuff` from the ship or three times as much `dye_plants` from the woad growers.
  The flax growers' `linseed_oil` is a kind of `fish_oil`, and the lanterns burn whichever is cheaper (`Sim::fillLantern`).
* **Scrap**: `ResourceDef::scrap` is what is left of a worn-out thing. `Clothes::leave` puts it into `Agent::bundle` when they get another (`renew`), or when a tool (`doWork`, `Dairy`) or armour (`Arms::night`) is worn through. A dealer takes what they have room for, and the rest waits for the next one or goes to the market after two days.
* **Belongings that pass on** (`src/sim/heirlooms.*`): `Heirlooms::leave` takes everything off the dead (`strip`: wants, tool, gear; not what belongs to the post, see `Arms`), gives it to the family who lacks it, puts some by for the young (`kept`, by person) and sells the rest to the dealers in used things (`dealers`, by town). They are not seen in the world yet. `settle` is the only place where a new villager gets belongings, called by `takeSlot`; what they lack stays at 0, and `Agent::hopes` holds it back from the demand of the market until they can pay for it, or every new villager would ask for 30 things at once. `pack` is for movers: call it before `vacate` for anybody who lives on. `needed="true"` on a resource stops the trades that have it as their tool, so whatever changes trades by itself asks `toolToHand` first. At the start of a world everybody still has belongings from nowhere.
* **The pits**: `soak-days="10"` on the tanner. What is made lies in `Agent::pits` until `Sim::liftPits` puts it into the store ten nights later. The world begins with full pits. Somebody new to the trade gets more on the slate, and waits as long before looking for another.
  Brewers (4 days, beer 8), maltsters (6), vintners (25), cheesemongers (15, cheese only), salters (10), colliers (4) and parchment makers (6) wait as well. `Recipe::Item::soaks` says which output does. A day's work for such a guild (`Sim::shiftMakes`) goes into the vat of a member, who pays for it.
* **Cellars** (`src/sim/cellars.{h,cpp}`, `Sim::cellars`): garden crops, flax, hemp, woad, hops, hay, osiers, honey and wax come in only in their months (`lays-up` of a task) and go into a store for each town and trade (`Occupation::keeps`). `Cellars::night`, before `sellToMarket`, lays up the day's pickings (`Agent::picked`), lets some rot, keeps seed back, sows, and hands each grower what they sell tomorrow, so that it lasts until the next harvest. The world begins, and `skipToDay` goes on, with stores as full as they usually are on that day (`settle`).
* **Water for the vats** (`water`, `Sim::carriesWater`): bought from the market, or fetched from the nearest well or shore (`findWells`), which costs working time.
* **A fire to cook on**: `Hearths::countMeals` adds to the fuel each home burns by the meals cooked there (`kCooking`; the pace for warmth went down by as much, so that the year's wood stays about the same). A meal from a cold hearth fills 0.85 as much. Taverns burn 0.03 wood for each cooked meal from the market's store and serve bread and cheese without it.
* **Bare patches** (`patch`, `regrows`; `Foraging::taken_`): gatherers go on to another place when theirs is nearly bare.
* **Side work**: `<side inputs outputs share>` in an occupation is finer work done instead of the usual whenever the materials are there. They buy a day's worth once the last is sold and the price is fair. `share` is only an average for whoever plans ahead (`Recipe::Item::side`).
* **Milk** (`src/sim/dairy.{h,cpp}`, `Sim::dairy`): `StockDef::milk` is what each breeding female gives a day, the one number to balance. Occupations with
  `dairy="milks"` (dairymaids) and `dairy="delivers"` (milkmen) are run by `Dairy::minute`, not by `doWork`; `Agent::fetching` is set while they are out.
  `shareHerds` gives each maid about `kAnimals` beasts near her farm at five in the morning. She pays the keeper `kFee` of the price, in milk if she has no coin, and owns the rest.
  Milk that nobody came for by the night is lost (`Tally::spilt`). The maids sell to cheesemongers, milkmen and, at night, the market.
  Buyers go to the maid with most milk, not to the nearest: otherwise the same few sell everything and the others have to live on poor relief. What is not sold turns sour, a tenth of it a night.
* **Milk rounds**: a `Dairy::Round` has up to `kRegulars` homes and outlives its milkman; `Dairy::night` finds the next one. He fills his can at one to three farms, tops up everybody
  in the house who drinks milk (`Agent::wear`) for `kDoorPrice` times the market's price, then knocks at the nearest doors that are on nobody's round, and again from four o'clock, when people are home.
  Villages have no milkman and buy at the market. `changeTrades` never hands out either trade: `Dairy::night` hires maids from the farmers' families by the size of the herds, but none from farms of fewer than `kFarmKeeps` and, while three quarters of them are there, none during the harvest, and milkmen by the number of homes.
  The player's own door is not knocked at yet. `test_goals_sim --days N` prints a summary that starts with "Milk:".
* **What one sees** (`src/wild/herds.{h,cpp}`): `Sim::placeOfHerd` is the middle of a herd. A drover's `Body` walks much slower than the agent in the simulation, so sold beasts stay with that body as a `Party` until it gets in at a door, long after the `Drive` is over.
* **The spice ship** (`src/sim/harbour.{h,cpp}`, `Sim::harbour`): a resource with `import="true"` (spices, dyestuffs, silk) comes with her and from nowhere else, about every seven days, later if the sea is rough.
  She sights the port at 5:30, sells from 8 to 15 o'clock and sails the next day at 11. Her cargo is what the island is short of (`neededOf`: 15 days of use, plus half a week, less what lies in every store), and at least two fifths of what it uses in a week.
  Dealers (`Occupation::imports`: pepperers, spicers, dealers in cloth and silk) pay `dock-price` of the market price; those of the port fetch it themselves (`Order::ship`), the others get it by cart (`Harbour::loads`).
  What they lack the stallkeepers advance (`Agent::slate`). Of a sale only the margin counts as earned, the rest goes back to the slate first (`Sim::takeFor`).
  The takings are spent in the port: harbour dues to the treasury, unloading, the taverns, repairs and stores (`<ship>` in `economy.xml`); only `profit` leaves the island.
* **Smuggling**: `contraband` comes in three kinds (spice, silk, wine) and is an import like the others, with `untaxed="true"`. `Harbour::sell(..., untaxed)` runs from 21 to 23 o'clock for the smugglers and moonrakers, who are ordinary dealers in it, at `run-price`. `Harbour::undeclared` is left out of the harbour dues, and the tidings do not mention it. The black marketeers turn each kind into the honest ware it is (`contraband` into `spices` and so on), which is the only use there is for it; households do not buy it. The loader lets a trade put out an import it does not deal in only if it uses something untaxed. As the smugglers' trade has no wares but resold ones, `changeTrades` judges it by the margin (`costOf`, `dealt`).
* **Clipping**: `Occupation::clips` is coins per unit of silver, read off the moneyer's recipe. The coins leave the tills of the market (`Harbour::Tally::clipped`), so they are missing in `coinOnIsland` and the mint strikes them anew. A test that adds up coin has to count them.
* **Mending**: the service `repairs` is only bought when `Sim::toMend` finds something half worn that is worth more than the price; `mend` adds `ResourceDef::mend` of a new one's life, once (`Agent::mended`, `toolMended`). The other services still have no effect.
* **The mint**: `Harbour::coinage` is the coin there was at the start. Each night the moneyers get a `quota`: what is missing, spread over seven days and over all of them. They strike it from `silver` straight into their purses.
  `coinage` is never sold. So coin holds steady without a limit on anybody's purse; `test_goals_sim` prints lines that start with "Spice ship:" and "Mint:", and the test `coins_hold_steady_over_a_year` watches it.
* **Peppers**: grown by pepper growers (`05_farm.xml`: sown in March under cover, picked from August to October), ground to `red_pepper` by pepperers as side work, used by cooks and at home in place of spices.
* **At the dock**: `World::pierLength` says how far out a ship floats; the pier is drawn with the dock (`render.cpp`), the ship, her cargo and her crew each frame (`App::drawFishing`, `WorldRenderer::drawSailors`). `--at ship` goes to the day of her next visit.

### 5b. Streets and rooms

* `src/world/town.*`: `planStreets` makes the lanes, blocks, frontages, square and walking graph (node 0 = the middle of
  the square); `Settlement::hop[from * n + to]` is the next node on the shortest way. `finishBuilding` sets the floor
  height, rooms, partitions and furniture, and `clearTheWay` removes furniture until every room can be walked into.
* Buildings are placed on frontages by `placeOnStreet` in worldgen. Building frame: u along the front, v towards the
  street, front door at (0, +d/2); use `toWorld` / `toLocal`.
* `World::groundAt` is what one stands on (floor indoors, ground outside), `blocked` is collision, `insideOf` finds the
  building and room.
* `Agent::room` (-1 = outdoors) and `lying` are set by `Sim::placeIndoors`. People appear in rooms; they do not walk
  between them, because one tick is a minute. Their bodies (`Crowd`) do walk, along `World::indoorRoute`.
* Two floors: everything with rooms has a floor 0 and a floor 1 joined by one straight flight (`Building::stairs`) along
  a side wall of the front room. `Room::floor` and `Partition::floor` say where things are; `floorLevel`, `ceilingHeight`
  and `wallTop` give the heights. Without an inside, and so without stairs: market stalls, wells, cisterns, docks, training
  yards, the lighthouse, windmills and ships.
* A position is `(x, y)` plus a floor (`Player`, `Body`, `Fighter`, `Fallen`; `Sim::floorOf` for an agent). Whoever moves
  something calls `World::floorAt(x, y, floor)` afterwards: the floor changes halfway up the flight. `groundAt`, `blocked`,
  `insideOf` and `clearLine` all take the floor, and leaving it out means the ground floor. Anything that picks a target by
  distance must also compare floors.
* Sleep lasts until daybreak. It used to be dropped and adopted again every minute once somebody was rested, which sent
  half the town back and forth all night. That was also when people shopped, so the `shop` goal (percept `errand`) now
  sends them to market after work.
* Farmers work to a calendar and pay no heed to the stores; see `docs/PROFESSIONS.md`, which is also the recipe for giving
  other trades a working year. Taverns cook what is cheapest, as people do at home, which keeps the foods in balance.
* Renderer: `streets_` (paving), `zones_` (outsides, split below 65k vertices), `near_` (insides within 36 m and shut doors
  beyond, rebuilt every 4 m). `DrawMesh` unbinds the shader: enable it again before setting a uniform.
* Upper rooms, and the people and lamps in them, are drawn only for a camera in the building or within about 9 m of it
  (`upstairsShown`). Windows glow by floor: `Lamps::buildingTag(building, floor)`.
* The windows are painted on, so the front door is the only way to see into a house or out of one. `drawWorld` leaves out
  people who cannot be seen through it, nor their shadows (`world/doorway.h`). Give a house another opening, such as a
  real window, and this has to learn of it.
* `paintMap(w, rgb, true)` colours the 3D ground; without `ground` it is the island map with roofs on it.

### 5d. Families

* `src/sim/family.*` (`Sim::families`) knows people, not agents: a `Person` for everybody who lives or has lived, with parents,
  spouse, children, looks, and birth in years of `Families::now()`. Numbers are in `assets/family/family.xml` (hot-reloads);
  `days-per-year` 4 is the pace of life and does not touch the seasons.
* `PersonId` is for good. An agent index is not: `Sim::fillPlaces` gives the slot of somebody dead to a grown child from the
  next night on. Store `Agent::person` to remember someone. Agents stay grouped by town, so moving town means changing slot (a prisoner is the exception, see Nobles).
* `Families::found` plays 120 years before the game starts; `Sim::foundFamilies` then moves those families into the homes and
  gives them the trades that `spawnAgents` handed out. Trades named for men or women, and vows, are in `Occupation::sex` / `celibate`.
* `Sim::familyNight` (`src/sim/bloodlines.cpp`) runs first in `finishDay`: deaths, estates (a third to the widow, the rest to the
  children), births, weddings, homes, new villagers. `families.news()` lists what happened that night.
* Births follow the room in a town (`room` in `Families::pass`), so the number of people stays near the number of places.
* Children under 14 have no agent. `Children` (`src/sim/children.*`, owned by `Crowd`) shows those of three and older whose home is
  within 110 m of the player: from about 7 to 19 they play near their door, six at most together, and go in at noon and at dusk. It only
  reads the simulation. `Sim::feedChildren` takes their food from the fullest larder at home each night (`child-food`), but never
  a grown villager's last meal. On a small island they eat 8 % of the food, and stores stayed near 50 days for 150 days.
  They cannot be talked to or fought yet; `T` shows their family tree. In bed at night they are not drawn.
  A child who takes up a parent's trade starts with 60 % of that parent's skill. Without this, food stores end lower.
* **Noble houses are families.** `Person::house` is the house somebody belongs to; whoever has one and an agent is a `lord` or
  `noble` of that town. `Sim::chooseHouse` picks one family per town when the world is made. `Nobility::heir` finds the next ruler
  in the family tree; children, brothers and sisters are called back from common trades and other towns (`joinHouse`). `Sim::nobleNight` marries the houses to each other;
  younger children without a place, or who marry a commoner, leave the house (`leaveHouse`). `Seat::person` is the ruler for life.
* **The player** is `Player::person`, a man of 22 without an agent, in no town's list, who ages but does not die.
  `Sim::playerPropose` has the terms of a wedding; the talk panel offers it once their family has been asked about. A noble
  wife brings the player into her house (`Person::house`, `Player::nobleOf`), and the children too. A player who is raised or
  takes a seat brings wife and children along (`Sim::playerJoinsHouse`).
* Tests: `family_model`, `families_and_villagers`, `noble_houses_are_families`, `the_player_marries`, `children_play_in_the_streets`. The tree on screen is
  `src/game/family_view.cpp`, demo shots `26_family_tree`, `27_your_family` and `28_children`.

### 5c. Conversations

* `assets/dialogue/villagers.xml`: every line, by section, with the conditions it needs (listed at the top of the file).
  Hot-reloads. `Dialogue::load` rejects unknown sections, conditions and placeholders, naming the line; unknown guilds are logged.
* `src/sim/dialogue.cpp`: `Sim::startTalk` / `talkChoose` / `endTalk` run a `Conversation` without any graphics, so tests can
  hold one. `talkTags` collects the facts lines may ask for; `rumour` tells only things that are true at that moment.
* Reach, camera and marks use the villager's `Body` (what one sees), not `Agent::x, y`. The villager is held by `chatUntil` /
  `chatYaw` with `chatWith` 0, which `Crowd` obeys too, and the world is paused while the panel is open.
* `Player::errand` is the one favour in hand. Its reward leaves the giver's purse on agreement and goes back if it lapses.
* The tuning (reach, discount, rewards, days allowed) is a set of first guesses: constants in `dialogue.cpp`, `errandFrom`.
* `src/game/talk.cpp`: panel, camera, mark over the villager, errand line and map mark. Demo shot `21_talk`.

### 5e. Nobles

* `assets/jobs/36_nobility.xml` is a closed guild (`closed="true"`: nobody joins it, promotion and the jobs board do not
  apply). Its posts are filled by number, not by share: `per-town` / `per-city` in the occupation. They come out of the
  commonest trades, so the population of a world does not change. The manor is the guild's hall.
* `src/sim/nobility.*`: `Sim::nobility` holds one `House` and one `Seat` per settlement; the city's seat is the crown.
  `minute` sends the household to its duties (court 8-11, market 11-13, a guild hall 13-15), `night` runs in `finishDay`
  before the prices: tax, upkeep, justice, extra watch, alms, buying food, feasts, a decree a week, loyalty and riots.
* The tax is a part of what each villager has put by above 15 coins. It replaced the flat poll tax. 70 % goes to
  the town's treasury and 30 % to the house (`house-share`). `tax-level` scales what lords ask for, the steps they move in and what people put up with; it is 2, twice the first rates. All rates are first guesses, in `assets/nobility/houses.xml` (hot-reloaded).
* A lord's temper (`character`: greed, mercy, valour) is a hash of the person, so it needs no storage.
* When a lord dies their heir follows (`Nobility::heir`, §5d), by family tree, then whoever else was taken into the house;
  with none left the seat is free (`rulerOf` is -1). Heirs held prisoner are passed over, but keep the house from dying out.
* The player asks for things through the conversation (`TalkAct::Petition`), once in 3 days; promises hold 14 days.
* `src/game/court_view.cpp`: the panel at the manor door and the news. `Building::livery` dyes banners and clothes.
  `test_goals --manor` starts at the manor; the headless runner prints the state of every house after a run.
* `src/sim/feud.*` (`Sim::feuds`): grudges, estates (3 a town, paying whoever holds them in coin and corn), wars, prisoners,
  plots. All of it runs in `finishDay` after `Nobility::night`. Battles are reckoned from soldiers, knights, pay, loyalty and
  the lord's valour; nobody acts them out in the field. The dead are real agents (`Feuds::slain` counts them).
* Rising: `Nobility::fillPosts` raises the worthiest commoner to a free noble post and knights a soldier for a free
  knight's. An empty seat waits 10 days, then somebody from the town takes it and the house gets their name. A dead noble's
  post goes first to a grown child of the house (`Nobility::mayFollow`, asked by `Sim::fillPlaces`). Whoever is raised joins the
  house with husband or wife and small children and takes its name. On an island of 7 towns 10 were raised in 200 days.
* The player: `Plea::Nobility` (favour 80, 500 coins, a free post) sets `Player::nobleOf`; `playerTakesSeat` takes an empty
  seat. The ruler is then -1 with `Seat::playerRules`, and the orders in `App::drawRule` are kept like promises.
* The crown speaks for all humans to the other peoples: `Feuds::crownAndPeoples` sets `Diplomacy::humansDecide` and calls
  `declareWar` / `makePeace` by temper, grudge and coffer. With the crown empty or captive, those wars come and go by themselves.
* A prisoner's agent moves to the captor's town and manor, so `Agent::settlement` is not their house: ask
  `Nobility::houseOf(sim, a)`. A captured lord stays `rulerOf` the seat, but `governs` is false and nothing is decided.
  `Feuds` stores prisoners and plotters by `PersonId`. A prisoner's `Person` keeps town and home; `Sim::setHome` and `makeBeds`
  leave the agent alone, and `Sim::vacate` gives a dead prisoner's slot back to their own town.
* A war needs a full coffer, so the first come after 40 to 50 days. In 150 days with families and the farming year
  (seed 4242) there were at least 6 wars and 12 dead, and food for 70 days at the end. `wars="false"` in `houses.xml` keeps the island at peace.
* `Sim::hallNearPlayer` prefers the door the player faces, because halls stand across a lane from each other.

### 5g. Town planning and the bank

`Planning` (`src/sim/planning.{h,cpp}`, `Sim::planning`; panel in `src/game/planning_view.cpp`). All numbers are in
`PlanningRules` at the top of the header and are first guesses.

* A `Works` goes Asked, Building_, Standing. `wishes` (nightly) lets guilds ask for the structure that blocks their members'
  promotions first, then lords, the town and rich villagers. `grant` gives each town one lot a night, up to `mostSites` lots at once.
  What a town has none of comes before all else, and the guild's members pay `firstDues` times the dues for it.
  A tannery that finds no river bank goes to the edge of town. The player gets a lot at once. No lots for the underworld and closed guilds; farmhouses belong to the fields and are not for sale.
* `town::findLot` looks for a lot along the streets, then in the yards, then at the edge of town; shore, wood and hill structures use
  `town::countrySpots`, the same search as world generation. The lot is a `Building` with the structure id `building_site` until
  `finish` turns it into what was ordered, at the same index. `Building::progress` makes the scaffold's walls rise.
* The whole price is taken when the lot is granted and put in `Works::purse`: it buys materials from the town's market, pays the
  builders `dayPay` on top of their wage, and the lot fee goes to the treasury. The coin is conserved (`towns_plan_and_build` counts it).
* Work is done only by builders who stand on the lot (`minute`, every 10 minutes). `placeBuilders` sends up to 4 to each lot after
  `planWork`. While lots are open, two people a night become builders and none leave the trade.
* A `Vault` per town: savings come in, loans for buildings go out (`ownPart` 25 % down, `loanDays` 60, 10 % in all), interest goes to the
  savers and the chest. After 10 missed payments the bank takes the building. Savings go to the heirs with the rest of an estate.
* The numbers fit purses of about 20 coins (§9.3): villagers save what they have above `saveAbove` 40, a guild that owes takes `loanDues`
  times its dues from its members and keeps a quarter of its purse when it borrows. With the older numbers more than half of
  the building loans ended with the bank taking the building.
* What has changed is counted in `Planning::revision`; the game then rebuilds the building meshes, at most once a night and once for each order.
* The scaffolds that world generation puts up are the towns' own first works and become houses.
* Treasuries hold about a day's income (§9.3), so the town itself hardly ever pays for a building.

### 5g-2. Small loans, debt collectors and beggars

`Debts` (`src/sim/debts.{h,cpp}`, `Sim::debts`), out of the same chest as the loans for buildings. All numbers are in `DebtRules`.

* `night`: whoever lacks a tool or materials, or has nothing left, asks for a few coins (at most 40), if they earn enough to pay them
  back. They pay in 6 parts, one every 5 days. A bank lends at most half of its money this way.
* A payment missed sends a collector (occupation with `collects="true"`) out between 8 and 15 h, also while on call. `Round`: Seek (they walk to
  where the debtor is right now, `LOC_errand` and `Sim::errandAt`), Talk (15 minutes), Carry (to the town hall). First visit: the coin
  the debtor has, and half from the spouse. Second: belongings too, up to a sack of 8 coins' worth. Third: the whole loan is due. Fourth: `putOut`.
  Paying on the day sets the visits back to none.
* `putOut` makes somebody a beggar who sleeps in the temple. Spouse and children keep the house. The rest of the debt is the bank's loss, and
  there is no new loan for 60 days. Never put out (`mayFall`): appointed and closed guilds, nobles, boat crews, the player's spouse, the last of a craft.
* Passers-by with more than 10 coins give a beggar something. A beggar who takes up another trade (`Sim::changeTrades`) gets a home again.
* No coin is made or lost: what a round carries is in `Round::coin`, and the belongings are sold to the town's market
  (`debts_make_and_lose_no_coin`). Estates pay debts before the heirs.
* `test_goals --play --at debt|belongings|beggar` shows each; `test_goals_sim` prints the tally at the end.
* 90 days on the default island (10 521 people): 3 776 loans, 4 461 payments missed, 35 collectors with 6 128 visits, 1 246 loans called in, 8 people
  lost home and trade (2 found work again); 1 of 59 building loans ended with the bank taking the building. `takesGoods`, `callsIn`, `takesHome` and
  `sack` decide how many fall. It is a sharp edge: with other values it was nobody, or 114 in 60 days on two test islands of 3 250 people.

### 5g-3. Quarrels and grudges

`Grudges` (`src/sim/grudges.{h,cpp}`, `Sim::grudges`) between two villagers. Not to be mixed up with the grudges of the noble houses
(`Feuds`) and of whole peoples (`Diplomacy`). All numbers are in `GrudgeRules` and are first guesses.

* A talk may go badly: in the street, on the square and in the tavern (`streetChats`), and over the counter when a buyer or porter meets the
  one they deal with (`Sim::haggle`). Temper is a hash of the person; drink, hunger and an empty purse make it likelier. People who share a home or are
  close relatives are left out. Each of the two may then bear a grudge, for 5 to 20 days, and nothing else comes of it. It is kept by
  `PersonId` and ends with a death.
* **What a grudge refuses** (`Grudges::Ask`): materials from a maker, a porter's or drover's errand, beasts from a herd (only when it is against everybody in the
  butcher's shop), work on a building that a villager or noble has ordered, a coin for a beggar, marriage, and stopping for a talk (`Sim::acquainted`).
  The one who asks goes to the next, then to the market. New requests between two villagers should ask `grudges.refuses(who, by, what)`, which also counts.
* **What it does not touch**: what people do by post (watch, doctors, collectors), the bank, guild chests, alms from the town, and the market stalls.
* **Prayers** (`Comforts`, `src/sim/comforts.{h,cpp}`): a grudge that is three days old loses an extra day every second night while its bearer has prayers said (`Comforts::prays`).
  `Comforts::calm` of a town follows, by 5% a day, how many of those who want prayers have them, and below 60% talks go badly more often (`quarrelsome`).
  The player can pay a priest for `TalkAct::Prayers`, which takes the place of "Who rules here?" while somebody of that town bears them a grudge (`Grudges::soothe`, once a day each).
* **Mourning** (`Comforts::bereave`): the spouse, parents and children of somebody who died lose some belonging at once and a little each night for four days, half as much and about a day less with prayers. Nothing else depends on it, apart from what they say (`mourning`).
* Crowd shows a quarrel between two bodies within 5 m (`Body::quarrel`: red bubbles, `FigureAct::Scold`). `test_goals --play --at quarrel` finds one.
  `test_goals_sim` prints the tally; `--no-grudges` runs without, which gives the same island as before they existed.

### 5g-4. Gear, the adventurers' shop, and rustlers

`src/sim/outfitters.{h,cpp}` (`Sim::outfitters`). **Gear** is every resource with `trip-days` in `economy.xml` (`trip-finds`: what it adds to a day's finds). `sold="shop"` keeps it out of the trade between towns: only the shop has it made. An occupation with `kit="..."` carries it (`Agent::kit`, 250 = new, 0 = none, 1 = the market of another town knows that it is wanted), and it wears on every task with `trip="true"`.

- One shop, in the Adventurers' Hall of the city. An occupation with `shop="true"` keeps it (never taken up or left through `changeTrades`; `Outfitters::assign` finds the next one). Shelves and till belong to the guild. `Outfitters::target` is the average asked for in a day times `stockDays`, so nothing has a fixed amount.
- `<makes item days inputs>` in a trade means that it makes the thing **only to order**. The shop pays for materials ahead (`Commission::ahead`), the maker sends for what is not in their store with the usual orders, `Agent::bespoke` is the work left on it and comes before their other work, and the rest is paid when it is fetched. Lanterns, rope, tents and pots are bought from makers who have them, else from the market.
- It never sells below what a thing cost it (`Outfitters::price`, `Shelf::cost`), and part of what the till holds beyond its need goes to the guild's chest (`rules.guild`).
- What is on the shelves lies on the tables of the hall (`stockShop` in `src/sim/belongings.cpp`), and `belongings::take` takes it from there.
- `Order::forShop`: the goods land on the shop's shelves, not in the keeper's store.
- People in the city walk to the shop (`Visit`, `Agent::fetching`, `LOC_errand`). The other towns are sent what they ask for, for sale in their market.

`src/sim/rustlers.{h,cpp}` (`Sim::rustlers`). An occupation with `rustles="true"` earns nothing by working. At 20:20 and 21:20 the poorer ones set out in gangs, for a crooked butcher who can use the beasts and a herd that is near and, as far as they know, unguarded. The beasts leave the herd and become a `Drive` with `stolen`, so they are never copied and nothing appears from nowhere; `Drive::fee` is what the butcher pays, about half the price. `Drive::tags` says whose beasts they are, and when the driver is struck down they go home (`Rustlers::struckDown`).

- The watch does **nothing** unless a watchman on shift is within `sees` metres with a clear line. Then the beasts go back, the coin goes back, and the gang is fined and lies low.
- Otherwise there is a `Request`: the farmer walks to the hall in the morning, and from dusk on pays a sellsword (`Guard`) a night at a time. The offer rises with every evening on which nobody comes; after two, one of the poorest of the town takes up the sword (`recruit`).
- Hunger makes new ones: where unguarded herds are plenty, one of the poorest now and then turns to it (`tempt`).
- A gang that meets a guard slinks off or fights for three minutes; the losers run, and may be hurt or killed.

Tests: `the_adventurers_shop_sells_gear_made_on_the_island`, `good_gear_finds_more_and_wears_out`, `rustlers_drive_off_real_beasts_and_farmers_hire_guards`, `the_watch_stops_only_rustlers_it_sees`, `guards_frighten_rustlers_or_fight_them`. `test_goals_sim --days 30 --market` prints both tallies.

### Stealing and those who see it

`src/sim/theft.{h,cpp}` (`Sim::thefts`). A thing leaves its place only through `belongings::take`; after that the game calls `Thefts::byPlayer` (`App::updateItems`), and NPC thieves go through `Thefts::byVillager`. Both end in `react`.
- `Thefts::sees` decides who notices: 14 m by day and indoors, 6 m outdoors at night, 100 degrees to either side, 1.8 m in any direction, and no wall in between (stalls and furniture do not hide anything). For the player the `Crowd` bodies count, for villagers `Agent::x, y`. Kin, housemates and members of the same underworld guild say nothing.
- A witness without a grudge gets one (`Grudges::Theft`), shouts (`crying`: red bubble) and the nearest watchman on duty within 300 m is sent (`calls`). A witness with a grudge goes into `attacks`. `Skirmish::thieves` takes those near the player and calls `goFor`; what is left after two minutes is reckoned. A watchman who was called may follow the player indoors, others may not.
- The bounty is 5 coins and twice the worth, at most 60. `returned` takes it off again. When the player is beaten by the watch or by witnesses, `recover` puts everything stolen back.
- Occupations with `steals="stalls"` or `"homes"` try it now and then during their shift (`plan`, `step`): they stand by the thing for some minutes, so that their body has time to get there, and take it when they think nobody looks. What they get away with is sold on after four hours (`sellOn`): to the fence of the town with the most coin, who pays half the price, partly on the slate, and keeps it in `Agent::store`. `Sim::waresOf` lists it among the fence's wares, so it lies on the table and goes to the market at night. Without a fence in town it goes straight to the market.
- Trades with `loot` take coin from people (`Job::how`). By day they put a hand into a purse or wait for somebody by the road, in the woods or by the water (`Ambush`); swindlers talk people out of it (`Con`), and forgers can only do that with something forged (`Agent::forged`). Late at night those who wait outside the town also try lonely houses, for the coin in the chest. The coin goes straight into the thief's purse, and `Theft::from` is whose it was: an arrest, or `struckDown`, gives it back (`giveBack`).
- **Owned by, sold by** (`belongings::Tags`): `tagsOf` works them out, and both name the owner, so nothing is stored for honest goods. Only what was stolen has tags of its own, in `Player::taken` and `Theft::tags`. `Tags::steal` changes who it is sold by, `Tags::fence` both names. `Tags::stolen()` is whether they differ.
- What a thief sells on the market for want of a fence keeps its tags (`Theft::hawked`, `lotAt`): the first places on the stall are for those things. They last as long as the theft is remembered (three days) or until the stock is gone. Whoever buys or steals one takes the tags with it; the player's lands in `Player::taken`, not among `goods`.
- The player sells stolen things to a fence in the trade page of a talk (`TalkAct::Fence`, `Thefts::sellToFence`), at the same price as other thieves.
- Wreckers have `steals="cargo"`: `Harbour::pilfer` takes it out of a `Load` on its way to somebody in their town. There is no ware called stolen goods any more.
- `test_goals_sim` prints a tally.

### 5g-5. Camps and climbing

`src/world/climbs.{h,cpp}` fills `World::climbs` at the end of world generation: up to 48 steep faces on mountains and gorge walls (rise 32 to 110 m, steeper than 0.85), each with a level place for a camp near one end, a way on foot from the camp to the rock, and a place beyond it. **Nobody climbs anywhere else**, the player nowhere. `climbs::trail` finds the way there from a town: a coarse grid for far places, a fine one where that fails.

`src/sim/expeditions.{h,cpp}` (`Sim::expeditions`). At 9:40 and 10:40, outside winter, adventurers whose task is a trip form parties of up to three that have a tent, a spade and a tinderbox between them (`equipped`). As many as there are farmers robbed by rustlers stay at home, and a party goes home a day early when there is one.
- Measured over 60 days on six test-size islands, before makers fetched enough for an order in one go (`Outfitters::gather`): poor relief 18.1 a day with expeditions and 17.7 without (within chance), beasts stolen about 43 against 35. **The cause of the extra thefts is not known**: guards are paid for about as many nights, and keeping sellswords at home made no difference.

- `Party::trail` is one line from the gate through the camp and over the face. Agents and bodies both follow it (`Expeditions::route`), so **a body that is hours behind its agent still climbs the face** and never walks up it. `Agent::faceLeg` and `Body::face` are the leg of the way that is in the rock; there they move at `climbPace`.
- Stages: Meeting, Going, Setting (tent, pit and wood, each done by whoever is free), Outing, Evening, Night, Morning, then another Outing, Packing and Returning. A party whose members all have full food packs stays two nights.
- Climbers need hooks of their own and one rope for the party; the others search near the camp. What they find goes into their store like on any trip, at `rules.finds`, and gear wears as on any trip.
- Gear matters: without a camp roll or a place in the tent they sleep badly, with a pot they eat what the last of them gathered while the others were out (`Forages`, `Party::greens`, only in months when something grows), and otherwise their packs, without a waterskin they are thirsty.
- `Agent::fetching` is set while they are out. Setting the clock sends everybody home; a trade that ends while they are out ends after they are back.
- Drawn in `App::drawExpeditions` (tents, pit, flames, pot, camp rolls, rope) and `poseCamper` in `render.cpp`; `FigureAct::Climb` and `Dig`, `FigureMotion::legs` (sit, kneel) and `Person::lean` (parallel to the rock) are new. No plants grow within 16 m of a camp site.

Tests: `there_are_rocks_to_climb_on_every_island`, `adventurers_camp_climb_and_come_home`, `climbers_are_seen_on_the_rock`. `test_goals_sim --market` prints the tally.

### 5g-6. Gold

`src/world/lodes.{h,cpp}` fills `World::lodes` at the end of world generation: 8 to 40 outcrops (one per 14 km² of land), about half with 220 to 900 ore, each with a level camp near by that a cart can reach (`climbs::trail` with `kCartSteep`). Every town with an outcrop within 7.5 km has at least one with gold.

`src/sim/goldfields.{h,cpp}` (`Sim::gold`). All numbers are in `GoldRules`, and first guesses.
- Stolen ore is a `Loot` with owned by and sold by tags: each bandit of the gang has a part of it at home, takes it to a smelter who keeps quiet (`Goldfields::crooked`) and gets half its worth. The smelter needs charcoal and time to make gold of it, and sells that on the market. In a town without smelters the goldsmiths do it. Ore found on a bandit who is struck down goes back to the town.
- `Claim` is what is known about a lode, `Company` is a party on the way (Scouts, Caravan or Pickup), `Job` a pickup that is posted, `Raid` a gang of bandits, `Minting` somebody at work in the mint, `House` what a town has to do with gold.
- The town and its villages take turns to send scouts, but the town pays for all, because villages have no chest. The caravan is always the town's. A town digs one lode at a time and sends no scouts meanwhile, and nobody sets out in winter.
- The coin for pay and food is taken from the treasury when a company sets out (`Company::purse`) and the rest goes back. `Goldfields::held` is part of `Sim::coinOnIsland`; **anything new that holds coin has to be added there**.
- A caravan takes a pick for each miner, a tent for two, and a cart (`Goldfields::Kit`). `outfit` buys what the town does not have in its store (`House::kit`); until all of it is there nobody sets out, and after two days it is fetched from the town that has the most. The carter goes first in `Company::who`; one whose trade has a cart brings their own, which wears. What comes home goes back into the store, less the wear.
- The mint is `structure id="mint"` of the goldsmiths. Its `hands="500"` keeps the guild and world generation from raising it: only `Planning::townAsks` does, when gold has been found. The town may spend 60 % of its treasury on it, where other buildings must leave it 2 coins a head.
- `night` runs before the budgets, which reset `wagesDue`, and orders bars for three days of what was missing for full wages. Coin struck from gold is added to `Harbour::coinage`, so the silver moneyers go on replacing only what the ship takes.
- The vault is the furniture `FU_vault` in the ground-floor store room of every town hall (`town.cpp`, `vaultFrame` in `world.h`). The stone and the grating are in `addGear`; the bars, one for each in `Vault::bars` up to 144, are drawn every frame by `App::drawGold` while the player is in that town hall. The first bars came on about day 20 on a default island (seed 4711): ore is home from day 6, but the mint has to be built first.
- Setting the clock sends everybody home, and ore on carts goes to the mint.
- Seen in `App::drawGold`; an ox and cart follow the leader's body like a trailer (`tows_`). Poses are in `poseDigger`.
- Measured against main, one run each on seed 777 (so differences of this size may partly be chance): small island (1535 people, 140 days) 10,000 coins struck, 181 poor on average in the second half against 249, treasuries 7,300 against 7,700, price level the same within 1 %; larger one (3290 people, 60 days) 11,700 struck, 334 poor against 369, treasuries 11,400 against 9,500, price level 3 % higher.

Tests: `every_island_has_gold_to_find`, `towns_strike_the_earth_for_gold`, `gold_makes_only_the_coin_that_is_struck`, `bandits_come_for_the_gold`, `gold_diggers_come_home_when_the_clock_is_set`. `test_goals_sim --market` prints the tally.

### 5g-5b. Old treasure, and what charts and trinkets do

`src/sim/hoards.{h,cpp}` (`Sim::hoards`). Trinkets come from three kinds of places, each with a number of finds in it: barrows (8 % of `Sim::wilds_`), climbing rocks, and churchyards. The numbers in `HoardRules` are first guesses.
- `Hoards::plan` runs at the end of `planWork` and shares out what a place holds among those who search there tomorrow (`Agent::hoard`), so the worker threads only read it and nobody finds what is not there. `Hoards::night` takes off what was found (`Agent::unearthed`). Parties take theirs at once.
- Only the dead put anything back (`Hoards::bury`): half of those who had a trinket. So barrows and rocks are empty some day. Then `Sim::takes` refuses the trip, which ends the camps of that town as well, and adventurers walk the road and practise.
- `Sim::pace`: 15 % faster outside the town for whoever has a chart, in their chest or, for explorers, in their store. `Sim::spared`: a tenth less harm from blows and fevers with a trinket. `App::updatePlayer` and `Skirmish` do the same for the player.
- Presses are made by joiners as `<side>` work, when one has been sold and the price is fair: there are only a few printers.

Tests: `treasure_runs_out`, `charts_and_trinkets_are_good_for_something`, `ink_and_printing_presses`, `wizards_bring_home_herbs`. `test_goals_sim --market` prints what is left ("Old treasure").

### 5g-6b. Felling

`src/sim/woodland.{h,cpp}` (`Sim::woodland`). Which trees stand in a cell of forest follows from its coordinates (`Woodland::stems`, `timber`), here and in `WorldRenderer::plantTrees`, so keep the two in step. Only cells in which something was felled are stored.
- Counted at night, before `sellToMarket`, like the pits. A tree gives the woodcutter's `fells` (20 timber) and needs 240 days to grow back. All numbers in `WoodRules` are first guesses.
- A place of `Sim::woods_` with nothing left to fell moves to the nearest cell with two trees or more, and whoever stands there goes along.
- `WorldRenderer::refreshWoods` plants the patches anew whose trees look different since the last night, and thins `canopyTex_`, the colour of woods far away.

Tests: `forests_thin_and_grow_back`; for the boats and nets `crews_buy_their_boats`, `poor_gear_catches_less`, `crews_bait_their_lines`; for the camps `gold_caravans_buy_their_tools`.

### 5g-7. Ore, smelting and pits that run out

`src/sim/mines.{h,cpp}` (`Sim::mines`). A `<structure lasts="...">` is a pit, and a trade with `digs="true"` works in it. The numbers in `MineRules` and the `lasts` are first guesses: a mine for four holds 2400 days of work, a quarry 800, a clay pit 300, times 0.6 to 1.4.
- Pits are counted in `Mines::night`, on the main thread and before `sellToMarket`, which clears `Agent::offered`. `Sim::doWork` only reads them (`grade`).
- An empty pit keeps its sprite and becomes `structureId "old_..."`, so nothing finds it as a workplace. The town asks for a new one through `Planning::townAsks` and may spend 60 % of its treasury on it, as for the mint. All metals of a town come out of the same mine.
- Smelters (`06_blacksmith.xml`) have a task for each ore; `Sim::pickTask` weighs them by the price of the metal and by the ore they have or can get.
- `gold` is counted in bars. `Goldfields::sellBars` puts spare bars on the market when goldsmiths run low; they can use silver instead, so they never bid for gold. The mint of `Harbour::coinage` uses `silver`.

Tests: `metal_is_smelted_from_ore`, `mines_run_out_and_towns_dig_new_ones`, `towns_sell_spare_gold_to_goldsmiths`. `test_goals_sim` prints every pit in the line "Pits:".

### 5h. Villages and empty plots

* `World::villages` holds the villages (`Settlement` with `town` = the town it belongs to). They are **not** in `World::settlements`,
  so lords, banks, purses, markets, feuds and the road graph stay one per town. `Building::village` is -1 in the town itself.
  `Agent::settlement` is always the town; ask `Sim::villageOf(a)` where somebody lives. `World::place(town, village)` gives either,
  and `World::places()` all of them. A town's `population` includes its villagers, `villagers` counts those.
* `village-people` (default 180) is how many farm workers make one village. With 0 there are no villages, and the farms ring the towns.
* `placeVillages` (`worldgen.cpp`) picks open, even land near a road, clear of every town by the width of its fields. `buildVillage` lays the lanes and
  builds the homes, one alehouse, the well and the stalls. `World::way` finds the way between a town and its villages, or two villages.
* Villagers use their own green, well and alehouse. The healer, temple, guild halls and bank are in town. Villages have no lanterns.
* `Sim::moveNearWork` moves households nightly to the place where they work, if there is room, except for anybody who is fetching goods. New couples look for a home in the same place.
* The houses that farm workers used to have in town are `Settlement::plots`. `town::findLot` takes these first, and `Works` removes a plot when it is built on.

### 5c. Wild animals

* `src/wild/wildlife.*` (headless, tested by the `wild_*` tests): the land is divided into dens of 160 m; the world seed
  decides which family lives in each (`Wildlife::family`). Only dens within 300 m of the player are alive. A den makes up
  its losses after three days. All tempers, speeds and spoils are in the `kKinds` table and are first guesses.
* An animal has a `combat::Fighter`, so windup, reach, blocks and stagger are those of `combat/duel.*` with the weapons
  `WP_fangs`, `WP_tusks` and `WP_claws`. `Skirmish` talks to it through the small interface `combat::Beasts`.
* Hunters give up indoors, near towns, beyond 170 m from home, and when outrun. They only go for the player, not for
  villagers; prey runs from both.
* `src/game/beast.*` sculpts one mesh per species and sex and poses 17 bones; `src/game/wild_view.cpp` connects them to the
  App. `test_goals --wild bear` starts near one.

* Villagers are prey too (test `wild_hunters_go_for_villagers`). `Animal::prey` is the player or an agent; `Skirmish::engage`
  draws the victim into the fight with a target of `kBeast - tag`. Townsfolk flee, the watch and outlaws fight. Boar knock
  down, wolves and bears kill, and the den then leaves villagers alone for 5 minutes. Hardly anybody comes near a den, so
  `Wildlife::raid` sends a family out (300 m at most, 150 s apart) after somebody in the open: about 2 to 5 attacks in ten
  real minutes beside hunters, none elsewhere.
* Birds (`src/wild/birds.*`, `src/game/bird.*`, test `wild_birds`) live in places of 80 m by the same idea: songbirds, crows,
  gulls on the shore, owls awake at night, hens with a rooster at the farmhouses. They sit on the plants that were really
  drawn: `drawWorld` lists the tops in `WorldRenderer::perches`. `Birds::takeCalls()` gives every call with its bird, kind
  and position, at the moment the beak opens. Meshes of animals and birds share the tools in `src/game/sculpt.h`.

### 5c-2. Cats, dogs and mice

* `src/sim/pets.*` (`Sim::pets`) is the register of the whole island: every stray with its corner of a town (`haunt`), every pet
  with its owner. The owner is a `PersonId`, and `homeOf` asks where that person lives now, so nothing has to be done when people
  move. `night` runs after `Planning::night`: pets of the dead go to husband or wife, household or heir, some homes take in a stray, and
  new cats and dogs are born up to a number that follows the people of the town. It draws from its own `Rng` and only reads the
  simulation. `feed`, just before it, is where the economy notices them: every stray mouse stands for a nest and takes corn from the market of its town,
  and a pet takes a bite from its owner's larder if there is enough in it. Mice breed as far as there is corn and room, and cats catch a share of them each night
  (`breedMice`), so their number settles by the number of cats. `test_goals_sim --market` prints a line "mice ate". All numbers are first guesses, at the top of `pets.cpp`.
* `src/wild/town_animals.*` shows those near the player, after `Crowd::update` and with the same sim minutes. They walk along
  routes (streets, doors, `indoorRoute`), always on the ground floor. A dog's route is the footsteps of its owner's `Body`.
* Nobody can hurt them, and hunting animals ignore them. A mouse caught by a cat leaves the register.
* The player has no home until he marries; till then his pets go where he goes, a mouse in his pocket (`hidden`).
* They are drawn as `wild::Animal` by `BeastRenderer` (`SP_cat`, `SP_dog`, `SP_mouse`, after the wild `SP_COUNT`), with four coats
  each and the moods `MD_sit` and `MD_lie`. The panel is `src/game/pet_view.cpp`; `--pet KIND` starts near a stray.
* Tests: `strays_find_a_home`, `cats_roam_at_night`, `dogs_follow_their_owners`, `the_player_keeps_a_dog`, `cats_chase_mice`, `cats_guard_the_corn`.

### 5d. Hills, mountains, gorges and caves

* `land::raise` ranks the cells by noise and gives fixed shares of the land to plains, hills and mountains, so that every
  seed has all of them. `land::carveRivers` lets each river fall steadily to the sea; where the land around is high it
  cuts a gorge, listed in `World::gorges`. `land::gradeRoads` keeps roads at most about 0.14 steep. `World::peaks` has the
  summits, highest first. Towns are scored by the open, even land around them (`fieldsAround`), because farms need it.
* Caves (`World::caves`, `caves.h`) are kept beside the height map: round nodes joined by links. `heightAt`, `surfaceAt` and
  `groundAt` only know the hill above. **Ask `World::standingAt(x, y, height)` for the ground of somebody who may be
  in a cave, and `rockAt` for its walls.** `Player::cave` is the cave the player is in, or -1; foes lose them there.
  Only the player goes into caves so far.
* `CaveRenderer` makes the walls from `Cave::hollow`; the terrain shader (`MOUTHS`) cuts the mouth out of the hill with
  the same shape.
* The land is seen for 34 km (§6b). One depth buffer cannot hold that, so `drawWorld` first draws the far land, clears the
  depth, and then draws the near scene (`kNearSceneFar`, `kFarSceneNear`). Haze thins with height above 50 m (`airThickness`).
* Tests: `land_has_plains_hills_mountains_and_gorges`, `caves_can_be_walked`.

### 5f. Other peoples and beasts

* `src/myth/realm.*` is their life, `bodies.cpp` their bodies near the player, `parley.cpp` talking and trading with them;
  `src/game/creature.*` has the models and camp props, `myth_view.cpp` the drawing, the panel and `--myth RACE`. What they
  say is in `assets/myth/lines.xml`. The breeds (strength, senses, sleep, size of a band) are the table `kBreeds`.
* Two clocks: `Realm::live(sim)` goes through every minute for the whole island and has to be called after ticking;
  `Realm::step()` is called by `Skirmish` and moves those within `kNear` of the player in real time.
* Fighter ids: villagers from 0, the player -1, nobody -2, animals `kBeast - tag`, these `kMyth - index`.
* `Realm::findSite` alone decides where they live: goblins and orcs on level ground before a cave, dwarves on a high shelf.
  `WorldRenderer::camps` keeps trees and boulders out of camps.
* **War and peace** is `src/sim/diplomacy.*`. Each two of humans, dwarves, goblins and orcs have a grudge from 0 to 100.
  Raids, killings, thefts and border quarrels add to it, trade and gifts lower it, and with time it goes back to the old enmity
  between the two. At 100 there is war, for 6 to 12 days. In war no caravans go and nobody sells; in peace nobody raids,
  though goblins and orcs still steal at night. With `humansDecide` the wars of the humans only begin and end by
  `declareWar` and `makePeace`, for rulers to use.
* Werewolves and vampires are villagers with `Agent::spell`; nobody dies of age or marries away while `Away`. Werewolves turn on three nights in eight (`fullMoon`).
* The place of a villager who is killed goes to a grown child of the town, like any other death (5d). `Being::person` says who a
  werewolf or vampire is: the curse moves with them to another town and does not pass to whoever gets their old place.
* `test_goals_sim` prints a tally of caravans, raids, thefts, losses and wars; `--no-myth` runs without them all.
* Tests: `diplomacy_wars_come_and_go` and all that begin with `myth_`.

## 6. Renderer facts worth knowing

* `lighting.*`: `SceneLight::forHour` gives sun or moon direction and colours; `LitShader` puts the shared GLSL (light, two shadow
  cascades of 28 m and 170 m, fog) in front of a shader's own part; `ShadowMaps` holds the depth textures. Shaders work with
  positions **relative to the camera** (`vRel`), because floats are too coarse 20 km from the origin. Texture slots 12-13 are the
  shadow maps, 14 the ground patterns, 15 the ground materials.
* `figure.*`: people. A mesh is skinned to 15 bones; `FigurePose` holds the joint angles, `poseFor` gives the everyday poses and
  `figureBones` the matrices. Vertices name a palette slot, so one mesh serves many people; meshes are built when first needed.
  `setLooks` dresses each occupation (index = `Agent::occ`); tools are in `buildTool` and hang on the hand bones.
* `WorldRenderer::animate` keeps a `Motion` per person on screen: walking speed, stride and facing come from how far they moved
  since the last frame, and poses are blended. Positions, facing and beds come from the `Crowd` bodies;
  what the agent does is only shown once `Body::arrived`. A step of over 3 m in a frame (20 m for walkers) counts as a teleport.
* Draw distances are all in `RenderTuning` (`render.h`). Near the sea everything that stands still reaches 1750 m, the end of the fog, and
  from the hills much further (§6b); people 1000 m, animals up to 600 m (`BeastRenderer::radius`, woken at `Wildlife::kWake`). Each kind has a simpler far version:
  * trees: `FoliageRenderer::kNear` (200 m), with a dither dissolve over `kBlend` metres in which both shapes are drawn, and pictures
    of trees from `kFlat` (420 m) on (§6b);
  * grass and corn: single plants thin out from 40 m to `grassRadius`, and cards a few metres wide (`FoliageRenderer::Card`) grow in
    their place, out to `fieldRadius`. `sowField` makes them once per 280 m square, a few squares per frame; its density and tints
    follow `plantTufts`, and the ground under corn has the colour of corn (`buildMapTexture`), so keep the three in step;
  * people: `FigureRenderer::addPlain` beyond `kPlain` (150 m), one small mesh drawn for all in a single call.
* The crowd reaches as far as people are drawn, but hunting animals only go for villagers near the player (`Wildlife::kNearby`).
* `foliage.*`: trees, bushes, rocks, grass and corn, instanced, in a near and a far version (200 m). `add` once per plant and frame,
  then `upload`. `WorldRenderer` plants them in square patches (`trees_`, `tufts_`) that are made once, kept while near and skipped
  when out of view; `rebuildBuildings` clears them. Each tuft of grass has its own reach (40 m to `grassRadius`), so grass thins
  out instead of ending at a line.
* Buildings have no normals: the wall shader takes the normal of the drawn face from screen derivatives. Window panes are painted
  with alpha 153, which the shader turns into dark glass by day and, when somebody is up in there, lamplight by night.
* `loadTiledTexture` makes mipmaps that do not mix neighbouring atlas tiles; use it for every atlas.
* `matVP = MatrixMultiply(matView, matProj)` (raymath order). `DrawMesh` leaves no shader bound: call `LitShader::use` again
  before setting a uniform.
* `sprites.*` still draws the smoke and speech bubbles (billboards, `spriteMesh_`) and paints the wall tiles.
* Smoke: keep the chimney offsets in `addBuilding` in sync with the emitters in `drawWorld`.

### 6b. Far views

* **What is in sight:** `Sightline` (`src/world/sightline.*`, tested) goes outwards from the eye over squares of 8 x 8 cells and
  marks those that no nearer ground hides, for all directions at once. It is done anew after 2 m of walking, never for turning.
  Patches of trees, fields, woods, houses and ground that are not in sight are skipped. It may keep too much, never too little.
* **At what detail:** by size on the screen. `WorldRenderer::pixels_` is how many pixels a metre covers a metre away, so window
  size and angle of view count. `RenderTuning::treePixels`, `landPixels` and `gridPixels` are the limits.
  * Trees: mesh, simple mesh (200 m), one picture each (420 m, `drawWoods`), and when lower than `treePixels` the canopy that
    the terrain shader paints from `canopyTex_`. The pictures are taken of the simple meshes at start-up, from three heights
    (`paintPictures`). Woods are sown once per 560 m square (`growGroves`), also those behind the next hill, and cost the CPU nothing after.
  * Ground: `Chunk::mesh` has four levels; the coarsest one whose error stays under `landPixels` is drawn, with hanging edges against gaps.
  * Houses: beyond 2.5 km `ZoneMesh::block` (`addBlock`): the same footprint, height, roof shape and colours, and what stands out over
    the roofs (mills, forge chimneys, turrets, awnings, ships, houses going up). Made anew with the near meshes in `buildBuildings`.
    Their walls glow at night while somebody is up. A new kind of building with a shape of its own needs a case there too.
  * Streets and squares: paved meshes near by; from 500 to 850 m beyond the edge of a place they go over into `Plan`, one picture of
    the lanes and the square per town or village on a sheet that follows the ground (`drawPlans`). It is drawn 1 % nearer than it is and leaves
    no depth, so what stands on it must be drawn after it (`town(true)`).
* **Smooth edges:** `SmoothScene` (`smooth.*`) draws the 3D scene with four samples to a pixel; the interface goes straight to the window.
  After drawing into another buffer in the middle of the scene, go back to `smooth.target()`, not to 0. Cut-out leaves are not smoothed.
* **Light:** `LandShade` (`shade.*`) keeps the shade of mountains as a map of 36 km around the camera that holds the height up to which
  the ground is in shade. It is swept away from the sun over four frames and faded in. Clouds are a drifting picture. Both are in
  `shadowAt`, so everything lit gets them. Texture slots: 5, 6 shade, 7 canopy, 8 clouds.
* `--at lookout` (`lookout:2` ...) starts at the best views; `--spin` with it turns round once and prints frame times.
* `--at kitchen|chest|stall|shelf:PLACE|shopper|fetching` show things people own, make, sell and carry; `TEST_GOALS_TRACE=1` prints their triangles (`goods=`).
* `--at overlook` (`overlook:2` ...) looks down on a town or village from a few kilometres off, and `--zoom 8` enlarges it: houses and streets
  keep the detail of their distance, so far and near can be compared.
* No lines on the land from high up: rock is lit by the smooth normal and never by `faceNormal()`, which shows the triangles; its
  two projections (`rock()` in the terrain shader) are blended; the maps of the ground have mipmaps and are read more softly from
  250 m on; and the height of the snow line varies with patterns of 256 m to 2.8 km, as finer ones average out in the distance.
* All of this costs by what is in sight, not by the size of the map. On a much bigger map `groundTex_`, `splatTex_` and
  `canopyTex_` (one texel per cell for the whole island), the chunk meshes made at the start and the loop over all `zones_` must be cut into
  pieces that come and go.

### 5h. Things made of one material or another (`Economy::kindsOf`)

Each kind is a resource with its own price, stock and shelf, named `{material} {item}`: "Silver Jewellery", "Clay Bowl". The first of them keeps the old id (`cups`, `jewellery`, `cauldron`) and is the family's: `ResourceDef::base` is its index, `kinds` lists them all.
- **Wants, tools and belongings go by the family**: `Economy::wants()` has only the first kinds, and `Agent::made` remembers which kind somebody has (`ownKind`, `giveKind`). Compare with `Economy::sameItem`, never `==`, when any bowl will do; the player's pack goes through `playerHas` and `playerGives`.
- `Sim::kindFor` is what somebody would ask for: a taste of their own, weighed with how common the kind is and how dear it is today, and never for more than 60 % of what they can spare unless nothing is cheaper.
- `Occupation::meanIn/meanOut` are the averages over the choices, for whoever plans ahead. `inputs` and `outputs` have only the first choice in `res`; ask `Item::choice(k)`.
- What only comes in one material has `material` alone ("Leather Shoes"). Candles, saddlery, sheaths, laces, arrows, carts, wheels, boats and trinkets are named after what they are only: they are made of several things at once, or nobody would say it.
- `seals` are wax. A notary uses one for each paper, paid out of their own purse, and each ruling house two a day for its letters (`Contracts::takeSeal`, `kLetters`). Without one the notary's visit is put off to the next day.
- The prices and `stock-per-capita` of the kinds are first guesses.

Tests: `things_come_in_kinds`, `wax_seals_are_used_up`. `test_goals_sim --market` lists every kind with price, stock, demand and supply.

### 5z. Written contracts (`sim/contracts.*`)

* `Sim::contracts` is the only place that knows which documents exist and where each copy lies. Ask with `of(kind, person)`,
  `find(id)`, `lyingIn(building)` and `bookLines(building)`.
* A new kind: an entry in `assets/economy/contracts.xml` (paper, copies, place, writers, fee, time), one in
  `Contracts::Kind` and `kIds`, a case in `text()`, `pointless()` and, when signing it brings something about, `sign()`.
  Whoever needs it pushes a `Visit`; walking there, waiting, writing, fees, copies, loss and throwing away are shared.
* `Visit` uses `Agent::fetching` and `LOC_errand` like orders and debt rounds; `deskUntil`/`deskWith`/`deskSeat` put
  the people round the writer's desk (`Sim::seatAt`). Everybody is let go at midnight (`settle`).
* `waitDays(town, kind)` and `oldest()` say how a town keeps up: the sign for the rule by which the number of writers will
  settle on what a town needs.

### 6a. Lamps, candles and fires

* `Settlement::lanterns` are placed by `town::placeLanterns` (after `buildSpatialIndex`), in the order of a walk past
  them. `Sim::shareLanterns` gives each lamplighter a stretch, `Sim::lampRound` walks it: want lit after noon, out
  before. Lamplighters' bodies in `Crowd` take the straight way, do not chat, and run when late, so that the body stands
  at the lantern when it changes. `setHour` settles the lanterns for the new hour.
* `game/lamps.*` collects every light each frame. The nearest ones (up to 16 outdoors within 48 m, 16 indoors) go to
  the shaders as uniforms (`lampsOn` in `lighting.cpp`); lanterns further off, and the light of windows, go into the
  **glow map**, 256 m of ground around the camera (rgb light, alpha height weighted by light). A lamp near the limit is
  shared between the two, so nothing pops. No lamp casts shadows; indoor lamps are held in their room by its rectangle.
* `lampsInside(b)` (`src/world/roomlamps.*`) decides where a building's candles and fires are; the simulation, the geometry and the light use it.
* **Candles** (`src/sim/candles.{h,cpp}`, `Sim::candles`): `House::sticks` has one for every holder, `left` is 1 new .. 0 an empty holder. Every five minutes `burn` finds out who is up in which room and shortens what burns;
  `send` picks somebody at home (or at work there) for one empty holder of each house (`Agent::tendUntil`, `tendRoom`), and the candle is put in when they are done.
  New ones come from the bundle of somebody who lives there (`Agent::wear` of `candles`, a seventh each; `wearOut` leaves it alone), from a maker's or a priest's own store, or from `House::spare`, which `restock` fills for halls, taverns, workshops and the farmhouses where nobody lives: the guild pays, or the noble house, the town, or the richest who works there.
  `burn-hours` and `bundle` in `economy.xml`: 8 hours and 7 to a bundle make the island use about 480 bundles a day in homes, as much as when candles just wore out after 15 days. `test_goals_sim` prints a line that starts with "Candles:"; its share of dark rooms is the number to watch.
  In `belongings` a candle in its holder is `Thing::Candle` (`unit` is its index in `sticks`, `left` how much there is of it) and a bundle put by is `Thing::Spare`. The model has 24 heights (`stepOfCandle`), so a house near by is made anew every 20 minutes at most for each candle.
  Only the renderer knows how a flame is lit or put out gently (`Lamps::flame_`). A house without any candle or fire shows no light in its windows.
* **Street lanterns burn oil**: `Sim::fillLantern` takes `lamp-night` (`economy.xml`, on `fish_oil`) out of the town's market, at the town's expense, when the lamplighter lights one.
  Without oil the lantern stays dark (`StreetLantern::dry`) until the next evening. `setHour` lights them without oil.
* **Hearths** (`src/sim/hearths.{h,cpp}`, `Sim::hearths`): `lit(building)` is false for a home in which nobody has firewood or charcoal left (`Agent::wear` of `wood` and `coal`, or a maker's store). It is looked at once an hour. `sound(building)` is false where most of the household have used up their `building` work: fuel goes a quarter faster there, and in winter it takes longer to get warm.
  Fuel goes 1.6 times as fast in winter and 0.6 times in summer (`pace`, 1 on average). At least one person in every home buys it. In winter `Sim::coldAtHome` then makes `Agent::warmth` rise indoors and health fall, never below 25;
  the percept `cold_home` sends people to the market, where they buy fuel with their last coins, and to the tavern to get warm. Everywhere but in homes there is always a fire.
* **Healing** (`Sim::treat`, `V_heal`): whoever is below 70 health at home takes a quarter of their potion every twelve hours, or below 30 their whole elixir. The healer gives a dose out of the market, paid for from the fee; without one it helps less than half as much.
  Medical care that has not run out makes people recover two thirds faster. The player drinks a potion with [R] when not hungry. `test_goals_sim` prints all of this in the line that starts with "Warmth, light and healing:".
* A wall vertex carries a tag (`vertexTexCoord2.x`: `Lamps::buildingTag` or `lanternTag`), by which the shader looks
  up how brightly that house or lantern is lit. Its alpha says what it is: 254 embers, 253 daylight in a window seen
  from inside, 252 lantern glass. A house is lit while somebody is up in it, or in the evening while one of its people
  is not yet in bed; it lingers up to 50 minutes so that a street does not go dark at once.
* Fog has two parts: distance (`fogNear` .. `terrainFar`) and a morning mist on the ground (`SceneLight::mist`). The
  glow of a low sun (`dusk`) is in both the fog and the sky shader; change `airTowards` and `kSkyFS` together.

### 5z-2. Records: births, deaths, seals and sales (`sim/contracts.*`, `sim/sales.*`)

* `Contracts::Birth` and `Death` are records: never `over()`, asked for in `night()` from `Families::news()`, told by `Contract::told`. The court is the town's `courthouse`, else the town hall. Everybody alive, and who died in the last ten years, is in the books from the start (`found`); after ten years the dead go out of them, so they do not grow without end. The loose birth lines are carried home by the parent, then belong to the child, and go into the grave with them.
* A visit to a notary is a `Visit` with `copy` and `seal` set, about a paper there is already. `write()` only notes the new paper in `fresh_`; `toNotary` makes the visits at the end of `minute()`, because `write()` runs while `visits` is walked through.
* The notary's entry is one more line `Paper`, always the last, so the contract stays proven when all copies are lost.
* `Sales::sold` has to be called wherever something is sold, on the main thread. What people buy at the stalls happens in the worker threads and is only counted there (`ThreadDelta::retail`), so a stall's book has one line a day for each ware.
* `Contracts::version()` changes when anything in the books does; the reading panel lists the papers anew only then.

### 5z-3. Leases, elders and apprentices (`sim/leases.*`, `sim/elders.*`, `sim/apprentices.*`)

* Leases are for town homes only. `Nobility::night` keeps `max(rents, taxed * share)` and the rest goes to the treasury, so a house earns what it did and the town gains the rents. `leases.found` runs after `taverns.found`, which moves the innkeepers. Shops pay no rent yet, only the tithe on new ones.
* `Planning::Works::family` marks a village home built by neighbours: no builders, not in `sitesIn`, the plot is paid into `Elders::Council::chest`, no rent, and a `Title` with `purpose` 1 (freehold). The chests are coin: `Elders::held()` is part of `Sim::coinOnIsland` and of `allCoin` in the tests.
* Whoever is at a gathering, helps to build or is an apprentice has `Agent::fetching` set and stands at `LOC_errand`. Gatherings and helpers are let go at midnight (`Elders::settle`); apprentices are away for weeks, so whatever moves people or changes their trade has to ask `apprentices.away()`, as with `expeditions.out()`.
* `Agent::lodgesB` is the master's house. There an apprentice sleeps, warms up and gets a bed as at home, although `homeB` stays the same.
* `villages.xml` may only ask villages for trades without a workshop: with one, `setWorkplace` and `moveNearWork` pull the person into the town. `moveNearWork` leaves elders and those trades where they are.
* `Contracts::Indenture`: `a` the apprentice, `b` the master, `about` the trade, `when` the days, `sum` the fee.
* A new contract kind needs a tab name in `src/game/papers_view.cpp`.

## 7. Demo harness (`--demo DIR`)

State machine `demoStep_` in `App::update()` with `demoReal_` timer, `shot(name)` sets `pendingShot_`/`pendingShotT_ = 0.14 s` (frame-lag: 0.02 s captured the pre-teleport frame); the PNG is taken after `EndDrawing()` when `pendingShotGo_`. Screenshots are written to the cwd and moved into `demoDir_` at the end (`ChangeDirectory` is called at init so raylib's storage path is the demo dir).
Shots: `01_generating`, `02_editor_preview`, `03_first_person_dock`, `04_third_person_dock`, `05_town_plaza` (walks round the square until a clear spot), `06_countryside_road`, `07_guild_hall`, `13_jobs_board` (step 51: board modal with the first posting accepted and its wares in the pack), `10_workshop` (forge yard), `11_market` (Market panel open at a food stall, showing "In your pack"), `12_commute` (clock wound to 07:00 at 8× to catch walkers chatting), `08_map`, `09_editor_after_play`.
Demo step 8 must wait for `pendingShot_.empty()` before rewinding the clock / closing the market modal, otherwise `11_market.png` captures the commute setup (fixed).

## 8. Hard-won pitfalls (do not re-learn)

* ThreadPool nested `parallelFor` deadlocks → serial fallback in `run()`.
* `World::spatialAdd` must bucket with the same cell/bucket maths as `buildingsNear`.
* Screenshots land in the cwd; take them after `EndDrawing()`; allow >2 frames of lag.
* `TakeScreenshot`/frame timing: give the state change 0.14 s before the shot.
* Atlas blit dst rect needs width+height (see §6).
* The background must be cleared before the sky.
* `advanceMovement` clears `locBuilding` for plaza/market unless `moveBuilding >= 0` (stall).
* `moveBuilding` is only stored for home/work/guild/tavern/healer/temple/well **and plaza** — add any new destination there or the building is lost on arrival.
* XML `larder_ok` thresholds (2.6 on / 2.0 off) + `doBuyFood` tops up **to** `buyTarget` (not `+buyTarget`), otherwise nobody shops.
* A dealer must be able to work with nothing to deal in, and stock that arrives by season (hens, hay) must be sold in even lots over the year. Otherwise the trade goes broke in the gap and its people leave for good.
* `startMove` clears `chatUntil/chatWith` only when `!a.moving` — walkers keep their chat pause; standing people must not.
* Food ledger units: a meal is `econ.mealFoodUnits` food units everywhere; `eat_out` consumes `mealFoodUnits / nutrition` items. The economy test asserts stock trend + 7-day average, never a single day.
* `Player::goods` is indexed by resource and only holds non-food wares; food purchases become `Player::meals`. `<board>` postings reject food items at load time for this reason.
* `Sim::playerAcceptJob` requires guild membership + the hall door + rank; finishing consumes `Player::goods` and pays coin/standing. One active posting globally (`Player::activeJob/activePosting`).
* raylib non-WindowsApps ffmpeg: not relevant to this repo. Windows `terminal` is bash.

## 9. Open issues / queued work

All 17 findings from the review (`docs/CODE_REVIEW.md` F1–F17) are fixed — the resolution table is in §8 of that file. The jobs board (the long-standing feature request) and CI (`.github/workflows/ci.yml`, headless build + tests on Ubuntu and Windows) are built. Verified: 17 test groups, 4268 checks, 0 failures; 10-day and 30-day economy runs both pass.

Still open / later (explicitly "later" in the review):
1. **Save/load** — no persistence yet. A save would need the world arrays + buildings/settlements, agents (incl. `B/G`, path, RNG state, `prog` by job index), `Player` (goods, active posting), `minute_`, history and day accumulators; nothing designed or started.
2. **Weather** — mentioned as a future idea; no design yet.
3. **Money** — since makers live from sales no coin is made by working any more, and towns pay wages only from what they have (§5a). A villager has about 20 coins and a maker takes in 3 to 6 a day, some thirty times less than before, and the costs in `assets/nobility/houses.xml` are scaled to that.
4. Low-value polish/notes: `pickStall` samples at most the first 32 stalls (`cand[32]`, fine for current `max(foods+3, pop/320)`); explorer/adventurer "explore beyond town" is still only a state.

## 10. Verified numbers / seeds

* Default seed `20260214`: 10 521 agents, 24 villages, 6 settlements (people counted with their villages: Port Vorordale 1397, Stoneelkeep 4200 city, Ashfall 1348, Stoneenfield 1364, Quenelfield 1205, Quenfall 1007; about 2 576 live in the city itself and 530–806 in each other town), 3 502 buildings (was 3 498 — the stall retry placed 4 previously dropped stalls), generation ~0.17 s.
* Test world (probe params seed 4242, size 640, cell 35, city 1100, towns 330–470): 3 262 agents; morning street peak ~2 300 walkers, ~1 400 chatting at once; shoppers at stalls peak ~19; police 98 in the port, 65 on patrol duty (on one shift ≈ 22 walking, 15 at the station). Test world seed 777: 3 314 agents, 1 347 buildings, 6 settlements, 7 stalls in each town (all 4 foods).
* Economy test (probe world, 3 262 agents): day 6 foodDays 42.7 prod 4081 cons 2941 hunger 23.1 health 100; day 11 44.5 / 4418 / 2942; day 31 54.9 / 4799 / 2941, coin 1371.2, order 100, pop 3262, mid-morning 3130/3152 at work; 10 days ~13 s (0.84 ms/tick, 16 threads), 30 days ~50 s (1.13 ms/tick).
* Speech-bubble palette (in `render.cpp` `kChatCol`, 12 colours) must stay in sync if extended.
* GCC `-Wall -Wextra` syntax pass over `src/{core,sim,world}` + tests + `src/game` (minus raylib headers): 0 warnings.
