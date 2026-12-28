#pragma once
// What the peoples of the island are to each other. In peace their caravans trade; in war trade stops and they raid.
//
// Wrongs (raids, killings, thefts) add to the grudge between two folks, trade and time take from it. At 100 war
// breaks out; it ends when both sides have grown weary of it. Whoever rules a folk may decide otherwise at any time
// with declareWar() and makePeace(). Only call these between ticks or from the thread that runs Sim::tick().
#include <cstdint>
#include <string>
#include <vector>

enum Folk : uint8_t { FK_human = 0, FK_dwarf, FK_goblin, FK_orc, FK_COUNT, FK_none = 255 };
const char* folkName(uint8_t f);  // plural, in lower case: "goblins"

struct Incident {  // a wrong one folk has done another
  int32_t minute = 0;
  uint8_t by = FK_goblin, against = FK_human;
  int settlement = -1;     // the human town concerned, or -1
  int killed = 0;
  std::string text;
};
struct Tiding { int32_t minute = 0; std::string text; };  // war declared, peace made

class Diplomacy {
 public:
  // With true, wars of the humans begin and end only by declareWar() and makePeace(); the others still quarrel by themselves.
  bool humansDecide = false;

  void reset(uint32_t seed);
  bool atWar(uint8_t a, uint8_t b) const { return a != b && a < FK_COUNT && b < FK_COUNT && rel(a, b).war; }
  bool mayTrade(uint8_t a, uint8_t b) const { return a < FK_COUNT && b < FK_COUNT && !atWar(a, b); }
  float grudge(uint8_t a, uint8_t b) const { return a == b || a >= FK_COUNT || b >= FK_COUNT ? 0.f : rel(a, b).grudge; }  // 0..100
  int32_t since(uint8_t a, uint8_t b) const { return rel(a, b).since; }  // minute the present war or peace began
  int wars(uint8_t a, uint8_t b) const { return a == b || a >= FK_COUNT || b >= FK_COUNT ? 0 : rel(a, b).wars; }  // so far

  void declareWar(uint8_t a, uint8_t b, int32_t minute, const std::string& why);
  void makePeace(uint8_t a, uint8_t b, int32_t minute);
  void wrong(const Incident& i, float weight);              // may bring war
  void soothe(uint8_t a, uint8_t b, float weight);          // trade, gifts
  void hasten(uint8_t a, uint8_t b, int32_t minutes);       // a war ends that much sooner
  void passDay(int32_t minute);

  const std::vector<Incident>& incidents() const { return incidents_; }  // of the last ten days, oldest first
  std::vector<Tiding> takeTidings();  // wars and peaces nobody has been told of yet

 private:
  struct Relation { bool war = false; float grudge = 0; int32_t since = 0, until = 0; float old = 0; int wars = 0; };  // old: what is never quite forgotten
  static int index(uint8_t a, uint8_t b) { return a < b ? a * FK_COUNT + b : b * FK_COUNT + a; }
  const Relation& rel(uint8_t a, uint8_t b) const { return rel_[index(a, b)]; }
  Relation& rel(uint8_t a, uint8_t b) { return rel_[index(a, b)]; }
  bool ruled(uint8_t a, uint8_t b) const { return humansDecide && (a == FK_human || b == FK_human); }
  Relation rel_[FK_COUNT * FK_COUNT];
  std::vector<Incident> incidents_;
  std::vector<Tiding> tidings_;
  uint32_t seed_ = 0;
};
