# test-goals

A fantasy island that lives without you.

One city, five towns, forests, farms and rivers — about the size of Greater Manchester. Everyone in it is a GOAL agent whose goals come from Maslow's hierarchy of needs. People, trees and buildings are low-poly 3D in the spirit of Morrowind, all modelled and painted in code.

- Procedural island generator with a live editor (seed, size, land, forests, farms, rivers, roads, populations)
- Open plains, rolling hills, snowy mountains of about 800 m, rivers that cut gorges through them, and caves to explore, on every island whatever the seed. The mountains stand on the horizon, and steep rock cannot be climbed. Caves are marked on the map; you carry a torch in them
- Some 25 villages out among the fields, each with a green, a well, a stall and an alehouse, where the farm workers live. Every village belongs to the nearest town and uses its lord, bank and market. The towns stand in open country and have empty plots, staked and roped off, where new houses go up. `T` shows the plan of the town or village you are in, plots included
- 1 city, 5 towns, a port town where you start, guild halls, markets, farms, forests, rivers, roads
- GOAL-style agents defined in XML (`assets/agents/*.xml`) — hot-reloaded when you save the file
- Goals derived from Maslow's hierarchy (`assets/needs/maslow.xml`)
- Free evenings at the tavern, on the square, in the temple or at home with the family. Guild halls, taverns, temples and the square hold only so many people
- 362 trades in 43 guilds (`assets/jobs/*.xml`), including every occupation listed by the [Medieval Londoners](https://medievallondoners.ace.fordham.edu/occupations/) project, plus an underworld (`assets/jobs/underworld/*.xml`): thieves, assassins, bandits, pirates, smugglers, swindlers and brothels
- Towns laid out like medieval ones: crooked lanes around a market square, narrow houses wall to wall with jettied upper floors, yards and trees behind them, craft quarters, and alehouses on the busier streets
- Painted signs hang over the doors: every guild has its own emblem on its hall and workshops (a pretzel for the bakers, an anvil for the smiths), and every alehouse shows what it is named after, so the Golden Boar has a golden boar. `test_goals --at sign:bakers` starts under one
- Every house, tavern, workshop and hall has two floors of furnished rooms, joined by stairs, that you can walk into. Villagers use them: they work at the bench, eat in the hall, drink in the taproom, and climb the stairs to sleep in their own beds. Indoors, a panel lists the rooms on your floor and who is in each
- 141 raw materials, goods, tools and services. Nothing is scripted to sell: things wear out, villagers and makers ask for more, prices follow shortage and plenty, goods travel between towns, and people change trades
- Makers live only from what they sell. Every workshop has a store that you can see fill and empty: a baker short of flour orders it from a miller, somebody walks over to fetch it, and the miller is paid as it leaves the mill. What no other trade needs goes to the market in the evening. Only the town's posts (the watch, soldiers, clerks...) are paid a wage
- Cottage and outdoor trades (spinning, weaving, sewing, fishing, felling, portering...) need only their tool; workshops are for the trades that really had one
- Food and goods are stocked at world gen; after that the island feeds itself. Market stalls ring every plaza (one per food plus trade goods); bought food fills your satchel, bought goods go in your pack
- Guild ladder for the player: join, work, deliver commissions, have the buildings raised that your guild lacks, get promoted
- Towns grow: guilds, lords, well-off villagers and you ask the town hall for a new building, the council assigns a lot, and the builders work on it day by day until it stands and is used. Whoever asks pays from their own purse or borrows from the town's bank, where the villagers keep their savings. Go into any guild hall and press `P` to see the lots, the loans and what you can have built, and own houses and workshops that pay you rent (`test_goals --planning`)
- The bank also lends villagers a few coins for a tool, for materials or over a bad month. Whoever misses a payment is looked up by a debt collector, who takes what coin there is, the next time belongings, and brings it all to the town hall. After the fourth visit they lose home and trade and beg on the market square until they find other work (`test_goals --at debt`, `belongings` or `beggar`)
- Jobs board in every guild hall: accept delivery postings, buy the wares at market stalls, deliver for coin and standing
- Nobles rule the villagers: a house in every town, with a manor, a lord or lady, nobles and knights in its colours, and the crown in the city. The lord sits in court, walks the market and visits the guilds, and each night taxes the town, pays its watch, gives alms and feasts, or makes people angry enough to riot. Ask one for lower taxes, alms, more watch or a feast (`assets/nobility/houses.xml`, start at a manor with `--manor`)
- The houses quarrel, go to war for land and stores, hold each other's nobles for ransom, and sometimes hire a knife. Read how they stand at the manor door, hear it from the villagers, or pay a prisoner's ransom. The crown decides on war and peace with the goblins, orcs and dwarves
- Villagers rise to free places among the nobles, and so can you: befriend a lord to join their house, or take an empty seat and rule a town yourself, with its taxes, feasts and wars
- Sword fights in the manner of Mount & Blade: push the mouse to a side to swing from it, block the side the blow comes from, feint and riposte. Outlaws wait in the woods after dark, the town watch helps against them, and comes for you if you strike an innocent
- Wild animals live in the woods, meadows and hills: deer, hares and foxes that graze and run from you, and boar, wolves and bears that attack. Boar and bears warn you first; wolves hunt in packs and are bold at night. They fight by the same rules as people, and leave meat, hides and furs
- Other peoples live on the island: goblins and orcs in camps by the caves, dwarves in halls in the mountains. For now the map shows all of them for testing (`kShowAllFolk` in `src/game/app.h`); click a mark, or a name in the list beside the map, to go there. They have names, homes, needs and work, and send caravans to the markets. They trade with people and with each other as long as there is no war between them; in war they raid. Goblins and orcs stop you on the way: pay them, threaten them or fight
- Some villagers are werewolves or vampires, and nobody knows who until night. Unicorns heal those who come without a drawn weapon, and treants guard the old groves and send woodcutters away
- Hunters go for villagers too: townsfolk run, the watch and outlaws strike back, and now and then a pack leaves its den to raid people working in the open
- Cats, dogs and mice live in the towns, as strays and as pets. Dogs run after their owner and wait outside the door; cats sleep by day, roam the streets at night and chase mice. Villagers take strays in, and so can you: walk up to one and press `E`. A pet lives in the home of its owner, and moves with them (`test_goals --pet cat`, `dog` or `mouse` starts beside one)
- Cattle, sheep and goats graze the meadows, each herd round its own keeper, and stand in the farmyard and eat hay in winter. They have their young in March and April, give milk every day and wool in summer. Butchers put their coin together to buy a beast and a drover walks it to town; meat, hides, tallow and horn come only from there (`test_goals --at cattle`, `sheep`, `goats`, or `drover` for beasts on the road)
- Wild food in its season: fruiterers gather nettles, lime flowers, blackberries, hazelnuts, seaweed and more for the market, and people with an empty larder and no coin go out to pick for their own table (`test_goals --at forager`)
- Birds: songbirds and crows in the trees and fields, gulls along the shore, owls at night, hens and roosters by the farmhouses. They feed, perch, circle, call, and fly up when you come close
- Lute-players, pipers, drummers, jugglers and storytellers look for a free corner of the square or a crossing, put their hat on the ground and begin; others play in the taverns. People who are on their way to nothing in particular stop in a half circle, listen, clap at the end and perhaps leave a coin (`test_goals --at show`, or `show:juggle`, `show:lute`, `show:pipe`, `show:drum`, `show:story`)
- Every trade works where its work is: brewers at the brewhouse or beside a still at home, miners in the hills, masons on a house being built, physicians on the square in the morning and at the bedside after that. In the guild halls sit the senior members, who teach and give out jobs
- Animated villagers dressed for their trade, who walk, work, talk, eat, pray and sleep; a moving sun and moon with shadows, clouds, forests, corn fields and rivers
- Talk to any villager who is awake: ask about their work, how they are, the town and the latest rumours, trade with them, and do small favours for coin. What they say depends on their trade, needs, town and how well they know you (`assets/dialogue/villagers.xml`)
- Villagers fall out: a talk in the street, a round of dice or haggling over a counter now and then ends in a quarrel (red speech bubbles). Whoever bears a grudge refuses what the other asks: to sell them materials, carry for them, build their house, give them alms, marry them or stop for a talk. A grudge fades in 5 to 20 days. Stand near somebody, or ask how they are, to learn whom they will not deal with (`test_goals --at quarrel`)
- Everybody belongs to a family that goes back 120 years. People marry, have children, grow old and die, a year of life every four days; the dead leave their coin to widow and children, and grown children take up a trade, often a parent's. Relatives look alike. Noble houses are families too: a lord is followed by their heir, and the houses marry each other. You can marry as well, even into a noble house once it thinks well of you, and have children. Press `T` near anybody to see their family tree, or alone to see your own (`assets/family/family.xml`)
- Children who play in the street before their homes by day and go in to eat and sleep
- Lamplighters who walk their rounds, lighting the street lanterns at dusk and putting them out at dawn; a night watch with lanterns; rooms lit by the candles, hearths and forges in them; windows that go dark as people go to bed
- Ambient sound and the sounds of fighting, all computed in code: sea, rivers, wind and woods, a cricket on warm nights, birds from where they sit or fly, the murmur of the square, smiths and carpenters at work, temple bells, hearths, and steel, wood and flesh when blows land. Sounds come from where they are made. The volume is in the `Esc` menu
- From the mountains you see the whole island: every wood tree by tree for kilometres, the towns with their lights at night, cloud shadows, and the shade of the peaks in the evening
- WASD + mouse, first / third person toggle, day/night, map overlay
- Multithreaded simulation and world generation

## Controls

`WASD` move · `Shift` sprint · `Space` jump · `V` first/third person · `E` talk to the villager in front of you, stroke or adopt an animal, or use a guild hall door / market stall · `F` always the hall or stall · `1`-`9` choose what to say · `B` jobs board, `P` town planning and the bank (both in a guild hall) · `R` eat a meal · `Q` draw / put away weapon · `X` change weapon · `M` map (`T` switches between island and town plan; click anywhere on it, or on a name in the list beside it, to go there at once) · `T` family tree of whoever is near, or your own · `H` help · `Esc` menu

Fighting: push the mouse left, right, up (overhead) or down (thrust); hold the left button to draw back and release to strike; hold the right button to block that side. The arrow over an enemy's head shows the side to block. Everyone has a cudgel, which knocks people out; buy knives or weapons at the market for a blade, and armour to take less harm. `test_goals --fight` starts face to face with an outlaw, and `test_goals --wild wolf` near an animal (deer, hare, fox, boar, wolf or bear). `test_goals --myth goblin` starts near one of the other peoples (goblin, orc, dwarf, werewolf, vampire, unicorn or treant).

To see the land: `test_goals --at lookout` starts on a mountain with a wide view (`lookout:2`, `lookout:3` ... for others). `--spin` with it turns round once and prints how fast your graphics card draws it. `test_goals --at hills` (or `plain`, `farm`, `cattle`, `sheep`, `goats`, `drover`, `boats`, `beach`, `weir`, `show`, `mountain`, `summit`, `gorge`, `cave`, `chamber`, `built` for a building that was finished, or a place of work such as `building_site`, `quarry`, `mine` or `in:brewers_workshop`) starts there. `--hour 18` sets the time of day, `--day 53` the day of the year (0 to 119, from the first of March), `--days 20` lets some days pass first, and `--shot view.png` takes a picture and exits.

## Build

Needs a C++20 compiler (MinGW-w64 g++ works), CMake and Ninja. raylib is fetched automatically.

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTEST_GOALS_BUILD_GAME=ON
cmake --build build -j 16
build/test_goals.exe
```

Headless simulation: `build/test_goals_sim.exe --days 30`. Tests: `build/test_goals_tests.exe assets`, or `ctest --test-dir build -j 4` to run them side by side. `build/test_goals_sim.exe --sounds DIR` writes every sound, and a few scenes on the island, to WAV files.
