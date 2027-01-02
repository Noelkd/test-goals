# Giving a profession a real working year

Farming (`assets/jobs/05_farm.xml`) was the first profession to work to a calendar, and is the pattern for the others.
Fishing (`assets/jobs/15_fishmongers.xml`) was the second, and shows a trade that depends on where the town lies and on
the weather. To choose the next one, `test_goals_sim --days 1` prints how many people each trade has.
A trade without `<task>` elements goes on as before: the same work, in the same place, every day.

## How it works

* An `<occupation>` may hold any number of `<task>` elements. Each night `Sim::planWork` (`src/sim/farming.cpp`) gives
  every worker of such a trade one task for the next day (`Agent::task`, `Sim::taskOf`).
* The year has 12 months of 10 days and starts in March. The world begins on 1 July.
* The task decides where somebody stands, when they work, what is in their hands and what they make. Its name is shown on
  the card of the villager and can be used in dialogue as `{doing}`. `{plant}` in it becomes the plant they pick: "gathering blackberries".

| attribute | meaning |
|---|---|
| `id`, `name` | the name says what they are doing: "mending tools and hurdles" |
| `months` | `aug`, `nov-feb` or `mar-may,sep`; all year if left out |
| `hours` | `6-18`, if not those of the shift |
| `tool` | what they hold: any name in `kToolNames` (`src/game/figure.cpp`); `FigureRenderer::toolUse` picks the movement |
| `outputs` | per day, instead of what the trade makes otherwise; `outputs=""` makes nothing; left out: as usual |
| `inputs` | the same for what they use up; `inputs=""` needs nothing |
| `on` | outdoors on land of their farm: `fallow`, `winter_corn`, `spring_corn`, `garden`, `meadow`; or on the water: `sea` (in a boat with a crew), `river` (from the bank), `weir` |
| `by` | only in towns by the `sea`, or only in the others (`river`) |
| `often` | how often it is picked against the other tasks of the month: `3` is three times as often as `1` |
| `step` | what it does to the corn: `plough`, `sow`, `weed`, `reap`, `thresh`; `stack` puts the hay on the farm's stack; `muck`, `ditch` and `mend` fill the day, and what they do is in `src/sim/teams.cpp`; or to a boat: `tar` |
| `days` | for a step: days of work a year it takes per worker |
| `yield` | for `sow`: what a field sown by one worker brings in |
| `seed` | for `sow`: the corn that goes into it. It is kept back from the harvest (`Farm::seed`) |
| `rush` | `true`: all hands until it is done |
| `lays-up` | what a day of it brings into the cellar, the loft or the rick, such as `vegetables:6`. It is sold bit by bit until the next harvest (see "Harvests" below) |
| `sows` | the seed that goes into the ground for that, for each worker a year: `vegetables:7` |
| `readies`, `lasts`, `without` | gear for other tasks: which ones, for how many days, and the part of their `outputs` that is left without it (see the fishers below) |

Every month needs at least one task without a `step` that can be done whatever the weather, in a town by the sea and in one
that is not, so that there is always something to do; the loader checks this.

On the `<job>`, or on a single `<occupation>`: `steady="true"` means they work on whatever is in store and leave plenty and want to prices;
`leave-months` says when people give the trade up for another.

## What a trade lives on

`Sim::salaried` tells two kinds of people apart. Those in an `appointed` guild, people on call (`on-call`, and the doctors with `later="patients"`), and trades with neither `outputs` nor `loot` nor `steals`,
are paid by the hour from the town's chest: the guild's `wage` times `post-pay` in `assets/economy/economy.xml`. All others are
makers and have only what they sell, so the `outputs` of a new trade must be worth more than its `inputs`, and somebody must
want them: another trade (as an input), the villagers (`want`, `life-days`) or the town. A trade that makes a loss buys no materials.
`soak-days="10"` keeps what is made in the pits, in the vat or on the shelf for ten days before it can be sold (tanners, brewers, vintners, colliers...). `soaks="cheese"` names the ware that has to wait, when the others are ready at once. A `<side inputs="calfskins:1,lime:1.5" outputs="vellum:2.5" share="0.07"/>`
inside an `<occupation>` is finer work done instead of the usual on days when there are materials for it; nobody is idle for want of them. Use it rather than a new trade
for something the island needs little of: the only one of a craft soon runs out of coin.
`test_goals_sim --market` ends with a table of what the people of each guild sell a day, how many are broke, and how many are
idle for want of materials.

### Harvests

What grows comes in at its own time of year and has to last until the next. Write the average day of the year into `outputs` (what is sold)
and the harvest into the tasks:

```xml
<occupation id="vegetable_grower" ... outputs="vegetables:2">
  <task id="plant" name="planting out cabbages and leeks" on="garden" months="mar-may" sows="vegetables:7"/>
  <task id="pick"  name="pulling vegetables" on="garden" months="jul-dec" often="3" lays-up="vegetables:6"/>
```

Nobody sells from the field: a ware that some task of a trade lays up comes only out of the cellars of that trade in that town (`src/sim/cellars.h`),
as much each day as lasts until the next harvest. So let the harvests bring in a little more than `outputs` times the 120 days of the year, because some
of it rots and some is kept for seed. `test_goals_sim --days 120` prints what was picked, sold, lost and sown ("Laid up").
Keep `lays-up` and `sows` in step with `outputs` when you change one of them.

`water="3"` on an `<occupation>`: buckets a day. They buy them from the water bearers; if there are none, they walk to the nearest well or river
themselves and lose working time by it. Trades whose workshop stands by the water need no one.

`patch="14" regrows="10"` on a wild `<resource>`: a place gives 14 of it and is then bare, and it takes ten days until all has grown back.
`cooks="true"` on a food: it takes a fire, at home and in the tavern.

More ways to write down what a trade uses and makes:

* `inputs="fruit:3|berries:2.5|nuts:1.2"`: any one of these will do. They buy the cheapest that can be had, each to their own
  taste (`cheapest` in `goods.cpp`).
* `inputs="silver:0.336|gold:0.14" outputs="jewellery:0.29|gold_jewellery:0.2"`: **one thing or another, by the material**. When an output has as many choices
  as an input, what comes out is made of what went in: the first with the first, the second with the second (`Recipe::Item::picks`). They buy what
  leaves them most at today's prices (`bestToMake` in `goods.cpp`) and use whatever they have most of (`Sim::madeOf`).
* **Another material for something there is already**: `<resource id="clay_cups" kind-of="cups" material="Clay" price=... stock-per-capita=.../>` in `economy.xml`, after the first one.
  It is called "Clay Bowl", after its `material` and the `name` of the first. Give it a maker, or the test `things_come_in_kinds` fails, and a look in `wares.cpp`.
* `leaves="tar:0.08,ash:0.7"`: comes off with the work besides the `outputs` (`Recipe::Item::leaves`), also on days when a `<task>` has `outputs` of its own: fish oil from every catch, bark from felling, tar and ash from
  charcoal burning. It is sold like any other ware, but nobody works for its sake: a collier whose charcoal does not sell stops, however
  much tar is wanted, and what is over 40 days' worth is thrown away. Straw from threshing and bran from milling are the same.
* `assize="true"` on an `<occupation>`: mills or bakes the town's corn (millers, mealmen, bakers). The price of a `<resource assize="true"/>`, flour and bread,
  follows that of the corn. Each evening the stallkeepers bring corn or flour for the next day on the slate (`Sim::advanceCorn`), and take what it cost off the sale.
* **Work that earns nothing** but uses something up, such as tarring a boat: a `<task>` with `inputs` and `outputs=""`. It is paid for out of what the
  trade makes on other days, and they buy only enough for the day (`kUpkeepDays` in `goods.cpp`). A `step` does not get on without its materials.
* **Fuel**: whoever heats something needs `wood:0.5|coal:1` or, at a forge, charcoal. More of it means more woodcutters and colliers as well:
  raise their `headcount`, and the `share` of the guild with it, or the other trades of that guild shrink.
* **Dealers**: a ware that stands in both `inputs` and `outputs` is `resold` (`Jobs`, `markResold`). They only sell what they
  bought, from makers and never from other dealers or the market, at 75 % of the price for the whole lot. It counts neither as made nor as
  wanted in the plan of the island, and an empty shelf of it does not stop them working. Hay dealers and gem merchants live like this, with `retail` for their time.
* **What comes from abroad**: a resource with `import="true"` is brought by the spice ship (`<ship>` in `economy.xml`). A trade can only sell it as a dealer, with the ware in both `inputs` and `outputs`; the loader says so if not.
  They buy at the dock when the ship is in, at `dock-price` of the market price. Use it only for what cannot grow or be dug on the island.
* **What is smuggled**: an import with `untaxed="true"` is not declared. Whoever deals in it fetches it off the ship after nine in the evening, at `run-price`, and pays no harbour dues.
  It is of no use until somebody makes the honest ware of it: a trade with it among its `inputs` may put out an import without dealing in it (the black marketeers).
* `loot="7"`: about how many coins one robbery brings. They come from somebody's purse or chest (`src/sim/theft.cpp`), so this is no wage: who finds nobody to rob earns nothing.
* `steals="stalls"`, `"homes"` or `"cargo"` (off the carts that bring up what the ship has landed): takes real things from others (`src/sim/theft.cpp`), which go to
  somebody of their town with `fences="true"`. A thief needs no `outputs`.
* `clips="true"`: the silver they make is pared off the coin in the town's tills, as many coins for each as a moneyer strikes from it. The mint makes up for them.
* **Mending**: `mends="shoes:0.35"` on `repairs` in `economy.xml` lists what can be mended and the part of a new one's life that this gives back. Everything is mended once at most, and only when half worn.
* **New coin** (`coinage`) is the one ware that is not sold: moneyers strike as much of it as is missing on the island (`src/sim/harbour.cpp`).
* `finds="gems:0.0015"`: the chance per day of coming upon a whole piece. The miners' gems are the island's only source.
* `old-clothes="true"`: buys the old clothes of everybody who gets new ones, mends the `cast_offs` and sells the `rags`
  (`src/sim/clothes.cpp`). `ClothesRules` has the numbers. In `economy.xml`, `second="old_clothes"` names what people buy who cannot
  pay for the thing itself, and `rags="0.4"` says how much linen is left of one that is past mending.
* **Scrap**: `scrap="scrap_iron:0.4"` on a resource says what else is left of one that is worn out, of a villager's own or a tool of the trade (`Clothes::leave`). A kind (`kind-of`)
  has its own, or none. It goes to the same dealers. A trade takes it with `iron:1.5|scrap_iron:2.5`, which loses some on the way; the test `worn_out_things_are_used_again` fails if
  more could be left of a thing than went into it. `wood` goes on the fire of whoever owned the furniture.
* **Tools**: with a worn-out tool the work goes on by hand, at a third of the pace. `needed="true"` on a resource with `tool-days` (loom, boat, press) stops it altogether until they
  have another: a used one from the dealers, or a new one, for which the stallkeepers advance what is missing. Nobody takes up such a trade in a town where there is none to be had
  (`Heirlooms::toolToHand`). Who gives up a trade sells the tool, and the master of an apprentice pays for their first one.
* `shared="true"` on a resource: a household has several or a store of it, and whoever grows up there takes half along (`src/sim/heirlooms.h`).
* `only-at-site="true"`: nobody takes the trade up in a town that has none of its `site` buildings (the papermaker needs the mill).
* `fells="20"`: what they make first comes from trees, so much from each (`src/sim/woodland.{h,cpp}`). They fell at their place in the woods; when
  it is bare the place moves to the nearest forest with trees on it. A felled tree is a stump, then a young tree, and can be felled again after
  240 days. Look at it with `test_goals --at felling`.
* `digs="true"`: what they make comes out of a pit, the first building of their `site`. That `<structure>` needs `lasts`, the days of work for
  one pair of hands in it (each pit gets 60 to 140 % of that). Without a pit they bring up nothing, and nobody new takes up the trade there. `src/sim/mines.h` has the rest.
* `unearths="trinkets"`: this one of their `outputs` comes out of old graves and hidden places and from nowhere else (`src/sim/hoards.h`). At `wilds` they search the barrow at their
  pitch, at `churchyard` the graves of the town, and a party of adventurers what lies behind the rock they climb. All of these run out, and nobody takes up the trade, or goes on a `trip`, where nothing is left.
* **Own materials**: what somebody brings home and uses as well (wizards and their herbs) is only for sale beyond four days of work (`Sim::spare`).
* `hunts="true"`: lives on the wild animals of `src/sim/hunting.h`. What they get is in `kGame` in `hunting.cpp`; the `outputs` only tell the planner what
  an average day brings. `leaves` and `finds` do not apply.
* **One of several things a day**: `<task>`s without a calendar, each with its own `outputs`, as the smelters have for the five ores. When these `outputs` are raw materials
  (`Task::picksByPrice`), the dearer ones are picked more often, and with `inputs` those there are materials for. Give the trade itself the average of them as `inputs` and `outputs`: the plan of the island goes by that.
* **Parts**: rather than let two trades each make the whole of a thing from half of what goes into it, give the part a resource of its own. Arrowsmiths make
  `arrowheads` for the fletchers, stringers `bowstrings` for the bowyers, spurriers and lorimers `bits` for the saddlers.
* `wears="armour:180"`: on duty they need this, and it lasts so many days of service (`src/sim/arms.cpp`). It has to be a resource with a `want`. They buy it out of their own
  purse as far as that goes, and the town's chest pays the rest, or the coffer of the house for its knights. Whoever leaves or dies leaves it to the next recruit.
* `hens="2"`: how many layers each hand of a farm keeps, see below.

## Where a trade is done

Guild halls are for the senior ranks, for lessons and for giving out jobs: each day `Sim::callToHalls` puts one to four
senior members on duty there (`Agent::hallDay`). Everybody else works where the work is. On the `<occupation>`:

| attribute | meaning |
|---|---|
| `site` | the buildings it is done in, by the id of the `<structure>`, the best first: `quarry,masons_workshop` |
| `at` | where, when the town has none of these or they are full: `home`, `market`, `street`, `water`, `forest`, `gate`, `road`, `wilds`, `doors` (from door to door), `household` (in service in a big house), `churchyard`, `patients`, `stage` (on the square or at a crossing, with room for a crowd), ... |
| `gear` | what they put up in their own house to work there: `still`, `oven`, `loom`, `vat` |
| `later` | where the work goes on from eleven o'clock: physicians and surgeons stand on the square in the morning, then go to the sick (`later="patients"`, `Sim::changePlaces`) |
| `dairy` | `milks` (goes out to the herds at dawn) or `delivers` (takes milk from house to house): `src/sim/dairy.cpp` says what they do, and the `outputs` only what a day of it is worth |
| `performs` | `lute`, `pipe`, `drum`, `juggle` or `story`: draws a crowd at a `stage` or in a tavern, see below |

A `<task>` can have `at` and `site` as well, for work that is somewhere else on some days. On the `<structure>`:

| attribute | meaning |
|---|---|
| `hands` | the town raises it by itself once so many people would work in it, and one more for each `capacity` after that |
| `ground` | where it stands: `street`, or in the country at the `edge` of town, by the `water`, in the `woods` or in the `hills` |
| `like` | counts as this other building when a guild looks whether its members may rise (`Sim::structuresFor`) |
| `said` | how people say they work there: "at the brewhouse" |
| `lasts` | for a pit: days of work for one pair of hands until it is empty. The town asks for a new one before that |

Places under the open sky (`town::isYard`: mine, quarry, building site, boatyard ...) have no walls, only what `layYard`
puts there; `addGear` in `src/game/render.cpp` draws it, and the big tools indoors. `test_goals_sim --places` prints where
the people of every trade work, which town has which place, and the highest rank a guild can reach in each town.

### Work spots

`src/sim/workspots.cpp` gives everybody a spot of their own, and no place takes more people than it has spots:

* a building has its `capacity` (`Sim::spotsIn`). `setWorkplace` picks the one with the most room and keeps people where they
  are used to work. When all are full, those with an outdoor `at` go there; the watch and the like squeeze in.
* out of doors, `placesFor` and `spotAt` list the places of a town and the spots at each: three at a gate, four at a stall, then rows
  of pitches on the square. Those with a table (`Occupation::table`) take a pitch, the others stand by the stalls first. A full gate sends people out along the road, a full market into the streets.
* a piece of land (35 m square) takes `kFieldSpots`, a farmstead `kBarnSpots` threshers indoors and `kYardSpots` round the house.
* spots are handed out on the main thread only. In the parallel part of a tick set `Agent::moveOn`; `movePitches` does the rest.

### Fold-out tables

`src/sim/tables.cpp`, once a minute on the main thread. Every trade with `at="market"` that has goods to show gets a table when it
works outside a building: `FoldTables` puts it up in front of the pitch, if there is room for it and for the buyers, and takes it
away at the end of the shift. `belongings::onTable` works out what lies on it: up to three kinds of the seller's own wares, or, for
trades that only make `retail` and the like, the goods named in `deals="cloth,garments,hose"`, out of the stock of the market. The
player buys, steals and puts back these things like any others (`Thing::table` says whose table it is).

* the rows are in `tables::marketPitch`; the aisles between them are wide enough for buyers on both sides and people passing.
* `Crowd::roundTables` keeps people out of the tables. Tables are not in `World::blocked`, because they come and go.

### Performers

`src/sim/shows.cpp`, once a minute on the main thread. A performer at a stage (`Sim::findStages`) or in a tavern plays for 45 to
75 minutes, rests, and goes to another stage. `Shows::gather` picks listeners among those who are off work, not hungry or tired, and on
the square or walking past; the more there are, the more stop. Out of doors a listener has a seat in the half circle
(`Agent::seated`), and whatever they were about to do waits until `Shows` lets them go: a walker keeps their path. In a tavern the
guests carry on and only turn to the performer. The tips go from purse to purse (`Shows::leave`); what the town pays for
entertainment is the trade's output, as for any other.

A new kind of show needs an entry in `Performance` and `kPerforms` (`jobs.h`, `jobs.cpp`), words in `Sim::workText`, a movement and
a tool in `kActs` (`render.cpp`) and a sound in `Soundscape::shows`.

### Taverns

`src/sim/taverns.cpp`, once a minute on the main thread, and `night` for the staff. `tavern="keeper"` on an `<occupation>` runs a
house and lives in it (`Taverns::moveIn`), `tavern="server"` carries the trays. `Taverns::staff` gives every tavern of a town or
village a keeper before any gets a bartender, and takes somebody from another trade when nobody in this one is free. What a
house pours are the resources with a `mug` (units in one) and `strength` in `economy.xml`; the keeper orders them like any maker's
materials (`Sim::materialsOf`), and they lie in the keeper's store. A guest `asks`, a server fills a tray at the barrel, walks
over, and everybody at that table who wants the same is served; the price goes to the keeper, a fifth of it to the bartender.
`TavernRules` has all the numbers.

Drinks raise `Agent::drunk` (0 to 100, 6 an hour go away). Whoever would leave a tavern first asks `Sim::lingers`: up to 50 minutes
pass, and at the end of them the drunk may have one more. Hunger, thirst, the cold, a shift and closing time (23:45) end it at once.

**Alcoholics.** `assets/agents/drunk.xml` is a `<habit>`: goals, rules and program lines added to the program of any trade
(`Habit::on`), for the `share` of grown people named in it (`Habit::has`, the same people every time; `Sim::giveProgram` hands
out the right program, also when somebody changes trade, comes of age, or the file is saved). Its program lines are asked first,
its rules run last. They fill a flask at a tavern (`fill_flask`, `Taverns::fillFlask`, out of the keeper's barrel and at the price
of a mug) and drink from it anywhere (`swig`). Others stop ordering at six coins, they at `purse`. Whoever works drunk, alcoholic
or not, gets up to half as much done (`Sim::doWork`). There is no rule for what becomes of them.

What people hold in their hands instead of their tool comes from `heldBy` (`src/game/held.cpp`): goods on the way, a tray, a mug, a flask.

`on-call="2"` on an `<occupation>` means two hours of duty in a shift. For the rest of it they are free, as after work, and
paid by the town (`Sim::onCall`, `onCallWage`). Soldiers are all on duty while their town is at war. Doctors are on call whenever
nobody is ill or old enough to need them.

`collects="true"` makes an `<occupation>` go after debts that are not paid back to the bank, and `begs="true"` makes it live on
what passers-by give: nobody chooses it, and people come to it only when they lose home and trade (`Debts`, session notes §5g-2).
Beggars are not `salaried`.

## The next profession, step by step

1. Find out how the work really filled the day and the year: what was done when, where, with which tool, and what it
   depended on. Write down the sources in the pull request.
2. Write the tasks. For many trades that is all: a mason who quarries in winter and builds in summer needs only `months`,
   `tool` and `outputs`. Keep the outputs over the whole year what they were, or the prices will move.
3. If the work leaves something behind that lasts (as the fields do), keep that state in a file of its own, like
   `farming.h`: what is done is added up in `Agent::labour` during the day and put to the account at night, in one thread.
4. New tools go into `kToolNames` and `buildTool`, new movements into `FigureAct` and `poseFor`.
5. Run a whole year (120 days) on two islands and compare prices, stores and head counts with the run before:
   `test_goals_sim --days 250 --quiet --market` (`--farms` prints the farming year, `--work fisher` what the people of a trade did, its price and its stores). Small islands (a params file with
   `city-population="300"` and small towns) take a few minutes.
6. Look at it: `test_goals --at farm --day 53 --hour 11 --shot view.png` skips to a day of the year.
   For the taverns there is `tavern`, for the fishers there are `boats`, `beach` and `weir`, for the spice ship `ship`, for the herds `cattle`, `sheep`, `goats`, `horses` and `drover`, for the ox teams `plough`, for carters' horses `stables` and `horsecart`, for the milk `milking` and `milkman`. Any place of work can be named by its id: `--at quarry`,
   `--at in:brewers_workshop` for the inside, `--at patient` for a physician's visit.

## How the farms work

* Farms lie around the villages (`docs/SESSION_NOTES.md`, §5h), not the towns. Land around a village goes to the nearest farmstead (`Farmland::share`). Each farm has three arable fields that take turns:
  fallow, winter corn, spring corn. The rest is garden and meadow.
* Every field knows how far it is ploughed, sown, weeded and reaped (0 to 1). Cells change their look one after the other,
  so one sees the work move over the field (`Farmland::paint`, `WorldRenderer::refreshFarmland`).
* The corn goes into the farm's barn in the sheaf. Only threshing brings grain to the market, by just so many people that
  the barn lasts until the next harvest, and in the harvest by up to a fifth of the hands, if the others can still bring everything in on time. That is why food does not swing with the seasons. Its `outputs` are corn first, then the straw.
* A quarter of what is reaped is put by as seed (`kSeedShare`) until there is enough for all the fields. Sowing takes that first, then corn from the barn,
  and with too little of both the field stands thin the next summer.
* **Ploughs and oxen** (`src/sim/teams.cpp`): a plough and two oxen for every ten hands. A team keeps four people busy; whoever ploughs without one does half as much in a day (`Sim::plough`).
  The hands pay for both together. Ploughs come from the market (`<side>` work of carpenters and wheelwrights) and wear out by the days they are used. Oxen are real beasts (`Farm::oxen`): steers from
  the nearest cowherd, who takes the old one back in part payment and sells it to the butcher.
  In winter they eat from the farm's stack, or hay from the market; `Farm::oxCare` falls when there is none, and hungry oxen plough less (`Farm::pull`).
* **Dung** falls where the herds and oxen stand, mostly in winter, and lies on the heap of the farm. `muck` carts it to the fallow, from the biggest heap of the town when their own is empty. The corn sown there gets
  the most of it, the spring corn of the year after the rest (`Field::dunged`, `Sim::heart`). `ditch` keeps the winter corn dry (`Farm::ditches`), `mend` gives tools and ploughs some days of service back.
* The hens get whey and bran, which one of the hands buys in the market, and only what is lacking in corn.
* **Hay** is made in June and July only, by as many hands as it takes to fill the stack by August (10 a hand, `kStackPerHand`),
  and the farm sells it bit by bit until the next June. Every farm gives a lot to one of its hands every 8 days
  (`Sim::sellFromFarm`), who sells it as their own.
* **Hens** (`Sim::tendHens`): 2 to a hand. They hatch chicks in the spring; the chicks grow into pullets, which are sold over the
  year to the poulterers, and eat a little of the farm's corn. There is no other source of poultry.
  A hen lays for 240 days. Young ones take the places of the old, which are sold for the pot; a farm without any buys some.
* **Sires** (`Livestock::sired`): without a grown male in the herd, or one at a farm within 1500 m, there are no young. The keeper then buys one from a herd that has one to spare, or gives a cow for it (`fetchSire`).
* A farm has room for 12 people (`capacity` of the farmhouse), and takes on up to 15 % more.
* First guesses, to be tuned by playing: the days and yields in the XML, the reluctance to leave the land and the room on
  a farm in `Sim::changeTrades`.

## How the fishing works

* `Fishery` (`src/sim/fishing.h`) knows the boats and weirs. A town whose nearest water is the sea has boats, any other
  works the river bank and has weirs. On the default island only the port is by the sea.
* Everybody in a sea town who fishes has a seat in a boat (`Agent::boat`). The crew of six does the same work: `planBoats`
  picks one task for the boat each night, and `Agent::aboard` is set while they are out. Whoever is aboard has no body on
  land and cannot be sent anywhere; `sailBoats` moves them along with the boat, and brings them back to the beach.
* `Sim::roughSea` is the weather at sea: blows of two days, most of them in winter. No boat goes out then, and the crews
  mend nets or bait lines. After 24 days afloat a boat is due to be hauled up and tarred (`step="tar"`).
* **Gear that has to be got ready**: a `<task>` with `readies="lines" lasts="10" without="0.4"` (bait on the lines, bark for the nets, willow for
  the eel baskets). It is not picked at random but when it is due (`Sim::dueTask`), and only if the town has something to do it with.
  The day until which it holds is in `Boat::ready`, for the whole crew, or in `Agent::ready` on the rivers; past that day the tasks it names
  bring in only the part `without` of their catch (`Sim::tackle`).
* **Every crew owns its boat** (`Sim::buyBoats`). She lasts for the `tool-days` of the ware `boats`, counted in days at sea. From nine tenths of
  that on the crew puts coin by (`Boat::kitty`), and then buys the next from the shipwright, or from the market. After three days ashore the guild and
  the stallkeepers advance what is missing. The boats of the first day are there as the first tools are, part-way through their life.
* `Boat::where` gives place and heading for any minute of the day, so the game can draw a boat smoothly between minutes.
* First guesses, to be tuned by playing: the catches, the odds of a gale, 24 days between tarrings, and the fishing grounds
  100 to 230 m from the beach, which are that near so that one can see the boats from the town.

## How the fruiterers and other foragers work

* What grows wild is written down with the wares in `assets/economy/economy.xml`: `grows="wilds|forest|water"` and
  `plants="blackberries:aug-oct,sloes:sep-nov,..."`. A ware is in season when one of its plants is (`ResourceDef::inSeason`).
  The plants and months follow British foraging guides. Out of season nobody asks for it, and its price rests.
* The fruiterers' tasks in `16_grocers.xml` bring in greens, flowers, berries, nuts and seaweed, and orchard fruit from the stall.
  `Sim::pickTask` weighs the wild ones by what they fetch today; `Sim::plantPicked` names the plant.
* **The poor** go out for themselves (`src/sim/foraging.{h,cpp}`): with less than 2 coins and an empty larder, by day and in their own time.
  They pick for an hour and a half and bring home one unit of food, which never reaches the market.
* `test_goals_sim --market` ends with the number of such trips, and `--farms` prints the hay stacks and hens.
