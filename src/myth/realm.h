#pragma once
// The other peoples and beasts of the island, evil and good. Like villagers they have names, homes, needs and a day of
// their own, wherever the player is: goblins and orcs in camps and dwarves in the mountains make wares, send caravans
// to market in peace and raiders in war (sim/diplomacy.h); werewolves and vampires are villagers by day; unicorns heal
// and treants guard the forests.
//
// Two clocks drive them. live() is the life of the whole island, a minute at a time (realm.cpp). Whoever is near the
// player has a body that walks and fights in real time by the rules of combat/duel.h (bodies.cpp), and live() then only
// decides what they want, not where they are. Nothing here knows about drawing (game/myth_view.cpp).
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "combat/skirmish.h"
#include "core/rng.h"
#include "sim/belongings.h"
#include "sim/diplomacy.h"

namespace myth {

enum Race : uint8_t { RC_goblin = 0, RC_orc, RC_dwarf, RC_werewolf, RC_vampire, RC_unicorn, RC_treant, RC_COUNT };

struct Breed {
  const char* name;
  const char* plural;
  bool evil;
  uint8_t folk;           // Folk, or FK_none for those without a society
  float armour, skill;
  uint8_t weapon;         // combat::WeaponId
  float height, girth;    // metres; girth: from the middle to where others have to stop
  float walk, run;        // metres per second
  float notice;           // metres at which they go for somebody
  int least, most;        // in a band
  int sleepFrom, sleepTo; // hours
};
const Breed& breed(uint8_t race);

enum Deed : uint8_t {
  DD_sleep = 0, DD_rest,  // by the fire, or rooted to the spot
  DD_eat, DD_work,        // the trade of the camp; grazing; tending trees
  DD_stroll, DD_travel,   // with a party
  DD_trade, DD_plunder,
  DD_prowl,               // a werewolf or vampire looking for somebody
  DD_dead
};
const char* deedName(uint8_t deed);

struct Being {
  std::string name;
  Race race = RC_goblin;
  int band = 0;
  int agent = -1;         // werewolves and vampires: the villager they are by day
  PersonId person = kNoPerson;  // and who that is: agent indices go to somebody else after a death
  bool chief = false, woman = false;
  bool present = true;    // false while they are only a villager
  bool inParty = false;
  uint32_t seed = 0;
  combat::Fighter f;      // where they are, and their health
  float hunger = 20;
  Deed deed = DD_rest;
  Vec2 spot, goal;        // their place in the camp; where they want to be now
  int32_t until = 0;      // sim minute at which they think of something else
  int32_t died = 0;
  // the body
  bool near = false;
  int target = combat::kNobody;  // combat::kPlayer, an agent, or combat::kMyth - index
  bool fleeing = false, noticed = false;
  float think = 0, react = 0, hold = 0, strafe = 1, bored = 0, downFor = 0, stuck = 0;
  std::vector<Vec2> route;       // through the streets
  Vec2 routeTo{-1e9f, 0};

  bool alive() const { return deed != DD_dead; }
};

struct Party {
  enum Kind : uint8_t { None = 0, Caravan, Raid, Theft } kind = None;
  enum Stage : uint8_t { Out = 0, There, Back } stage = Out;
  int town = -1, band = -1;      // whom they visit: a settlement or another band
  Vec2 goal;
  int32_t since = 0, until = 0;
  float food = 0, coin = 0;      // booty; food only from another camp
  std::vector<Ware> wares;       // and from a town
  belongings::Tags tags;         // whose that is, and who has it now
};

struct Band {
  Race race = RC_goblin;
  std::string name;              // of the camp, hold, glade or grove
  Vec2 home;
  std::vector<Vec2> tents;       // or halls, in a ring round the fire; nobody walks through them
  int first = 0, count = 0;      // of beings()
  float food = 0, coin = 0;
  std::vector<float> goods;      // per Economy resource
  Party party;
  int32_t nextTrade = 0;
  bool known = false;            // on the player's map
  int32_t passage = 0;           // the player is left alone until this minute
  int32_t angry = 0;             // or fought on sight until this one
  float halt = -1;               // seconds the player still has to answer them; below 0 nobody has asked
};

struct Tally {  // since reset, for the long view
  int caravans = 0, stoneLoads = 0, campTrades = 0, raids = 0, thefts = 0, villagersHurt = 0, villagersKilled = 0, fallen = 0, healed = 0;
  int woodcuttersMoved = 0;
  double foodBought = 0, foodStolen = 0, coinStolen = 0, returned = 0, waresSold = 0, stoneSold = 0;
};

enum class Say : uint8_t { Who, News, Plea, Toll, Threaten, Fight, Gift, Trade, Buy, SellMeal, Accuse, Blood, Back, Farewell };
struct Parley {
  struct Said { bool player = false; std::string text; };
  struct Choice { Say act = Say::Farewell; std::string text; int res = -1; bool enabled = true; };
  bool open = false;
  int who = -1;
  bool trading = false;
  std::vector<Said> log;
  std::vector<Choice> choices;
  int turn = 0;
};

class Realm : public combat::Beasts {
 public:
  void reset(Sim& sim);
  bool loadLines(const std::string& assetsDir, std::string* err);
  void live(Sim& sim);      // catches up with the minutes of the simulation; call it after ticking

  const std::vector<Being>& beings() const { return beings_; }
  const std::vector<Band>& bands() const { return bands_; }
  const Tally& tally() const { return tally_; }
  std::vector<std::string> takeNews();   // wars, raids and wonders worth telling the player at once
  static bool fullMoon(int day) { return day % 8 < 3; }   // werewolves turn on three nights in eight
  static constexpr float kTent = 1.7f;
  bool inTent(Vec2 p, float body) const;
  int nearestBand(Vec2 p, float maxDist, int race = -1, bool knownOnly = false) const;
  bool hostile(const Sim& sim, const Being& b) const;     // would they go for the player?
  std::string booty(const Sim& sim, const Being& b) const;  // "5 bread and 2 coins that belong to the market of Ashford"; empty without any
  void discover(int band) { bands_[(size_t)band].known = true; }

  // talking (parley.cpp)
  int inFront(const Sim& sim) const;     // index of whoever the player is facing within reach, or -1
  bool startParley(Sim& sim, int being, Parley& p);
  void choose(Sim& sim, Parley& p, size_t choice);
  void endParley(Parley& p);

  // combat::Beasts (bodies.cpp)
  void step(Sim& sim, Crowd& crowd, combat::Skirmish& fight, combat::Fighter& player, float dt, std::vector<combat::Event>& out) override;
  bool struck(Sim& sim, combat::Skirmish& fight, combat::Fighter& player, float t0, float t1, float within, std::vector<combat::Event>& out) override;
  void struckBy(Sim& sim, combat::Skirmish& fight, int agent, combat::Fighter& villager, int beast, float t0, float t1, std::vector<combat::Event>& out) override;
  const combat::Fighter* fighter(int beast) const override;
  int hunterOf(int agent, Vec2 at) const override;
  int threats() const override;
  void calm() override;
  std::string beatPlayer(Sim& sim) override;

  static constexpr float kNear = 320.f;  // bodies within this distance of the player

 private:
  // ---- the life of the island (realm.cpp)
  // Where a race makes its home. The only place that knows about the lie of the land.
  bool findSite(const World& w, Race r, Vec2* at, std::string* name);
  void settle(Sim& sim, Race r, int bands);
  void chooseCursed(Sim& sim, Race r, Being& b);
  void minute(Sim& sim, int32_t m);
  void daily(Sim& sim, int32_t m);
  void borderQuarrels(Sim& sim, int32_t m);
  void campLife(Sim& sim, Being& b, int32_t m, int hour);
  void nightLife(Sim& sim, Being& b, int32_t m, int hour);
  void planParty(Sim& sim, int band, int32_t m, int hour);
  void runParty(Sim& sim, int band, int32_t m);
  void sendParty(Band& b, Party p, int size, int32_t m);
  int stoneTown(const Sim& sim, const Band& b) const;
  void barter(Sim& sim, Band& b, Settlement& s);
  void barter(Sim& sim, Band& a, Band& b);
  void plunder(Sim& sim, Band& b, int32_t m);
  void giveBack(Sim& sim, Band& b);  // what a party had when the last of them fell
  bool hurtSomebody(Sim& sim, int settlement, Vec2 at, float reach, float deadly, uint8_t race, std::string* who);
  void slain();           // a villager killed by one of these
  void fell(Being& b, int32_t m);
  void news(Sim& sim, const std::string& text, bool aloud = false);
  int living(const Band& b) const;
  int32_t minuteNow_ = 0;

  // ---- bodies (bodies.cpp)
  struct Scene { Sim& sim; Crowd& crowd; combat::Skirmish& fight; combat::Fighter& player; std::vector<combat::Event>& out; };
  int idOf(const Being& b) const { return combat::kMyth - (int)(&b - beings_.data()); }
  Being* being(int id);
  const Being* being(int id) const;
  bool enemies(const Sim& sim, const Being& a, const Being& b) const;
  bool preysOn(const Sim& sim, const Being& b) const;   // on villagers
  void act(Scene& s, Being& b, float dt);
  void lookFor(Scene& s, Being& b);
  void hail(Scene& s, Being& b, float dt);
  void fightOn(Scene& s, Being& b, const combat::Fighter& foe, float dt);
  void goAbout(Scene& s, Being& b, float dt);
  void walk(const World& w, Being& b, Vec2 dir, float speed, float dt);
  void keepApart(const World& w, Being& b, Vec2 player);
  void swing(Scene& s, Being& b, float t0, float t1);
  void wounded(Sim& sim, Being& b, bool felled, int by, std::vector<combat::Event>& out);
  void anger(Sim& sim, Being& b);
  void drop(Being& b);                  // forgets whom it was after

  std::string line(const std::string& race, const std::string& topic, uint64_t salt) const;
  void topics(const Sim& sim, Parley& p) const;
  void wareList(const Sim& sim, Parley& p) const;

  std::vector<Being> beings_;
  std::vector<Band> bands_;
  std::vector<std::vector<std::pair<int, float>>> makes_;  // per race: resource and units a day each
  std::map<std::string, std::vector<std::string>> lines_;
  std::vector<std::string> news_;
  Tally tally_;
  Rng rng_;
  int lastFoe_ = -1;       // whoever struck the player last
  float scan_ = 0;
  bool safe_ = false;      // the player is indoors
};

}  // namespace myth
