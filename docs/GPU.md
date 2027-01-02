# The villagers' minds, laid out for a graphics card

What a villager believes, wants and decides is no longer part of `Agent`. It lies in two flat tables in `Sim::minds`
(`src/sim/minds.h`), which can go to a graphics card as they are. By default the CPU works with the same tables.

## The layout

Villagers lie in blocks of 16. A block holds field after field: 16 times the first word of the percepts, 16 times the
second, and so on. One field of a block is one cache line.

| Table | Fields of a villager | Who writes it |
|---|---|---|
| `in` | percepts, 22 numbers, program and flags | the CPU, each minute |
| `mind` | beliefs, goals, number of actions, actions | the thinking |

A set of atoms is as many 32-bit words as there are atoms in the XML files, where `goal::Bits` always has 1,536 bits.
Programs and needs are flat tables too (`ThinkTables`), and rules that several programs share are stored once.

## A minute

1. `Sim::notice`: needs grow, and percepts and numbers go into `in`.
2. `Minds::think`, or `gpu::Thinker::think` for everybody at once: goals from needs, then percept rules, rules and program.
3. `Sim::act`: the actions, movement, and the room they are in.

On the CPU each villager does the three in one go. `Minds::consider` also skips the thinking for those who
notice the same as the last time, with the same in mind: each `Memo` holds between which values their numbers may move
before any comparison comes out differently. With a card, all do the first before the thinking starts.
Therefore `notice` must not read what another villager writes in the same minute, and must not add fractions to
`ThreadDelta`: sums of floats depend on their order. `Agent::runOut` carries such a case over to `act`.

`src/sim/think.inl` holds the thinking once, in the C that C++ and OpenCL share. It may only compare floats, not
calculate with them, because cards may round differently. Needs are therefore worked out in `fillPercepts`.

## Using a card

    test_goals_sim --gpu --days 30
    TEST_GOALS_GPU=1       (environment; for the tests or the game)

It is off by default. OpenCL is looked up when it is asked for, so nothing extra is needed to build. Without OpenCL or
a graphics card, or when the card fails, the villagers think on the CPU. The test `a_graphics_card_thinks_the_same`
compares both, and says so and passes where there is no card.

