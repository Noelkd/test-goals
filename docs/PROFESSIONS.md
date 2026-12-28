# Giving a profession a real working year

Farming (`assets/jobs/05_farm.xml`) is the first profession that works to a calendar, and the pattern for the others.
A trade without `<task>` elements goes on as before: the same work, in the same place, every day.

## How it works

* An `<occupation>` may hold any number of `<task>` elements. Each night `Sim::planWork` (`src/sim/farming.cpp`) gives
  every worker of such a trade one task for the next day (`Agent::task`, `Sim::taskOf`).
* The year has 12 months of 10 days and starts in March. The world begins on 1 July.
* The task decides where somebody stands, when they work, what is in their hands and what they make. Its name is shown on
  the card of the villager and can be used in dialogue as `{doing}`.

| attribute | meaning |
|---|---|
| `id`, `name` | the name says what they are doing: "mending tools and hurdles" |
| `months` | `aug`, `nov-feb` or `mar-may,sep`; all year if left out |
| `hours` | `6-18`, if not those of the shift |
| `tool` | what they hold: any name in `kToolNames` (`src/game/figure.cpp`); `FigureRenderer::toolUse` picks the movement |
| `outputs` | per day, instead of what the trade makes otherwise; `outputs=""` makes nothing; left out: as usual |
| `on` | outdoors on land of their farm: `fallow`, `winter_corn`, `spring_corn`, `garden`, `meadow` |
| `step` | what it does to the corn: `plough`, `sow`, `weed`, `reap`, `thresh` |
| `days` | for a step: days of work a year it takes per worker |
| `yield` | for `sow`: what a field sown by one worker brings in |
| `rush` | `true`: all hands until it is done |

Every month needs at least one task without a `step`, so that there is always something to do; the loader checks this.

On the `<job>`: `steady="true"` means they work on whatever is in store and leave plenty and want to prices;
`leave-months` says when people give the trade up for another.

## The next profession, step by step

1. Find out how the work really filled the day and the year: what was done when, where, with which tool, and what it
   depended on. Write down the sources in the pull request.
2. Write the tasks. For many trades that is all: a mason who quarries in winter and builds in summer needs only `months`,
   `tool` and `outputs`. Keep the outputs over the whole year what they were, or the prices will move.
3. If the work leaves something behind that lasts (as the fields do), keep that state in a file of its own, like
   `farming.h`: what is done is added up in `Agent::labour` during the day and put to the account at night, in one thread.
4. New tools go into `kToolNames` and `buildTool`, new movements into `FigureAct` and `poseFor`.
5. Run a whole year (120 days) on two islands and compare prices, stores and head counts with the run before:
   `test_goals_sim --days 250 --quiet --market` (`--farms` prints the farming year). Small islands (a params file with
   `city-population="300"` and small towns) take a few minutes.
6. Look at it: `test_goals --at farm --day 53 --hour 11 --shot view.png` skips to a day of the year.

## How the farms work

* Land around a town goes to the nearest farmstead (`Farmland::share`). Each farm has three arable fields that take turns:
  fallow, winter corn, spring corn. The rest is garden and meadow.
* Every field knows how far it is ploughed, sown, weeded and reaped (0 to 1). Cells change their look one after the other,
  so one sees the work move over the field (`Farmland::paint`, `WorldRenderer::refreshFarmland`).
* The corn goes into the farm's barn in the sheaf. Only threshing brings grain to the market, by just so many people that
  the barn lasts until the next harvest. That is why food does not swing with the seasons.
* A farm has room for 12 people (`capacity` of the farmhouse), and takes on up to 15 % more.
* First guesses, to be tuned by playing: the days and yields in the XML, the reluctance to leave the land and the room on
  a farm in `Sim::changeTrades`.
