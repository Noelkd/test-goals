#pragma once
// Bloodlines: everybody who lives or has lived on the island, who their parents, spouses and children are, and how
// people age, marry, are born and die. This part knows nothing of agents' days; Sim (bloodlines.cpp) connects the two.
//
// A PersonId is for life and beyond: it stays valid after death, when moving to another town, and for children, who
// have no Agent yet. An Agent index does not: once somebody has died, a grown child of the town takes over that slot.
// Anything that has to remember a person (a title, a prisoner, a friend) should store the PersonId.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/rng.h"

using PersonId = uint32_t;
constexpr PersonId kNoPerson = 0;

enum DeathCause : uint8_t { DC_none = 0, DC_age, DC_illness, DC_childhood, DC_hardship, DC_violence };
const char* deathCauseText(uint8_t cause);  // "of old age"...

struct Person {
  PersonId id = kNoPerson;
  std::string first, surname, maiden;  // maiden: the surname they were born with
  bool woman = false;
  bool celibate = false;               // took vows
  bool gone = false;                   // left the island for good
  uint8_t cause = DC_none;
  float born = 0, died = 0;            // years on the clock of Families::now(); died only counts when cause is set
  PersonId mother = kNoPerson, father = kNoPerson, spouse = kNoPerson;  // spouse: also the late one, until a new wedding
  std::vector<PersonId> children;      // eldest first
  int agent = -1;                      // Sim::agents, or -1: a child, dead, gone, or grown and waiting for a place
  int town = 0;                        // settlement
  int home = -1;                       // building
  int house = -1;                      // noble house, -1 commoner; set by whoever rules the houses, inherited by children
  int trade = -1;                      // their occupation, for the children to follow; kept after death
  float purse = 0;                     // coin inherited before having an agent to carry it
  // looks, inherited from both parents
  float skin = 0;                      // 0 fair .. 4 dark
  float build = 1;                     // body height relative to others of their sex
  uint8_t hair[2] = {0, 0};            // a gene from each parent; the lower (darker) one shows

  bool alive() const { return id != kNoPerson && cause == DC_none && !gone; }
  uint8_t hairShown() const { return hair[0] < hair[1] ? hair[0] : hair[1]; }
  std::string name() const { return first + " " + surname; }
};

struct FamilyRules {
  float daysPerYear = 4, grown = 14, marryMen = 20, marryWomen = 18, wedding = 0.35f, fertile = 44, birth = 0.13f;
  float infantDeath = 0.06f, childDeath = 0.006f, adultDeath = 0.004f, ageing = 0.0012f, ageingRise = 0.08f, foundingYears = 120, childFood = 0.2f;
  bool load(const std::string& assetsDir, std::string& err);
  float deathRate(float age) const;   // chance per year
  float childrenPerAdult() const;     // in a population that keeps its size
};

struct FamilyNews {
  enum Kind : uint8_t { Birth, Wedding, Death, Arrival, Departure };
  uint8_t kind = Birth;
  PersonId who = kNoPerson, other = kNoPerson;  // Birth: the child and its mother. Wedding: groom and bride
  int town = 0;
  int32_t day = 0;
};

class Families {
 public:
  FamilyRules rules;
  std::function<bool(PersonId asked, PersonId by)> refuses;  // to marry, whatever canWed says; may be empty

  // A new island: towns with so many grown people each, after `foundingYears` of history.
  void found(uint64_t seed, const std::vector<int>& grownPerTown);
  void newDay(int32_t day);                            // news() starts afresh
  // Time passes. Records births, weddings and deaths in news().
  // `spare`: people nothing may happen to right now (in the middle of a fight).
  void pass(float years, int32_t day, const std::function<bool(const Person&)>& spare = {});

  float now() const { return now_; }
  const std::vector<FamilyNews>& news() const { return news_; }        // of the last night
  const std::vector<FamilyNews>& recentNews() const { return recent_; }  // of the last fortnight, oldest first
  size_t count() const { return people_.size() - 1; }                  // ever recorded
  const std::vector<Person>& all() const { return people_; }           // [0] is nobody
  Person& person(PersonId id) { return people_[id < people_.size() ? id : 0]; }
  const Person& person(PersonId id) const { return people_[id < people_.size() ? id : 0]; }
  const std::vector<PersonId>& living(int town) const { return living_[(size_t)town]; }
  const std::vector<PersonId>& atHome(int building) const;  // everybody who lives there, children too

  float age(PersonId id) const;                        // now, or at death
  bool grown(PersonId id) const { return age(id) >= rules.grown; }
  PersonId spouseOf(PersonId id) const;                // the living one, or kNoPerson
  std::vector<PersonId> childrenOf(PersonId id, bool livingOnly = true) const;
  std::vector<PersonId> siblingsOf(PersonId id, bool livingOnly = true) const;
  bool related(PersonId a, PersonId b) const;          // first cousins or closer, or one descends from the other
  // The eldest living child or, if that child has died, theirs; then brothers and sisters and their line, a parent,
  // and the spouse last. kNoPerson if there is no family left.
  // `fit`: who may come into question; the others are passed over.
  PersonId heirOf(PersonId id, const std::function<bool(const Person&)>& fit = {}) const;
  const std::string& householdName(int building) const;  // of most who live there; empty if nobody does
  std::string kinship(PersonId of, PersonId who) const;  // what `who` is to `of`: "mother", "cousin"...; empty if nothing

  bool canWed(PersonId a, PersonId b) const;
  bool wed(PersonId a, PersonId b, int32_t day);       // homes are the caller's business
  void die(PersonId id, uint8_t cause, int32_t day);
  void depart(PersonId id, int32_t day);               // leaves the island
  PersonId traveller(float age);                       // the player: known to the families, but in no town's list, and never dies
  PersonId arrive(int town, bool woman, float age, int32_t day);  // a stranger from over the sea
  void moveHome(PersonId id, int building);            // with the children who still need them
  void moveTown(PersonId id, int town);                // likewise; they have no home there yet
  void houseOrphans(int town);                         // children without a home join their next of kin

 private:
  PersonId add();
  PersonId bear(PersonId mother, int32_t day);
  void report(uint8_t kind, PersonId who, PersonId other, int town, int32_t day);
  void leaveTown(Person& p);
  void settle(Person& p, int building);
  void adopt(PersonId child);                          // both parents are dead: somebody takes the child in
  void founderLooks(Person& p);
  bool lineOf(PersonId id, PersonId except, int depth, PersonId& out, const std::function<bool(const Person&)>& fit) const;
  void matchmaking(float years, int32_t day);

  std::vector<Person> people_{1};
  std::vector<std::vector<PersonId>> living_;          // per town
  std::vector<int> target_;                            // grown people per town
  std::vector<std::vector<PersonId>> homes_;           // per building
  std::vector<FamilyNews> news_, recent_;
  float now_ = 0, step_ = 0;
  bool history_ = false;                               // founding: no news
  Rng rng_;
};
