#pragma once
// The fold-out tables of those who sell on the market without a stall of their own.
//
// They bring the table under the arm in the morning, put it up at their pitch, lay out a selection of what they have, and
// fold it up again when their day is over. A table stands as long as its owner is at work, also while they are off for an
// hour to fetch something. What lies on it is worked out by belongings::onTables() from the owner's own store, and for
// shopkeepers, who sell for others, from the stock of the market (Occupation::deals). Nothing is kept here but the tables.
//
// The square has rows of pitches (marketPitch), two and two facing each other over an aisle.
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;

struct FoldTable {
  static constexpr float kWide = 1.5f, kDeep = 0.62f, kHigh = 0.78f;
  static constexpr float kFromOwner = 0.80f;  // from the middle of it to where they stand

  int agent = -1;
  PersonId was = kNoPerson;
  int town = 0;
  Vec2 pitch;             // where the owner stands
  Vec2 at;                // the middle of the table
  float yaw = 0;          // the way the owner looks, over the table at whoever comes
  int32_t since = 0;      // when they began to put it up
  int32_t packs = -1;     // when they began to clear it, -1 as long as they sell
  int32_t seen = 0;       // when they last stood behind it

  Building frame(const World& w) const;  // the table as if it were a stall; +v is the side of the buyers
};

class FoldTables {
 public:
  static constexpr int kUnfold = 2, kLay = 3;   // minutes until it stands; things laid out in a minute after that
  static constexpr int kPack = 8;               // minutes before the end of the shift when they begin to clear it
  static constexpr int kAway = 120;             // minutes they may be gone before somebody clears it for them
  static constexpr float kAisle = 4.8f, kBacks = 2.4f, kApart = 3.3f;  // metres between rows that face each other, between their backs, and along a row

  void clear();
  void minute(Sim& sim);

  const std::vector<FoldTable>& all() const { return all_; }
  const FoldTable* of(int agent) const;                 // that stands
  const FoldTable* hit(Vec2 p, float room) const;       // that somebody of this girth would touch
  void near(Vec2 p, float radius, std::vector<const FoldTable*>& out) const;
  bool carries(const Agent& a) const;                   // has it under the arm
  int laidOut(const FoldTable& t, int32_t minute) const;  // how many things there has been time for; -1: it is still half folded

  // Those who come to buy or to see people look at one table or another: the seller, or -1. `goal`: where they were going.
  int toLookAt(const Sim& sim, const Agent& a, Vec2 goal) const;
  static Vec2 before(const FoldTable& t, uint32_t who);  // where a buyer stands

 private:
  void index();
  bool room(const Sim& sim, const FoldTable& t) const;
  bool putUp(Sim& sim, const Agent& a);
  std::vector<FoldTable> all_;
  std::vector<int> of_;                                 // by agent: index into all_, or -1
  std::vector<uint8_t> packed_;                         // by agent: on the way home with it
  std::unordered_map<int64_t, std::vector<int>> cells_;  // by square of kCell metres
};

namespace tables {
// The pitches of a market, from its middle outwards.
int pitchesWithin(float radius);
Vec2 marketPitch(const Settlement& s, int i, float* yaw = nullptr);  // yaw: the way to look, into the aisle
}  // namespace tables
