#pragma once
// The simulation: GOAL agents, Maslow goal derivation, job/economy tick, player guild actions.
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/rng.h"
#include "core/thread_pool.h"
#include "core/util.h"
#include "sim/belongings.h"
#include "sim/clothes.h"
#include "sim/heirlooms.h"
#include "sim/contracts.h"
#include "sim/sales.h"
#include "sim/candles.h"
#include "sim/cellars.h"
#include "sim/comforts.h"
#include "sim/hearths.h"
#include "sim/dairy.h"
#include "sim/debts.h"
#include "sim/dialogue.h"
#include "sim/diplomacy.h"
#include "sim/economy.h"
#include "sim/expeditions.h"
#include "sim/goldfields.h"
#include "sim/hoards.h"
#include "sim/minds.h"
#include "sim/mines.h"
#include "sim/woodland.h"
#include "sim/hunting.h"
#include "sim/family.h"
#include "sim/farming.h"
#include "sim/fishing.h"
#include "sim/foraging.h"
#include "sim/goal.h"
#include "sim/habit.h"
#include "sim/goods.h"
#include "sim/grudges.h"
#include "sim/harbour.h"
#include "sim/leases.h"
#include "sim/apprentices.h"
#include "sim/elders.h"
#include "sim/livestock.h"
#include "sim/jobs.h"
#include "sim/needs.h"
#include "sim/feud.h"
#include "sim/nobility.h"
#include "sim/outfitters.h"
#include "sim/pets.h"
#include "sim/planning.h"
#include "sim/remedies.h"
#include "sim/rustlers.h"
#include "sim/shows.h"
#include "sim/arms.h"
#include "sim/stables.h"
#include "sim/tables.h"
#include "sim/taverns.h"
#include "sim/theft.h"
#include "world/world.h"
#include "world/worldgen.h"

// Fixed engine order for the nine Maslow needs (maslow.xml maps these ids onto levels/goals).
enum NeedId : uint8_t {
  NEED_hunger, NEED_thirst, NEED_fatigue, NEED_warmth, NEED_health,
  NEED_security, NEED_belonging, NEED_esteem, NEED_purpose, NEED_COUNT
};
inline const char* needIdName(uint8_t id) {
  static const char* n[NEED_COUNT] = {"hunger", "thirst", "fatigue", "warmth", "health", "security", "belonging", "esteem", "purpose"};
  return id < NEED_COUNT ? n[id] : "?";
}
int needIdFromName(const std::string& s);  // -1 unknown

enum Loc : uint8_t {
  LOC_none = 0, LOC_home, LOC_work, LOC_market, LOC_guild, LOC_plaza, LOC_tavern,
  LOC_healer, LOC_temple, LOC_well, LOC_travel,
  LOC_errand  // fetching materials: at the shop, or back with them (Sim::runOrders); or out for a debt (sim/debts.h), or to sign something (sim/contracts.h)
};
const char* locName(uint8_t loc);

enum Activity : uint8_t {
  ACT_idle = 0, ACT_walk, ACT_eat, ACT_work, ACT_sleep, ACT_rest, ACT_social, ACT_study,
  ACT_train, ACT_heal, ACT_pray, ACT_explore, ACT_drink, ACT_warm, ACT_listen
};
const char* activityName(uint8_t a);

enum ExecVerb : uint8_t {
  V_unknown = 0, V_go_home, V_go_work, V_go_market, V_go_guild, V_go_plaza, V_go_tavern,
  V_go_healer, V_go_temple, V_go_well, V_go_explore, V_eat, V_drink, V_buy_food, V_sleep,
  V_rest, V_work, V_socialize, V_visit_family, V_pray, V_study, V_train, V_heal,
  V_request_advance, V_warm_up, V_idle, V_eat_out, V_fill_flask, V_swig
};

// Places that only hold so many people. Whoever wants to go to one asks first, see Sim::admitVisitors.
enum Venue : uint8_t { VN_guild = 0, VN_tavern, VN_temple, VN_square, VN_COUNT };

struct alignas(64) Agent {
  enum Spell : uint8_t { Free = 0, Away, Entombed };
  // What the steps of a minute look at in everybody, close together so that going over all of them reads little memory
  uint32_t id = 0;
  int homeB = -1, workB = -1;
  float x = 0, y = 0, yaw = 0;  // moves in jumps, once a minute; what one sees near the player is a Body (sim/crowd.h)
  int locBuilding = -1;
  int moveBuilding = -1;
  int32_t busyUntil = 0;
  int32_t chatUntil = 0;
  uint32_t chatWith = 0;    // partner's agent id while chatting (0 = not chatting)
  int32_t nextShow = 0;     // performers: not before this minute
  int listening = -1;       // to this performer
  int32_t listenUntil = 0, listenAgain = 0;
  int32_t drinkUntil = 0, askedAt = 0, nextDrink = 0;
  float stalked = 0;        // work a hunter did this minute, in days: Hunting::minute sees whether it hit something
  int storeB = -1;          // the building it is kept in
  float hunger = 12, thirst = 10, fatigue = 12, warmth = 0, health = 100;
  float belonging = 55, purpose = 15;
  float coin = 8, larder = 3.0f;
  uint16_t job = 0;   // guild (index into Jobs::jobs)
  uint16_t occ = 0;   // occupation (index into Jobs::occs)
  int16_t drink = -1;       // the drink in their hand (resource), or -1
  int16_t asks = -1;        // the drink they have asked for
  int16_t tavern = -1;      // on the staff of: index into Taverns::houses
  uint8_t rank = 0, settlement = 0, spriteSet = 0;
  uint8_t workAt = 0;       // WorkAt: where they work now. AT_workshop in a building of the trade, whatever Occupation::at says
  bool moveOn = false;      // has been at this pitch long enough: Sim::movePitches finds them the next
  bool hallDay = false;     // a senior member on duty in the guild hall today (Sim::callToHalls)
  bool alive = true;
  uint8_t loc = LOC_home;
  int8_t room = -1;         // room of locBuilding they are in; -1 = outdoors
  bool moving = false;
  uint8_t moveTo = LOC_none;
  uint8_t travelPhase = 0;
  uint8_t activity = ACT_idle;
  uint8_t askFor = VN_COUNT;     // would like to go there; answered at the end of the minute
  uint8_t welcomeAt = VN_COUNT;  // may set off for it, now
  bool onStage = false;     // performing: Shows::of
  bool seated = false;      // out of doors, in a place of the half circle: whatever they were about to do waits
  bool served = false;      // and somebody is on the way with it
  bool nips = false;        // what is in their hand comes from their own flask
  bool wantsFlask = false;  // would like to have it filled; seen to at the end of the minute
  bool inCombat = false;    // in a fight: combat::Skirmish moves them, the daily round waits
  uint8_t spell = Free;     // set by src/myth, and the daily round waits: Away, nobody sees them (they are out as a beast); Entombed, lying in bed all day
  bool aboard = false;      // out at sea in it: moves with the boat, has no Body, and goes nowhere else before it lands
  bool fetching = false;    // out for an Order, which Sim::runOrders sees to, for a debt (Debts::Round), for milk (Dairy), for wild food (Foraging), to sign something (Contracts::Visit), to the shop (Outfitters), or by night with other people's beasts, or to guard them (Rustlers), or in the mountains for some days (Expeditions), or for gold (Goldfields); the daily round waits

  // the rest
  std::string name;
  int postB = -1;           // the building that keeps a work spot for them, also on days when they work elsewhere (sim/workspots.cpp)
  uint64_t spot = 0;        // the outdoor spot they hold, 0 for none
  bool atLeisure = false;   // on call, and nobody needs them (doctors; for the others the hour decides, Sim::onCall)
  PersonId person = kNoPerson;  // who they are (Sim::families); a slot passes to somebody else after a death
  uint8_t fate = DC_none;     // what killed them
  int32_t vacantSince = -1;   // day the estate was settled, from when on the slot waits for a grown child

  bool lying = false;       // in bed
  int8_t pries = -1;        // a burglar in somebody's house: the room where the thing is that they are after (sim/theft.h)
  uint8_t homeSlot = 0;     // nth resident of the home; decides the bed
  // movement
  std::vector<Vec2> path;
  int pathIdx = 0;
  int faceLeg = -1;         // the way to path[faceLeg] goes over a rock face, on hooks and rope (sim/expeditions.h), or -1
  float faceDrag = 1;       // and there they are so many times slower
  bool onRock() const { return moving && pathIdx == faceLeg; }
  int8_t travelDest = -1;
  int32_t exploreCooldownUntil = 0;
  // visits to a Venue
  int welcomeB = -1;             // which building of that kind, -1 for the square
  int32_t noRoomUntil[VN_COUNT] = {};  // turned away, or had their turn: does something else before this minute
  int32_t arrivedAt = 0;
  // street life: two acquaintances who meet on the road stop for a chat
  float chatYaw = 0;
  int browses = -1;         // on the market: looks at what this seller (agent) has on the table, or -1
  // performances (sim/shows.h)
  // in a tavern (sim/taverns.h)
  int16_t bought = -1;      // the best of what they bought at the market today (resource), in their hands until they are home; or -1
  int32_t leaveAt = 0;      // they want to go, and will at this minute; 0 = they do not
  float drunk = 0;          // 0 sober .. 100
  // alcoholics (sim/habit.h)
  bool alcoholic = false;   // follows assets/agents/drunk.xml as well, see Sim::giveProgram
  int16_t flaskOf = -1;     // the drink in it
  uint8_t flask = 0;        // and how many mugs are left
  int16_t trayOf = -1;      // staff: what is on the tray
  uint8_t tray = 0;         // and how many mugs
  int32_t serves = -1;      // the guest they stand before or go to
  int32_t serveAt = 0;      // when they get there
  bool patrolDuty = false;  // walk the streets all shift: most of the watch, and the lamplighters
  int lampFirst = 0, lampEnd = 0;  // lamplighters: their part of Settlement::lanterns
  int lampAt = -1;          // the lantern they are seeing to, or -1
  int32_t lampDue = 0;      // when it is done

  // trade: outdoor and market trades have a pitch of their own instead of a building (workB == -1)
  Vec2 pitch;
  int16_t task = -1;        // what they do today: index into Occupation::tasks, -1 when the trade has none
  bool afield = false;      // today's task is out on the land of their farm (workB), at `pitch`
  bool inYard = false;      // and that is a spot round the farmstead, not a piece of land
  uint8_t crewSlot = 0;     // their place in the row of those doing the same
  int16_t boat = -1;        // fishers by the sea: index into Fishery::boats
  int32_t hoard = -1;       // what they search today: index into Hoards::hoards
  float unearthed = 0;      // and what they have found there
  float labour = 0;         // work done on the task today, in days of 8 hours
  std::vector<float> ready; // of gear that has to be got ready, by task: the day until which it is good (Task::readies). A boat has its own
  float toolWear = 0;       // 0 new .. 1 worn out; a worn tool must be replaced at the market
  bool toolMended = false;  // once, which is all it stands
  uint32_t horse = 0;       // the one they own (Stables::Horse::id), or 0
  float pull = 1;           // for those who need one: how well the work goes with the horse they have, or without
  bool toolAsked = false;   // the need for a new tool has been counted as demand
  std::vector<uint8_t> wear;  // per Economy::wants(): kNoUse, or 0 = worn out / used up .. 250 = as new
  std::vector<uint8_t> mended;  // likewise, 1 for what has been mended since it was new
  std::vector<uint8_t> made;  // likewise, what it is made of: index into Economy::kindsOf() that want
  static constexpr uint8_t kNoUse = 255;
  std::vector<int16_t> hopes;  // of those who have set up for themselves: what they lack and the market has not heard of yet (index as in wear)
  std::vector<uint8_t> kit;   // per Economy::gear(): what they own for days out in the wilds, 0 none .. 250 new (sim/outfitters.h)
  float bespoke = 0;          // days of work left on something they make to order; it comes before their usual wares
  bool looksForSecond = false;  // and when they wore out, second-hand ones were all they could pay for
  bool secondHand = false;    // the clothes they wear were somebody else's before
  std::vector<Ware> bundle;   // old clothes they have for the dealer, cast_offs and rags (sim/clothes.h)
  int32_t bundledOn = 0;      // the day they put it by
  int32_t foraged = -1;     // day they last went to look for food in the wild (sim/foraging.h)
  int32_t lastShopDay = -1;
  int32_t tradeSince = -1000;  // day the current trade was taken up

  // what they have made and not yet sold, and the materials for more (sim/goods.h)
  std::vector<Ware> store;
  std::vector<Soaking> pits;  // trades with Occupation::soakDays: made, but not ready to be sold
  std::vector<Ware> picked;   // today, for the cellar (sim/cellars.h)
  float gathered = 0;         // of what grows wild, at this pitch, and not yet booked there (Foraging::book)
  uint8_t cooked = 0;         // meals today that were cooked on the fire at home (sim/hearths.h)
  Vec2 errandAt;            // LOC_errand out of doors
  int32_t lodgesB = -1;     // an apprentice: the master's house
  int32_t calledOn = 0;     // until this minute they and a debt collector stand talking in the front room
  int32_t deskUntil = 0;    // until this minute they sit over a document (sim/contracts.h)
  uint32_t deskWith = 0;    // at the desk of this agent
  int32_t dosedAt = -100000;  // when they last took something for their health at home (Sim::treat)
  int32_t tendUntil = 0;    // until this minute they are putting a new candle in its holder (sim/candles.h)
  int8_t tendRoom = -1;     // in this room of locBuilding
  uint8_t deskSeat = 0;     // 0 the writer, then those who sign, and the witnesses
  bool shortOf = false;     // no work for want of materials
  float offered = 0;        // days of service offered today
  float forged = 0;         // forgers: days of writing that nobody has been sold yet
  float earned = 0;         // coin from sales today, less what was paid for materials
  float income = 6;         // the same per day, over the last week or so
  float slate = 0;                // coins the stallkeepers advanced them for materials

  // needs
  float skill = 15, standing = 0;
  int32_t mealsToday = 0;

  // GOAL mental state: beliefs and goals are in Sim::minds, under `id`
  static constexpr uint16_t kNoProgram = 0xFFFF;
  uint16_t program = kNoProgram;  // index into Sim::minds.tables: the trade, and for alcoholics as many further on as there are trades
  // from one half of their minute to the other, see Sim::notice and Sim::act
  uint8_t minuteOf = 0;           // Sim::Minute
  int16_t runOut = -1;            // what they used the last of (resource), and want anew
  Rng rng;
};

struct DayStats {
  int day = 0;
  int population = 0, deaths = 0, destitute = 0, relief = 0;
  float foodStock = 0, foodDays = 0, foodProduced = 0, foodConsumed = 0;
  float avgHunger = 0, avgHealth = 0, avgSecurity = 0, avgBelonging = 0, avgEsteem = 0, avgPurpose = 0;
  float avgCoin = 0, order = 0;
  int promotions = 0;
  int tradeChanges = 0;     // villagers who took up another trade
  float goodsSold = 0;      // coin spent on goods, services and tools
  float makerSales = 0;     // coin makers were paid for goods and services
  int orders = 0;           // times materials were ordered from a maker or the market
  int idleMakers = 0;       // without work for want of materials
  int poorMakers = 0;       // with less than a day's food money
  float hauled = 0;         // coin value of goods carried between towns
  int births = 0, weddings = 0, arrivals = 0, departures = 0;
  int children = 0;         // too young for a trade; not part of the population above
};

struct SimEvent {
  int32_t minute = 0;
  int level = 0;
  std::string text;
};

struct Player {
  Vec2 pos;
  float y = 0, yaw = 0, pitch = 0;
  int floor = 0;  // 1 upstairs in a building, else 0
  int cave = -1;  // index in World::caves while there is rock overhead
  bool thirdPerson = true;
  float velY = 0;
  bool onGround = true;
  int settlement = 0;
  PersonId person = kNoPerson;  // in Sim::families; the player has no Agent
  double coin = 30;
  int job = -1;
  int rank = 0;
  float standing = 0, skill = 0;
  int32_t lastShiftMinute = -100000;
  std::vector<char> joined;  // guild membership per guild index
  // the player's own belly and satchel
  float hunger = 25.f;  // 0 fed .. 100 starving
  int meals = 0;        // bought meals carried in the satchel
  std::vector<int> goods;  // non-food wares carried, indexed by Economy resource (-1..)
  int candles = 0;         // single ones, of a bundle they have opened
  std::vector<belongings::Taken> taken;  // things from where they lay, carried about
  // jobs board: one active posting at a time
  int activeJob = -1;
  std::string activePosting;
  // fighting (src/combat)
  float health = 100;        // 0 knocked out .. 100
  uint8_t weapon = 1;        // combat::WeaponId; everyone has a cudgel
  bool weaponDrawn = false;
  float bounty = 0;          // coins the watch wants from them for crimes
  // people: whom the player has talked to (by agent id), and the favour promised to one of them
  std::unordered_map<uint32_t, Acquaintance> known;
  Errand errand;
  int nobleOf = -1;          // the seat whose house raised them to the nobility, or -1
};

namespace gpu {
class Thinker;
}
struct RuleSet;
struct Body;
class Crowd;

class Sim {
 public:
  explicit Sim(int threads = 0);
  ~Sim();
  Sim(const Sim&) = delete;
  Sim& operator=(const Sim&) = delete;

  // ---- configuration & hot reload
  bool loadAssets(const std::string& assetsDir, std::string& err);
  void requestReload();
  bool reloadPending() const { return reloadFlag_.load(); }
  int reloadCount() const { return reloadCount_; }
  bool pollReload();  // applies a pending hot reload on the caller thread
  void stopWatcher();
  // The villagers think on the graphics card from now on, or again on the CPU. The island goes the same way on both.
  // False, and why, when there is no card to use. Also on when the environment says TEST_GOALS_GPU=1.
  bool thinkOnCard(bool on, std::string* why = nullptr);
  bool onCard() const { return card_ != nullptr; }

  // ---- world
  bool createWorld(const WorldParams& p, std::string* err = nullptr, std::atomic<int>* progress = nullptr, const WorldGenHooks* hooks = nullptr);
  bool regenerateWorld(const WorldParams& p, std::string* err = nullptr, std::atomic<int>* progress = nullptr, const WorldGenHooks* hooks = nullptr);

  // ---- time
  void tick();  // advance one sim minute
  void advance(int minutes) {
    for (int i = 0; i < minutes; ++i) tick();
  }
  int32_t minute() const { return minute_; }
  int hour() const { return (minute_ / 60) % 24; }
  bool onCall(const Agent& a, int hour) const;  // in their working hours, with nothing to do: free, and paid
  static constexpr int kFieldSpots = 4;       // people at work on one piece of land, 35 m square
  static constexpr int kBarnSpots = 4, kYardSpots = 8;  // and at a farmstead, indoors and round it
  int spotsIn(const Building& b) const;       // work spots of a building
  bool busySoon(const Agent& a) const {       // at work, or due there within the hour
    return onDuty(a, hour()) || onDuty(a, (hour() + 1) % 24);
  }
  bool onShift(const Agent& a) const { return inShift(a, hour()); }
  int day() const { return minute_ / 1440; }
  int minuteOfHour() const { return minute_ % 60; }
  // A year has 12 months of 10 days and starts with March. The world begins on the first of July, with the corn
  // standing high and the harvest a month away.
  static constexpr int kDaysPerYear = 120, kFirstDay = 40;
  int dayOfYear() const { return (day() + kFirstDay) % kDaysPerYear; }
  int month() const { return dayOfYear() / 10; }    // 0 March .. 11 February
  int season() const { return dayOfYear() / 30; }   // 0 spring, 1 summer, 2 autumn, 3 winter
  bool coldAtHome(const Agent& a) const;            // it is winter, and there is nothing to burn
  float tackle(const Agent& a, const Task& t) const;  // part of a catch that the state of their gear leaves them, 1 being all of it
  bool roughSea(int day) const;                     // no boat goes out
  const Task* taskOf(const Agent& a) const {
    const Occupation& o = jobs.occ(a.occ);
    return a.task >= 0 && a.task < (int)o.tasks.size() ? &o.tasks[(size_t)a.task] : nullptr;
  }
  std::string workText(const Agent& a) const;       // "reaping the winter corn", or where they work
  std::string workPlaceText(const Agent& a) const;  // "at the brewhouse", "at home", "in the fields"
  bool isNight() const { int h = hour(); return h >= 21 || h < 6; }
  static constexpr int kMinutesPerDay = 1440;
  void setHour(int h);
  void skipToDay(int dayOfYear);  // forward to the next such day, with the fields as they usually are then; nobody lives through the days between

  // ---- queries
  const std::vector<DayStats>& history() const { return history_; }
  const DayStats& lastStats() const;
  std::vector<SimEvent> events() const;
  void logEvent(int level, const std::string& text);
  int aliveCount() const { return aliveCount_; }
  int floorOf(const Agent& a) const;  // of the room they are in, 0 outdoors
  std::string householdName(int homeB) const;
  int workersOf(int settlement, int job) const;
  float priceOf(int settlement, int res) const;  // coins asked for one unit there today
  // Things that are made of one material or another (Economy::kindsOf)
  int kindFor(const Agent& a, int res, float budget) const;  // the one they would ask for: by taste and purse, and by what it costs today
  int kindFor(const Agent& a, int res) const { return kindFor(a, res, toSpare(a)); }
  int ownKind(const Agent& a, size_t want) const;            // the one they have
  void giveKind(Agent& a, size_t want, int res) const;       // and have from now on
  int madeOf(const Agent& a) const;                          // which choice of material they are working with: see Recipe::Item::picks
  int playerHas(int res) const;                              // in the pack, of whatever material
  std::vector<Ware> playerGives(int res, int qty);           // what it was made of
  float outputPrice(int settlement, const Occupation& o) const;  // today's price of its wares relative to the list price
  // goods (goods.cpp)
  std::vector<Order> orders;                      // on their way
  const std::vector<Recipe::Item>& inputsOf(const Agent& a) const {   // what today's work needs
    const Task* t = taskOf(a);
    return t && t->ownInputs ? t->inputs : jobs.occ(a.occ).inputs;
  }
  const std::vector<Recipe::Item>& outputsOf(const Agent& a) const {  // and what it makes
    const Task* t = taskOf(a);
    return t && t->ownOutputs ? t->outputs : jobs.occ(a.occ).outputs;
  }
  static bool owns(const Agent& a, int want) { return want >= 0 && (size_t)want < a.wear.size() && a.wear[(size_t)want] != Agent::kNoUse && a.wear[(size_t)want] > 0; }  // want: index into Economy::wants()
  // What charts and trinkets are good for. First guesses.
  static constexpr float kChartPace = 1.15f;  // with a chart one finds the short ways, out in the country
  static constexpr float kLuck = 0.1f;        // share of a blow or a fever that somebody with a trinket is spared
  bool hasChart(const Agent& a) const;        // one of their own, or one they have drawn
  float pace(const Agent& a) const;           // on foot, 1 being usual
  float spared(const Agent& a) const { return owns(a, econ.wantIndex(econ.trinkets)) ? 1.f - kLuck : 1.f; }  // the part of a harm that reaches them
  static int placeOfSpot(const Agent& a);     // of the kind of place where they work: which one; -1 when they hold none
  float spare(const Agent& a, int res) const; // in their store, and not needed for their own work in the next days
  static float daysIn(const Agent& a, const Recipe::Item& i);  // of work for which they have this material, or what does as well
  std::string plantPicked(const Agent& a, int res) const;      // "blackberries": which of the plants in season they are after
  bool salaried(const Occupation& o) const;       // paid by the town or the house; everybody else lives from what they sell
  float fullWage(const Agent& a) const;           // coin a minute for those
  float postWage(const Agent& a) const;           // and what the town can pay of it
  void payWage(Agent& a);                         // for a minute of work outside the usual round; main thread only
  void budget(Settlement& s) const;               // decides at night what part of the wages the town can pay tomorrow
  static float heldIn(const std::vector<Ware>& wares, int res);
  static float stored(const Agent& a, int res) { return heldIn(a.store, res); }
  static void stow(Agent& a, int res, float qty);  // puts into the store, or takes out of it
  std::vector<Ware> storeOf(int building) const;  // all that is kept there, the most first
  std::vector<Ware> pitsOf(int building) const;   // and what lies in the pits there
  std::string storeText(const std::vector<Ware>& wares, size_t most) const;  // "12 flour, 30 bread"
  std::vector<uint8_t> storeLevels() const;       // per building: how full its stores are, 0 bare .. 8 full; 255 nobody keeps any there
  float materialsCost(const Agent& a) const;      // coin for a day's materials, but for what is advanced
  bool advances(const Occupation& o, int res) const { return o.assize && (econ.def(res).raw || econ.def(res).assize); }  // corn for the miller, flour for the baker: on the slate until the evening (Sim::advanceCorn)
  std::string lacks(const Agent& a) const;        // the material whose want keeps them from working, or ""
  bool dealsIn(const Agent& a, int res) const;    // buys this import on the dock and sells it on
  std::vector<int> waresOf(const Agent& a) const;  // all they may have to sell now; for a fence also what thieves brought
  // Mending (the service `repairs`) gives a worn thing part of its life back, once. What it is best spent on: an index into
  // Economy::wants(), kTool, or kNoMend when nothing they have is both worn and worth it.
  static constexpr int kTool = -1, kNoMend = -2;
  int toMend(const Agent& a) const;
  void mend(Agent& a, int what) const;
  int mendedToDate() const { return mended_; }
  bool mints(const Occupation& o) const { return econ.coinage >= 0 && !o.outputs.empty() && o.outputs[0].res == econ.coinage; }
  double coinOnIsland() const;                    // in every purse, till, chest and bank of its people
  int townHall(int settlement) const;             // where the bank is, too; -1 if the town has none
  const Order* orderFetchedBy(const Agent& a) const;
  float heart(const Farm& f, const Field& fd, uint8_t use) const;  // what dung and clear ditches make of a harvest: 1 or more
  bool ploughing(const Agent& a) const;           // behind a team of oxen, out in the field
  float rowYaw(const Agent& a) const;             // the way the rows run where they stand
  Vec2 placeOfHerd(const Herd& h, bool* yard = nullptr) const;  // the middle of it: round its keeper on the pasture, or behind the farmhouse
  std::string fetchText(const Agent& a) const;    // "fetching flour from Tom Reed"; empty unless they are
  bool changeTrade(Agent& a, int occ);           // take up another occupation (sells the old tool, and needs another)
  int structuresIn(int settlement, const std::string& structureId) const;
  int structuresFor(int settlement, const std::string& structureId) const;  // as a guild counts them: with those like it
  float foodDays(int settlement) const;
  int agentJobAt(int agentIdx) const { return agents[(size_t)agentIdx].job; }
  double avgMsPerTick() const { return ticksRun_ ? simMsTotal_ / (double)ticksRun_ : 0.0; }
  uint64_t ticksRun() const { return ticksRun_; }
  int promotionsTotal() const { return promotionsTotal_; }
  bool canAdvanceNPC(const Agent& a) const;
  bool canEarnRank(const Agent& a) const;  // short of the next rank's skill or standing: training would help
  static int visitorLimit(const Building& b);  // how many people fit in a guild hall, tavern or temple
  int squareLimit(const Settlement& s) const;  // and on the market square or the green
  bool onFarm(int occ) const;                  // whose work is at the farmsteads
  int peopleIn(int building) const;            // now there, or on their way
  bool knows(const Agent& a, const Agent& b) const;
  bool acquainted(const Agent& a, const Agent& b) const { return knows(a, b) && !grudges.between(a.person, b.person); }  // and on speaking terms
  // walking graph of a town: the nodes from one to another (both included), false if there is no way
  bool streetPath(int sid, int fromNode, int toNode, std::vector<int>& nodes) const;
  int villageOf(const Agent& a) const { return a.homeB >= 0 ? world.buildings[(size_t)a.homeB].village : -1; }  // where they live; -1 in the town
  const Settlement& livesIn(const Agent& a) const { return world.place(a.settlement, villageOf(a)); }           // the village, or the town
  int nearestStreetNode(const Settlement& s, float x, float y) const;
  void streetChats(int32_t m);
  int pickStall(Agent& a, bool foodOnly) const;
  void startPatrolLeg(Agent& a);
  void killAgent(Agent& a);  // a violent death, outside tick()
  void buildingsChanged();   // one was added or became another: ranks, places of work and homes are looked up anew
  bool isBuilder(const Agent& a) const;  // works on the lots where houses are built
  void setHome(PersonId id, int home);  // with the children who still need them
  void entomb(Agent& a);     // puts them to bed at home at once, as Agent::Entombed
  float needValue(const Agent& a, uint8_t needId) const;  // 0..100 need value from engine state
  const goal::Bits& primaryGoalAtoms() const { return primaryGoalAtoms_; }

  // ---- taverns (taverns.cpp)
  const std::vector<Recipe::Item>& materialsOf(const Agent& a) const;  // a day's worth: what their trade takes, or what their tavern pours
  std::string tradeOf(const Agent& a) const;    // "Baker"; for those who run a tavern what they are in it
  Habit drunks;                                 // who the alcoholics are and what they do (assets/agents/drunk.xml)
  void giveProgram(Agent& a, bool afresh);      // of their trade, with the rules of an alcoholic if they are one. afresh: forgetting what they were about to do
  std::string flaskText(const Agent& a) const;  // "Drinks too much, and carries a flask of ale"; empty for others
  std::string drinkText(const Agent& a) const;  // "with a mug of ale, merry"; empty if there is nothing to tell

  // ---- family (bloodlines.cpp)
  PersonId personOf(int agent) const { return agent >= 0 && (size_t)agent < agents.size() ? agents[(size_t)agent].person : kNoPerson; }
  // Marries two people; b moves in with a, to another town if need be. Until a place is free there, which takes a night
  // or two, b has no agent. False if they cannot marry (Families::canWed).
  bool wed(PersonId a, PersonId b);

  // ---- player
  Player player;
  void startPlayer();
  bool playerMayCourt(const Agent& a) const;      // both free, of age and not related
  enum class Courted : uint8_t { Yes, No, TooSoon, TooOld, TooHigh, NoMoney };
  Courted playerPropose(uint32_t agent);          // and marries them if they say yes
  const Building* hallNearPlayer(float maxDist) const;  // the hall whose door you stand at, or face
  int guildHallNearPlayer(float maxDist) const;  // job index of guild hall whose door is near the player, or -1
  void updatePlayerSettlement();  // the town the player is in; open countryside keeps the last one
  bool playerJoinGuild(int job, std::string* msg);   // one guild at a time
  bool playerLeaveGuild(int job, std::string* msg);  // forfeits rank, standing and any open posting
  bool playerPromote(int job, std::string* msg);
  bool playerCommission(int job, const std::string& structureId, std::string* msg, bool loan = false);
  bool playerWorkShift(int job, std::string* msg);
  double guildHas(int town, int job) const;               // in its chest; for the town's own people what is in the town's
  void toGuild(int town, int job, double coin);           // fees, and what its goods fetch
  double fromGuild(int town, int job, double coin);       // as much of it as there is. The town makes up what is missing, but not for the underworld
  double guildCanPay(int town, int job) const;
  std::string shiftMakes(int job);                        // what the player's day of work for the guild comes to, "4.0 tools"
  static constexpr double kGuildPrice = 0.88;             // of the price in the market, as for any maker
  double guildSells(int town, int job, int res, float qty);  // puts goods on the stalls, for the guild's purse: what came in
  static constexpr double kTidings = 2.0;                 // coins a town gives somebody who comes with news from another
  bool playerDoCommission(int job, std::string* msg);
  bool playerBuyResource(int res, float qty, std::string* msg);  // bulk purchase at the town market
  std::string promotionBlocker(int job) const;
  bool playerBuy(int stallBuildingIdx, std::string* msg);  // buy one unit at a market stall
  // Things lying about (sim/belongings.h). Whoever takes what is not theirs steals it, see Taken::stolen.
  bool playerTake(int building, const belongings::Thing& t, std::string* msg);
  bool playerSetCandle(int building, int stick, std::string* msg = nullptr);  // into an empty holder: Candles::House::sticks
  bool playerHasCandle() const;
  bool playerPutBack(size_t taken, std::string* msg);     // where it lay
  bool playerBuyThing(int building, const belongings::Thing& t, std::string* msg);  // from a stall, or from a maker who is there
  int sellerOf(int building, const belongings::Thing& t) const;  // the agent who would sell it now, or -1
  float playerLoad() const;                                // kg carried
  float playerStrength() const;                            // and how much of it is too much to pick up another thing
  bool playerBuyWare(int res, std::string* msg);           // one unit of anything sold in the town the player is in
  bool playerEat(std::string* msg);                         // eat a meal from the satchel
  // jobs board: accept a posting, deliver its wares at the guild hall, or abandon it
  bool playerAcceptJob(int job, const std::string& postingId, std::string* msg);
  bool playerFinishJob(int job, std::string* msg);
  bool playerAbandonJob(std::string* msg);
  const BoardPosting* activePosting() const;  // nullptr when no posting is held
  int playerStructureRank(int job, const std::string& structureId) const;

  // ---- talking to villagers (dialogue.cpp)
  const Body* villagerInFront(const Crowd& crowd) const;  // somebody awake within reach whom the player is facing, or nullptr
  bool startTalk(const Body& who, Conversation& c);  // the villager stops and turns to the player
  void talkChoose(Conversation& c, size_t option);
  void endTalk(Conversation& c);
  const Acquaintance& acquaintance(uint32_t agent) const;
  Errand errandFrom(const Agent& a) const;     // the favour this villager would ask today; kind None if nothing
  bool errandReady(uint32_t agent) const;      // the player has what this villager is waiting for
  std::string errandText() const;              // "Bring 1 candles to ..."; empty without an errand
  bool errandLapsed(std::string* msg);         // ends an errand that is overdue or whose villager has died

  // ---- data
  World world;
  Farmland farmland;
  Fishery fishery;
  WorldStats worldStats;
  ThreadPool pool;
  Economy econ;
  Jobs jobs;
  Maslow maslow;
  Dialogue dialogue;
  Nobility nobility;
  Feuds feuds;
  Remedies remedies;                 // what the towns do about goods that stay dear
  Planning planning;                 // new buildings, and the banks that lend for them
  Families families;
  Debts debts;                       // small loans, collectors, and those who lost everything
  Sales sales;                       // and what everybody has sold
  Contracts contracts;               // what is written down: loans, warrants, marriages, guild books
  Leases leases;                     // who a home belongs to, and the rent
  Apprentices apprentices;           // young people sent off to learn what their village or town lacks
  Elders elders;                     // of the villages, who call their neighbours together
  Grudges grudges;                   // between villagers who fell out: they refuse each other's requests
  Foraging foraging;                 // those short of coin, who look for food in the wild
  Shows shows;                       // musicians, jugglers and storytellers, and who listens
  Taverns taverns;                   // who keeps them, and the drinks
  Livestock livestock;               // cattle, sheep and goats
  Stables stables;                   // every horse that is not on a farm: who owns it, where it stands, who sells it
  Arms arms;                         // the armour of soldiers, the watch and knights
  Clothes clothes;                   // what becomes of worn-out clothes
  Heirlooms heirlooms;               // what the dead leave, and used things
  Candles candles;                   // in every room, and who puts in new ones
  Cellars cellars;                   // the harvest of everything but the corn, and how long it lasts
  Hearths hearths;                   // which homes have something to burn
  Comforts comforts;                 // what laundry, housework, shaves and prayers do, and who mourns
  struct Used {                      // since the world began
    long visits = 0, doses = 0;      // to the healer, and how many of those got a dose of a potion
    long bandages = 0;               // and, of the others, a clean bandage
    long atHome = 0, elixirs = 0;    // doses and elixirs taken at home
    double water = 0, carried = 0;   // buckets that the trades bought, and those they went to the well for
    long filled = 0, dry = 0;        // street lanterns given oil for the night, and those for which there was none
  } used;
  Dairy dairy;                       // dairymaids, milkmen and their rounds
  Outfitters outfitters;             // the adventurers' shop, and what they carry
  Rustlers rustlers;                 // who drives off beasts at night, and the sellswords who guard them
  FoldTables tables;                 // of those who sell on the market
  Thefts thefts;                     // who takes what is not theirs, and what those do who see it
  Expeditions expeditions;           // adventurers who camp in the mountains, and climb
  Woodland woodland;                 // what has been felled in the forests, and how far it has grown back
  Mines mines;                       // what is left in the mines, quarries and clay pits
  Hoards hoards;                     // what is left in old graves and hidden places
  Hunting hunting;                   // the wild animals, and who shoots them
  Goldfields gold;                   // the gold in the hills, from the scouts to the coin
  Harbour harbour;                   // the spice ship, and the mint
  Pets pets;                         // cats, dogs and mice
  Diplomacy diplomacy;               // war, peace and grudges between humans, dwarves, goblins and orcs
  std::vector<std::string> tidings;  // what is told of beasts and other folks, the newest last; villagers pass it on
  std::vector<Agent> agents;
  Minds minds;                       // what they believe, want and decide
  util::Log log;

  // The villagers, in order, for whom test(agent) holds now. Looked for by all threads at once, so the test may change
  // nothing but that villager. What a step of the minute does to them it does one after the other, as the order matters.
  template <class Test>
  void sift(std::vector<int>& out, Test&& test) {
    constexpr size_t kPart = 192;
    const size_t parts = (agents.size() + kPart - 1) / kPart;
    if (sifted_.size() < parts) sifted_.resize(parts);
    pool.parallelFor(parts, 1, [&](size_t c, int) {
      std::vector<int>& mine = sifted_[c];
      mine.clear();
      for (size_t i = c * kPart, e = std::min(agents.size(), i + kPart); i < e; ++i)
        if (test(agents[i])) mine.push_back((int)i);
    });
    out.clear();
    for (size_t c = 0; c < parts; ++c) out.insert(out.end(), sifted_[c].begin(), sifted_[c].end());
  }
  std::vector<std::vector<int>> sifted_;
  void sendOff(Agent& a, int building) { startMove(a, LOC_errand, building); }  // on an errand; building -1: to Agent::errandAt
  void eatOutside(Agent& a);             // a meal from the larder or the food pack, wherever they are
  void feedChildren();                   // part of familyNight

 private:
  friend class Candles;
  friend class Cellars;
  friend class Contracts;
  friend class Dairy;
  friend class Stables;
  friend class Arms;
  friend class Heirlooms;
  friend class Debts;
  friend class Leases;
  friend class Apprentices;
  friend class Elders;
  friend class Outfitters;
  friend class Rustlers;
  friend class Expeditions;
  friend class Hoards;
  friend class Goldfields;
  friend class Foraging;
  friend class Harbour;
  friend class Hunting;
  friend class Woodland;
  friend class Feuds;
  friend class Planning;
  friend class Remedies;
  friend class Taverns;
  friend class Thefts;
  friend class FoldTables;
  friend class Nobility;  // moves households into their manors
  struct ThreadDelta {
    int sid0 = 0, sidN = 0;            // the settlements this chunk's agents live in
    std::vector<float> stock;          // settlements * R (only sid0 .. sid0 + sidN are used)
    std::vector<float> demand, supply; // same layout
    std::vector<double> marketCoin;    // per settlement
    std::vector<float> retail;         // sold over the counter of a stall; laid out like stock
    std::vector<float> services;       // coin paid for services; laid out like stock
    std::vector<double> treasury;      // per settlement
    std::vector<double> wagesDue, wagesPaid;
    std::vector<double> foodProd;      // food units produced
    std::vector<double> foodCons;      // food units consumed
    std::vector<float> empties;        // barrels emptied
    std::vector<double> coinSpent;     // coin spent by consumers at markets
    std::vector<int> relief;
    std::vector<int> deaths;
    std::vector<float> order;          // public safety contribution
    int meals = 0, promotions = 0;
    int hot = 0, cold = 0, tavernHot = 0, tavernCold = 0;  // see Hearths
    double fuelForMeals = 0;
    Used used;
    double sold = 0;
    double minted = 0, clipped = 0;
    int mended = 0;
    std::vector<std::pair<int, int>> guests;  // who has reached another town, and which
  };

  struct MbNeed {
    int flatIdx = -1;
    uint8_t needId = 0;
    uint16_t goal = goal::kNoAtom, altGoal = goal::kNoAtom;
    std::vector<std::pair<uint16_t, uint16_t>> jobGoals;  // (jobIndex, goalAtom)
  };
  struct MbLevelInfo {
    std::vector<int> mbIdx;
  };
  struct RuleFile {
    std::string path;
    int64_t mtime = 0;
  };

  bool loadRuleSet(RuleSet& rs, std::string& err, bool verbose);
  bool applyReload(std::string* err);
  bool reloadFitsWorld(const RuleSet& rs, std::string& err) const;
  void buildVariantLookup();
  void spawnAgents();
  void resetDayAccumulators();
  void finishDay();
  void watcherLoop();
  void rebuildWatched(bool record);

  // A villager's minute. They notice how they are and what is round them; they think (Minds::think); and they act.
  // notice() and think() touch nobody else, so all may notice before the first one thinks, as a graphics card needs it.
  enum Minute : uint8_t { MI_none, MI_listens, MI_acts };  // what is left to do after notice()
  void notice(Agent& a, ThreadDelta& td, int32_t m, int hour, bool isNight, bool isShift, int day);
  void act(Agent& a, ThreadDelta& td, int32_t m, int hour, bool isShift);
  void fillPercepts(const Agent& a, int hour, bool isNight, bool isShift, int day);
  bool inShift(const Agent& a, int hour) const;
  bool lingers(Agent& a, int32_t m) const;  // would like to leave the tavern, but not yet
  bool onDuty(const Agent& a, int hour) const { return inShift(a, hour) && !onCall(a, hour); }
  void onCallWage(Agent& a, ThreadDelta& td);  // paid all the same
  void execVerb(Agent& a, uint8_t verb, ThreadDelta& td, int32_t m, bool isShift);
  void doEat(Agent& a, ThreadDelta& td, int32_t m);
  void doBuyFood(Agent& a, ThreadDelta& td);
  void doWork(Agent& a, ThreadDelta& td, int32_t m);
  int foodsByPrice(const Agent& a, std::array<int, 16>& order, bool cooked = false) const;  // cooked: with what the bakers, cooks and salters make
  void doShop(Agent& a, ThreadDelta& td);
  float toSpare(const Agent& a) const;  // coin for belongings, after food and materials
  void wearOut(Agent& a);           // a day's wear on what the agent owns
  void choosePitch(Agent& a, uint32_t salt);  // a free spot out of doors, starting the search at a place that depends on the salt
  bool spotAt(int town, uint8_t at, int place, int slot, Vec2* p) const;
  int placesFor(int town, uint8_t at, int* slots) const;
  void leaveSpot(Agent& a);
  void countSpots();                // from scratch, once a night: the dead have left theirs
  void movePitches();               // every minute, for those whose work takes them from place to place
  void findPitches();
  void findStages();
  void findWells();                 // how far everybody at work has to go for a bucket of water
  float carriesWater(Agent& a, const Occupation& oc, float flow, ThreadDelta& td);  // the part of the day that is left for the work
  void mapWorkplaces();             // which buildings each kind of workplace has in each town
  void setWorkplace(Agent& a);      // the building of their trade if the town has one, else home or a pitch
  void changePlaces();              // every hour: who goes on to work somewhere else, and which patient is next
  void callToHalls();               // each guild hall gets a few of its senior members for the day
  void startFarms();
  void planWork();                  // gives everybody whose trade has a calendar their task for the day
  void bookFarm(int farm, const std::vector<Agent*>& hands);
  void tendHens(Farm& f, Agent& buyer, float keep, int doy);
  float feedFor(const Farm& f, Agent& buyer, float feed, int res, float forCorn);
  // src/sim/teams.cpp: the ox teams, the dung and the ditches
  void startTeams();                     // the ploughs and oxen every farm has on the first day
  void layDung();                        // what the herds left at the farms since last night
  void yokeTeams(const std::vector<std::vector<Agent*>>& crews);  // who walks behind the plough today
  float oxHayUntilGrass(const Farm& f, int doy) const;
  float plough(Farm& f, float work);     // days of work, at the pace of a team as far as there are teams
  void cartDung(Farm& f, Field& fd, float work);
  void clearDitches(Farm& f, float work);
  void mendTools(Farm& f, const std::vector<Agent*>& hands, float work);
  void keepTeams(Farm& f, const std::vector<Agent*>& hands, int doy);  // fodder, old age, and new ones
  bool farmPays(const std::vector<Agent*>& hands, float coin);         // all of them together, or nobody
  void sellFromFarm(int farm, const std::vector<Agent*>& hands, int doy);
  void planFarm(int farm, std::vector<Agent*>& hands);
  void giveFarmSpots();                 // a piece of land, or a place at the farmstead, with room for each
  void farmPitch(Agent& a, int32_t m);  // where they stand in the field at this minute
  void startFishing();
  void planBoats();                     // books the day of every boat and gives its crew their work for the next
  void buyBoats();                      // of the crews whose boat is past mending, and of new ones
  int dueTask(const Agent& first, size_t hands, const std::vector<float>& ready, uint64_t key);  // gear that has to be got ready again, or -1
  void readyGear(const Task& t, size_t index, size_t of, float work, std::vector<float>& ready) const;
  void sailBoats();                     // every minute: who goes aboard, and where the boats are
  void settleBoats();                   // as they would be at this hour, after a jump in time
  bool takes(const Agent& a, const Task& t) const;  // whether it is among what they can do this month in their town
  int pickTask(const Agent& a, uint64_t key) const;  // one of those, or -1
  Vec2 waterPitch(const Agent& a, uint32_t salt) const;  // where a fisher stands for today's task
  void placeStore(Agent& a);
  void stockWorkshops();
  void placeOrders(int32_t m);          // every hour: makers short of materials send for more
  void runOrders(int32_t m);
  bool freeToFetch(const Agent& a, int32_t m) const;
  void placeDrives(int32_t m);          // every hour: butchers short of beasts send for them
  void runDrives(int32_t m);
  void arriveWith(Drive& d);
  void settleDrives();
  void settleOrders();                  // whatever is still under way arrives
  void haggle(const Agent& a, const Agent& b, int32_t until);  // a word at the counter, if both are there
  void pickUp(Order& o);
  bool sendFor(Agent& a, const Recipe::Item& wanted, float days);
  void paySlate(Agent& a, float coin);  // of what they owe the stallkeepers for materials
  void takeFor(Agent& a, int res, float coin);  // coin for wares sold: a part goes to the slate
  void deliver(Order& o);
  void sellUp(Agent& a);
  void sellToMarket();
  void spoil();                          // what is too old to be eaten is thrown away
  void advanceCorn();                    // the millers get tomorrow's corn, and the bakers their flour
  void returnBarrels();                  // the empty ones, to those who fill them
  void liftPits();                      // every night: what has soaked long enough goes into the store
  void settlePrices();
  float foodTarget(const Settlement& s, int food) const;
  void tradeBetweenTowns();
  void changeTrades();
  void die(Agent& a, ThreadDelta& td);

  // family
  void foundFamilies();                  // gives the agents just made their names, relatives and homes
  void familyNight(DayStats& d);         // births, deaths, weddings, inheritance, and who comes of age
  void bequeath(PersonId id, float coin, float larder);
  bool suits(const Person& p, int occ) const;
  int postsAt(int building) const { return (size_t)building < posts_.size() ? posts_[(size_t)building] : 0; }  // people who have their work spot there
  float onOffer(int town, int res) const;  // on the stalls, and last night in the makers' own stores
  void takeSlot(int agent, PersonId id, int occ);
  void vacate(int agent, int32_t day);
  void fillPlaces(int32_t day);
  bool tooOldFor(PersonId id, int occ) const;  // soldiers, the watch, the fire brigade and those who roam
  void retire();                         // the old among them change places with somebody young
  void settleCouple(PersonId stays, PersonId comes);
  int roomiestHome(int town) const;                // in the town or one of its villages
  int roomiestHome(int town, int village) const;   // there alone; -1 if it has no home
  int roomIn(int home) const;                      // how many more grown people it has beds for
  void moveNearWork(int32_t day);                  // farm hands find a home in their village, others in the town
  void makeBeds(int home);
  int nobleOcc() const { return jobs.occIndex("noble"); }
  std::vector<PersonId> chooseHouse(const Settlement& s, const std::vector<PersonId>& people, int places);  // the noble family of a new town
  void joinHouse(PersonId id, int seat, bool children);  // by marriage, or called back to inherit
  void playerJoinsHouse(int seat);        // with husband or wife and children, if any
  void leaveHouse(PersonId id);          // a younger child makes their own way
  int commonTrade(const Person& p, int town, Rng& r) const;  // one they could take up, or -1
  int noblePlaces(int town) const;       // the lord's included
  void nobleNight(DayStats& d);          // marriages of the noble houses, and those who leave them
  std::vector<PersonId> movers_;         // married into another town and waiting for a place there
  bool tryPromoteNPC(Agent& a, ThreadDelta& td);

  // conversation
  TalkTags talkTags(const Agent& a, bool indoors) const;
  TalkVars talkVars(const Agent& a) const;
  std::string talkLine(Conversation& c, const std::string& section, const TalkVars& extra = {}, const TalkTags& also = {}) const;
  std::string familyTalk(Conversation& c) const;
  std::string rumour(Conversation& c) const;
  void talkOptions(Conversation& c) const;
  const Grudges::Grudge* prayersFor(const Agent& a) const;  // the grudge against the player that this villager could pray over, if that is their trade
  float prayerPrice(int town) const;
  void dropErrand();

  // movement
  int roomFor(const Agent& a, const Building& b) const;
  int bedOf(const Agent& a, const Building& b) const;  // index into b.furniture, or -1
  void placeIndoors(Agent& a);
  Vec2 seatAt(const Agent& a, const Building& b, int room) const;  // round the desk, or before the altar
  const Building* publicBuilding(int sid, const std::string& structureId, int village = -1) const;
  Vec2 locPoint(const Agent& a, uint8_t loc, int* buildingIdx) const;
  bool startMove(Agent& a, uint8_t loc, int buildingIdx);
  void visit(Agent& a, uint8_t venue);   // sets off if there is room, else asks
  void admitVisitors(int32_t m);         // answers those who asked, in one thread
  uint8_t outing(const Agent& a, int hour) const;  // where they spend this part of their free time: a Loc
  float squareRadius(const Settlement& s) const;   // of the open space inside the ring of stalls
  bool roadTo(int from, int destSettlement, std::vector<Vec2>& out) const;
  bool startTravel(Agent& a, int destSettlement);
  void advanceMovement(Agent& a, ThreadDelta& td, int32_t m);
  void policePatrolTick(Agent& a, ThreadDelta& td, int32_t m);
  void streetWage(Agent& a, ThreadDelta& td);
  void lampRound(Agent& a, ThreadDelta& td, int32_t m);
  bool fillLantern(int sid, ThreadDelta& td) const;
  void treat(Agent& a, ThreadDelta& td, int32_t m) const;
  bool buildMinds(std::string& err);  // after the programs or the needs have changed
  void shareLanterns();   // among the living lamplighters of each town
  void settleLanterns();  // as they would be at this hour, after a jump in time

  enum PAtom : uint8_t {
    PA_at_home, PA_at_work, PA_at_market, PA_at_guild, PA_at_plaza, PA_at_tavern, PA_at_healer,
    PA_at_temple, PA_at_well, PA_is_night, PA_is_shift, PA_is_winter, PA_is_weekend, PA_has_work,
    PA_travelling, PA_errand, PA_has_explored, PA_no_room_guild, PA_no_room_tavern, PA_no_room_temple, PA_no_room_plaza,
    PA_outing_home, PA_outing_tavern, PA_outing_temple, PA_outing_plaza, PA_before_work, PA_drinking, PA_cold_home, PA_COUNT
  };
  uint16_t pa_[PA_COUNT] = {};
  uint16_t gSleep_ = 0, gRest_ = 0, gEat_ = 0, gBuyFood_ = 0, gDrink_ = 0, gHeal_ = 0, gWarmUp_ = 0,
             gWork_ = 0, gSocialize_ = 0, gStudy_ = 0, gTrain_ = 0, gAdvance_ = 0, gExplore_ = 0, gEarn_ = 0;
  goal::Bits primedGoalMask_;

  int32_t minute_ = 0;
  std::vector<DayStats> history_;
  DayStats emptyStats_;
  mutable std::mutex logMu_;
  std::vector<SimEvent> events_;
  std::atomic<int> aliveCount_{0};
  uint64_t ticksRun_ = 0;
  double simMsTotal_ = 0;
  int mended_ = 0;
  int promotionsTotal_ = 0;

  // rolled-over accumulators for the current day
  double daySold_ = 0, dayHauled_ = 0;
  int dayTradeChanges_ = 0;
  double dayMakerSales_ = 0;
  int dayOrders_ = 0;
  std::vector<float> retail_;        // settlement * resources: sold at the stalls today

 public:
  struct FoodTally {
    double spoilt = 0, spoiltToday = 0;        // food units thrown away
    std::vector<double> spoiltOf;              // units of each ware
    double pottage = 0, meals = 0;             // food units bought at the stalls: of corn, and in all
    double barrelsBack = 0, barrelsWorn = 0;
  } larderTally;

 private:
  std::vector<double> serviceCoin_;  // settlement * resources: paid for services today, in the market's till until night
  std::vector<float> shelves_;       // the same layout: finished wares in the makers' own stores last night
  std::vector<std::vector<Vec2>> shore_, woods_;  // per settlement: places to fish or fell
  std::vector<std::vector<Vec2>> gates_, roads_, wilds_, stages_;  // where roads leave the town, places along them, lonely ones, and those with room for a crowd
  std::vector<int> posts_;                        // building -> people who have their work spot there
  std::unordered_map<uint64_t, uint16_t> spots_;  // outdoor place -> which of its spots are taken
  std::vector<std::vector<int>> sites_;           // settlement * Jobs::sites -> buildings to work in
  std::vector<std::vector<int>> homes_, bigHouses_;  // per settlement
  int dayPromotions_ = 0, dayDeaths_ = 0, dayRelief_ = 0, dayMeals_ = 0;
  double dayFoodProd_ = 0, dayFoodCons_ = 0;
  bool dayStarted_ = false;

  // hot reload
  std::string assetsDir_;
  std::unique_ptr<RuleSet> pending_;
  std::mutex pendingMu_;
  std::atomic<bool> reloadFlag_{false};
  std::atomic<bool> stopWatcher_{false};
  std::mutex watcherMu_;  // with watcherCv_: wakes the watcher at once when it has to stop
  std::condition_variable watcherCv_;
  std::thread watcher_;
  int reloadCount_ = 0;
  std::vector<RuleFile> watched_;
  bool scanFiles();

  // snapshot of market stock at the start of a tick (read-only inside the parallel phase)
  std::vector<float> wellTrip_;  // by building: minutes to the nearest well and back
  std::vector<float> snapshot_;
  std::unique_ptr<gpu::Thinker> card_;  // null: they think on the CPU
  std::vector<float> townFood_, breadPrice_;  // per settlement, as everybody sees them this minute
  std::vector<int> crowdIn_, crowdOn_;  // admitVisitors: people per building, and per market square or village green
  std::vector<ThreadDelta> chunkDeltas_;
  int chunkSize_ = 48;

  // GOAL plumbing
  std::vector<std::shared_ptr<const goal::Program>> programs_;  // per job index
  std::vector<std::shared_ptr<const goal::Program>> drunkPrograms_;  // the same with the rules of alcoholics added
  std::unordered_map<uint16_t, uint8_t> verbMap_;
  goal::Bits primaryGoalAtoms_;
  std::vector<MbNeed> mbNeeds_;  // in Maslow level order
  std::vector<MbLevelInfo> mbLevels_;
  // canAdvanceNPC: [settlement * rankCount_ + rankFirst_[job] + rank], see refreshStructures
  void refreshStructures();
  std::vector<uint8_t> structureReady_;
  std::vector<size_t> rankFirst_;
  size_t rankCount_ = 0, structuresSeen_ = 0;
  std::vector<uint8_t> needToMb_;  // NeedId -> index into mbNeeds_ (or 0xFF)
  uint16_t atomEarn_ = goal::kNoAtom, atomAdvance_ = goal::kNoAtom, atomTrain_ = goal::kNoAtom;

  // name pools
  int settlementNoiseCursor_ = 0;
};
