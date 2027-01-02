#pragma once
// Taking what belongs to others, and what those who see it do.
//
// A thing leaves its place only through belongings::take. When the player has taken one that is not theirs, the game tells
// Thefts::byPlayer; the thieves among the villagers (occupations with steals="stalls" or "homes") are sent out from here.
//
// Whoever is awake, looks that way and has nothing in between sees it, unless they live with the thief, are close kin, or
// belong to the same guild of the underworld. A witness calls the watch and bears the thief a grudge from then on. One who
// already bore them a grudge, over whatever it was, takes up a weapon and goes for them instead. A watchman who is called
// comes running. If nobody saw it, nothing happens.
//
// What they get away with goes to a fence of their town (Occupation::fences) after some hours: for part of the price, and no
// more than the fence and the stallkeepers can find. It lies with the fence's other wares until the market takes it.
// Every thing has two tags, who owns it and who it is sold by (belongings::Tags). The theft puts the thief's name on the second,
// the fence puts theirs on both. In a town without a fence the thief sells it on the market, where it lies with both names on it
// until it is gone or its theft is forgotten (`hawked`).
// Coin is taken from somebody, never out of thin air (Occupation::loot, about as many coins as one robbery brings). By day and in
// the tavern a hand goes into the purse of somebody who stands there; robbers in the woods, by the road and by the water lie in wait for
// whoever passes, and late at night they look for the purse in a lonely house; swindlers talk people out of it, and forgers sell them
// what they have written. Those who are robbed are witnesses like any other. What a watchman finds on the thief goes back to them.
// Wreckers (steals="cargo") wait for the carts that bring up what the spice ship has landed, and help themselves.
//
// Near the player a fight is fought for real: combat::Skirmish takes it over from `attacks`. Elsewhere it is reckoned.
// Everything runs on the main thread. While a thief or a watchman is out for this, Agent::fetching keeps their daily round waiting.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/belongings.h"
#include "sim/family.h"
#include "world/world.h"

class Sim;
class Crowd;
struct Agent;

enum Steals : uint8_t { ST_none = 0, ST_stalls, ST_homes, ST_cargo };  // of an occupation

// First guesses, all of them. Metres, minutes, coins and days.
struct TheftRules {
  float sees = 14, seesDark = 6;       // how far somebody notices it, by day or indoors, and out of doors at night
  float hears = 1.8f;                  // so close they notice even behind their back
  float watchComes = 300;              // from where a watchman is fetched
  int least = 8, most = 20;            // days a grudge over a theft lasts; for the owner always the most
  float fine = 5, perWorth = 2, dearest = 60;  // the bounty on the player: this, and so much for each coin of the thing's worth, at most
  float tries = 0.09f;                 // chance an hour that a thief with some coin goes for something, more if they are poor
  float content = 25;                  // coins with which they take it easy
  float misses = 0.10f;                // chance that a clumsy thief overlooks somebody who is watching
  float desperate = 0.12f;             // chance that they take it although they are watched
  int bodies = 6, patience = 16;       // minutes by the thing before they reach for it, and before they give up
  int layLow = 5;                      // days after they were seen
  float caught = 0.5f;                 // of their coin, to the town
  float fence = 0.5f;                  // of the price, for what they get away with
  float waylays = 0.5f;                // chance an hour that a wrecker goes for a cart from the ship, when there is one
  float armful = 12;                   // coins' worth that they carry off
  float purses = 5;                    // times `tries`: chance an hour that one who robs people goes for a purse, in a town without any order
  float purse = 0.5f;                  // of what is in it, that they get at most
  float passes = 45;                   // metres from a robber in hiding at which somebody who passes is stopped
  float feels = 0.35f;                 // chance that somebody notices a clumsy hand in their purse
  float wiser = 0.6f;                  // and that they find out they were swindled
  float trail = 0.55f;                 // chance that somebody can tell the watchman which way a thief went who is out of sight
  int chase = 25;                      // minutes a watchman looks for them
};

class Thefts {
 public:
  static constexpr int kPlayer = -1;

  struct Theft {
    uint32_t id = 0;
    int thief = kPlayer;               // agent
    PersonId who = kNoPerson;
    int town = 0, building = -1;
    belongings::Thing thing;
    Ware ware;
    Vec2 at;
    int floor = 0;
    int32_t when = 0;
    int witnesses = 0;                 // who saw it
    float bounty = 0;                  // put on the player for it
    bool over = false;                 // given back, taken back, or sold on
    belongings::Tags tags;             // of what villagers took; what the player has keeps its own (belongings::Taken)
    bool hawked = false;               // lies among the wares of the market of `town`, with these tags
    uint32_t lot = 0;                  // it was hawked there before: the id of that theft
    PersonId from = kNoPerson;         // coin: whose it was (Thing::owner); the thief has it in their purse
  };
  struct Attack {                      // a witness who goes for the thief
    int who = -1, thief = kPlayer;
    PersonId whoWas = kNoPerson;
    uint32_t theft = 0;
    int32_t since = 0;
  };
  struct Call {                        // a watchman who was called
    int guard = -1;
    PersonId was = kNoPerson;
    uint32_t theft = 0;
    int32_t until = 0;
  };
  struct Job {                         // a thief at it
    enum How : uint8_t { Thing = 0, Purse, Ambush, Con };
    uint8_t how = Thing;
    int victim = -1;                   // Purse and Con: agent
    PersonId victimWas = kNoPerson;
    int agent = -1;
    PersonId was = kNoPerson;
    int building = -1;
    belongings::Thing thing;
    Vec2 stand;
    int8_t room = -1;
    bool cargo = false;                // off a cart (Harbour::pilfer); `thing` is not known before
    int32_t there = -1, until = 0;     // when they got there
  };
  struct News { int level = 0; Vec2 at; bool player = false; std::string text; };
  struct Seen {                        // what came of a theft
    int witnesses = 0, attackers = 0;
    bool watch = false;                // a watchman is on the way
  };
  struct Tally {
    int tries = 0, thefts = 0, seen = 0, witnesses = 0, calls = 0, caught = 0, attacks = 0, beaten = 0, killed = 0, gaveUp = 0;
    int robbed = 0, waylaid = 0, swindled = 0, purses = 0;  // people: by a hand in their purse or in their chest, on the way, and by a lie; purses: all of them
    double coin = 0;                   // that was taken from them
    int fenced = 0, hawked = 0, cargo = 0;  // things sold to a fence, and by the thief on the market for want of one; of all thefts, those from carts
    double worth = 0;
  };

  void found();
  void minute(Sim& sim);
  void settle(Sim& sim);               // midnight

  // The player has just taken this, and it is not theirs. People are where their bodies are.
  Seen byPlayer(Sim& sim, const Crowd& crowd, int building, const belongings::Thing& thing, const Ware& ware);
  // And has put it back: the watch lets it rest, but grudges stay.
  void returned(Sim& sim, int building, const belongings::Thing& thing);
  // The same for a villager, who stands where the simulation has them.
  Seen byVillager(Sim& sim, int agent, int building, const belongings::Thing& thing, const Ware& ware, const belongings::Tags& tags, uint32_t lot = 0);
  // Somebody has been struck down: if they were a thief on the run, what they took goes back.
  void struckDown(Sim& sim, int agent);

  // The player is beaten: everything stolen they still carry goes back. How many things that were.
  int recover(Sim& sim);

  bool crying(int agent, int32_t minute) const;        // stands there calling for the watch
  bool called(const Agent& a) const { return callOf(a) != nullptr; }  // a watchman on the way to a theft
  bool byPlayer(const Agent& guard) const;             // and it was the player's
  const Job* jobOf(const Agent& a) const;
  std::string text(const Sim& sim, const Agent& a) const;  // "looking for a thief"; empty unless they are out for this

  // Would somebody at `eye`, looking along `yaw`, notice what is done at `at`?
  bool sees(const Sim& sim, Vec2 eye, float yaw, int floor, Vec2 at, int atFloor) const;

  TheftRules rules;
  std::vector<Theft> thefts;           // of the last days
  std::vector<Attack> attacks;         // that nobody has taken over yet
  std::vector<Call> calls;
  std::vector<Job> jobs;
  std::vector<News> news;              // for the player, if they are near; Skirmish tells them
  Tally tally;

  // What was hawked on the market keeps its tags: the theft behind a thing that is for sale there, or null.
  const Theft* lotAt(const Sim& sim, int building, const belongings::Thing& t) const;
  uint32_t unlist(const Sim& sim, int building, const belongings::Thing& t);  // it leaves the market; its id, or 0
  void relist(uint32_t lot);                                                  // and is back
  // What the player has stolen, or bought although it was: a fence gives part of the price for it.
  bool canFence(const Sim& sim, const Agent& fence, const belongings::Taken& t) const;
  float fencePays(const Sim& sim, const Agent& fence, int town, const Ware& w) const;
  float sellToFence(Sim& sim, int fence, size_t taken);                       // Player::taken; what they paid, < 0 if they will not have it

 private:
  struct Eye { int agent = -1; Vec2 pos; float yaw = 0; int floor = 0; };
  std::vector<Eye> watching(const Sim& sim, int thief, PersonId who, Vec2 at, int floor, const Crowd* crowd) const;
  bool looksAway(const Sim& sim, const Agent& a, int thief, PersonId who) const;  // for one of their own
  Seen react(Sim& sim, Theft& t, const std::vector<Eye>& eyes);
  bool callWatch(Sim& sim, const Theft& t);
  void plan(Sim& sim);
  bool step(Sim& sim, Job& j);         // false when it is over
  bool stalk(Sim& sim, Agent& a);      // a robber picks somebody, or a place to wait; false if there is nobody
  bool rob(Sim& sim, Job& j);          // step(), for purses
  bool worthRobbing(const Sim& sim, const Agent& a, const Agent& v) const;
  bool chase(Sim& sim, Call& c);
  void arrest(Sim& sim, Theft& t, int guard);
  void giveBack(Sim& sim, Theft& t);
  void reckon(Sim& sim, const Attack& a);
  const Call* callOf(const Agent& a) const;
  Theft* find(uint32_t id);
  void sellOn(Sim& sim, Theft& t);
  float fence(Sim& sim, Agent& f, int town, const Ware& w, belongings::Tags& tags);  // buys it, and puts their name on both tags
  void tell(int level, Vec2 at, bool player, const std::string& text);

  std::unordered_map<int, int32_t> cries_;       // agent -> until this minute
  std::unordered_map<PersonId, int> lowUntil_;   // day
  uint32_t last_ = 0;
};
