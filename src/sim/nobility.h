#pragma once
// The noble houses: who rules each town, what their days look like, and what their rule does to the villagers.
//
// A Seat is the lordship of one settlement (same index); the city's is the crown. The people are ordinary Agents of
// the guild "nobility" who live in the manor. Once a minute the household is sent where its duties are; once a night
// each lord taxes, spends and decides. Everything runs on the main thread, after the agents have moved.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/family.h"
#include "sim/leases.h"

struct Agent;
struct Person;
class Sim;

struct HouseDef {
  std::string name;
  uint32_t colour = 0x808080;  // 0xRRGGBB
};

// assets/nobility/houses.xml
struct NobleRules {
  float taxLevel = 1;  // all rates, and what people put up with, relative to 1 to 8 coins in 100
  float taxMin = 0.01f, taxMax = 0.08f, taxFree = 15, houseShare = 0.10f, crownShare = 0.20f, upkeep = 9;
  float watchCost = 0.15f, feastCost = 4, alms = 5, riotBelow = 25;
  int feastEvery = 14;
  bool wars = true;                                 // houses feud, fight and murder (sim/feud.h)
  float warCost = 4, warFund = 40, ransomLord = 10, ransomNoble = 4;  // coins per resident
  int battleEvery = 3, warDays = 24, truceDays = 45;
  LeaseRules leases;                                // what the homes of a town bring in
  std::vector<HouseDef> houses;
  float taxStep() const { return 0.005f * taxLevel; }
  bool load(const std::string& assetsDir, std::string& err);
};

class Nobility {
 public:
  enum Duty : uint8_t { AtManor = 0, HoldsCourt, WalksMarket, MakesRounds };
  enum class Plea : uint8_t { LowerTax, Alms, Watch, Feast, Nobility };
  enum class Answer : uint8_t { Yes, No, NotAgain, NoMoney };
  struct House {
    std::string name;
    uint32_t colour = 0x808080;
    int manor = -1;            // building; -1 when the town had no room for one
  };
  struct Seat {
    int house = -1;
    int ruler = -1;            // agent index, -1 while the seat is free. Read it through rulerOf()
    PersonId person = kNoPerson;  // the same ruler, for life: agent indices are used again after a death
    PersonId last = kNoPerson;    // the seat is free since this one died; their next of kin is looked for
    bool captive = false;      // the ruler sits in another house's manor (Feuds::prisoners)
    float tax = 0.03f;         // part of savings taken each night
    float loyalty = 60;        // 0..100: what the townspeople think of their lord
    double coffer = 0;         // the house's own money
    float glow = 0;            // goodwill left over from the last feast
    float favour = 0;          // 0..100: what the house thinks of the player
    int rulesSince = 0;        // day the ruler took the seat
    int lastFeast = 0, lastRiot = -1000, lastPlea = -1000;
    int taxPromise = -1, almsPromise = -1, watchPromise = -1;  // last day a promise to the player holds
    bool feastPromise = false;
    bool playerRules = false;  // then ruler is -1: the player has taken the free seat
    int freeSince = -1;        // day the seat fell free
    bool courtHeld = false;    // today
    double taxed = 0, spent = 0;  // last night
  };
  struct News {
    int32_t minute = 0;
    int seat = 0, level = 0;   // level: 0 good or plain, 1 bad, 2 grave
    std::string text;          // a whole sentence about something that has happened
  };
  struct Character {
    float greed = 0.5f, mercy = 0.5f, valour = 0.5f;  // 0..1
  };

  NobleRules rules;
  std::vector<House> houses;   // houses[i] founded seat i
  std::vector<Seat> seats;     // one per settlement
  std::vector<News> news;      // the latest last

  void raise(Sim& sim);        // when a world has been made: names the houses, before there are people
  void found(Sim& sim);        // when it is peopled (Sim::foundFamilies chose who belongs to which house)
  void minute(Sim& sim);       // the household's comings and goings
  void night(Sim& sim);        // taxes, spending, decrees, unrest

  int rulerOf(int seat) const { return seat >= 0 && seat < (int)seats.size() ? seats[(size_t)seat].ruler : -1; }
  bool governs(int seat) const { return rulerOf(seat) >= 0 && !seats[(size_t)seat].captive; }
  int seatOf(int agent) const;                     // the seat they rule, or -1
  int houseOf(const Sim& sim, const Agent& a) const;  // the house they belong to or serve, or -1
  bool isNoble(const Agent& a) const;              // of the blood, not a retainer
  std::string title(const Sim& sim, const Agent& a) const;  // "Baroness", "Sir"... empty for commoners
  std::string styled(const Sim& sim, const Agent& a) const; // title and name
  std::string manorName(int seat) const;
  Character character(const Sim& sim, uint32_t agent) const;
  // Who would follow the ruler, or follows the last one: the nearest grown relative by blood, but the widow or
  // widower while there are only small children. kNoPerson if nobody is left.
  PersonId heir(const Sim& sim, int seat) const;
  const char* mood(int seat) const;                // the townspeople's, in a word or two
  static std::string perHundred(float tax);        // "1 coin", "2.5 coins": what is taken of every 100
  static Duty dutyAt(int hour);
  // The player asks the lord for something. What is promised is done over the next days.
  Answer plead(Sim& sim, int seat, Plea what);
  // Rising into the nobility. A town has a fixed number of posts (per-town / per-city in 36_nobility.xml).
  int freePosts(const Sim& sim, int seat, int occ) const;
  int nobleOccupation() const { return noble_; }
  bool mayFollow(const Person& p, int occ) const;  // may a grown child step into this post unasked?
  int worthiest(const Sim& sim, int seat, bool soldier) const;  // the commoner most fit to rise, or -1
  void ennoble(Sim& sim, int agent, int occ);      // they move into the manor of their town
  void foundHouse(Sim& sim, int seat, int agent);  // a commoner takes a free seat and gives it their name
  double seatPrice(const Sim& sim, int seat) const;  // what the player pays for a free seat, unless they are noble there
  bool playerTakesSeat(Sim& sim, int seat);
  std::string lordName(const Sim& sim, int seat) const;  // whoever rules, the player included
  static constexpr float kNobleGift = 500, kNobleFavour = 80;  // what a house asks of a player who would join it

  bool give(Sim& sim, int seat, float coin);       // a gift to the house; false if the player cannot pay

  struct FeastTally { int feasts = 0; double food = 0, coin = 0, full = 0; } feastTally;  // full: the sum of how much of it was on the table

 private:
  friend class Feuds;
  void gather(const Sim& sim);
  void crown(Sim& sim, int seat, int agent);
  void checkRulers(Sim& sim, bool now = false);    // now: do not wait for the full hour
  void decree(Sim& sim, int seat);
  void fillPosts(Sim& sim);
  void riot(Sim& sim, int seat);
  void feast(Sim& sim, int seat);
  double feastPrice(const Sim& sim, int seat) const;  // the most they spend on one
  void tell(const Sim& sim, int seat, int level, const std::string& text);
  bool inHousehold(const Sim& sim, const Agent& a, int seat) const;

  int guild_ = -1, lord_ = -1, noble_ = -1, steward_ = -1, knight_ = -1;  // guild and occupation indices
  struct Member {
    int agent = 0;
    int place = 0;             // in the lord's train: 0 the lord, 1.. those who go along, -1 stays at the manor
    int sentTo = -1;           // the duty they were last sent to
  };
  std::vector<std::vector<Member>> household_;     // per seat
};
