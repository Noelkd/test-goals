#pragma once
// What goes on in the villagers' heads, kept apart from the rest of them (Agent) in two plain tables that can be
// handed to a graphics card as they are.
//
// Villagers lie in blocks of 16, and a block holds field after field: 16 times the first word of the percepts, 16 times
// the second, and so on. A field of a block is one cache line, so the CPU, which takes villagers in order, reads few
// lines, no two blocks share one between threads, and a card reads neighbours together.
//
//   in    what they notice, written by the CPU each minute: percepts, numbers, and who they are
//   mind  what stays: beliefs and goals; and what they decided to do this minute
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "sim/goal.h"

// The numbers a villager thinks with: those that conditions can name, then the needs that have no such name.
enum MindNum : uint8_t { MN_sickness = goal::N_Count, MN_security, MN_belonging, MN_esteem, MN_purpose, MN_Count };

// All programs and the needs as flat tables of 32-bit words. See sim/think.inl for how they are read.
struct ThinkTables {
  struct Need {
    int level = 0;
    bool deficit = true, needsRank = false;  // needsRank: only while there is a rank to train for
    uint8_t num = 0;                         // MindNum or goal::NumSlot that measures it
    uint16_t goal = goal::kNoAtom, alt = goal::kNoAtom;
    float threshold = 0, satisfied = 0;
    std::vector<std::pair<uint16_t, uint16_t>> jobGoals;  // (program of the trade, goal)
  };
  uint32_t words = 1;                 // of a set of atoms
  uint32_t needs = 0, programs = 0;
  uint32_t maxActs = 0;               // the most actions anybody can come up with in a minute
  std::vector<uint32_t> program;      // 4 each: first percept rule, first rule, first line, end; indices into refs
  std::vector<uint32_t> refs;         // indices of rules; programs share most of them
  std::vector<uint32_t> rules;        // 4 each: first step, then-actions, else-actions, how many of both
  std::vector<uint32_t> steps;        // 4 each: test, jumps, atom or left number, right number
  std::vector<uint32_t> acts;         // kind << 16 | atom
  std::vector<uint32_t> know;         // words each
  std::vector<uint32_t> need;         // 4 each
  std::vector<uint32_t> masks;        // words each: the goals that needs give and take, then per need those that show it is being seen to
  std::vector<uint32_t> needGoal;     // need * programs
  // At which values of a number some comparison of a program changes its answer: firstEdge[program * MN_Count + number] on, in order.
  std::vector<float> edges;
  std::vector<uint32_t> firstEdge;
  std::vector<uint8_t> touchy;        // the same index: nothing but the very same number will do
  // False when there is more than the tables can number. trades: number of trades; programs beyond that are the same trades again, for alcoholics
  bool build(const std::vector<const goal::Program*>& all, const std::vector<Need>& maslow, size_t trades);
};

class Minds {
 public:
  static constexpr size_t kLanes = 16;
  static constexpr uint32_t kCanEarn = 1u << 16, kCanRise = 1u << 17, kThinks = 1u << 18;  // with the program in Minds::who

  ThinkTables tables;

  // Room for so many villagers, with the tables as they are now. Keeps what is in the minds of those already there.
  void fit(size_t villagers);
  size_t size() const { return count_; }
  uint32_t version() const { return version_; }  // changes when the tables or the layout do

  bool believes(uint32_t id, uint16_t atom) const { return has(id, 0, atom); }
  bool wants(uint32_t id, uint16_t goal) const { return has(id, tables.words, goal); }
  void setGoal(uint32_t id, uint16_t goal, bool on);
  void begin(uint32_t id, const goal::Bits& beliefs, const goal::Bits& goals);  // as somebody new
  void adopt(uint32_t id, const goal::Bits& goals, bool on);                    // or drops them
  void forget(uint32_t id) { begin(id, {}, {}); }
  goal::Bits beliefs(uint32_t id) const { return bits(id, 0); }
  goal::Bits goals(uint32_t id) const { return bits(id, tables.words); }

  // What they notice this minute. percepts: tables.words long, nums: MN_Count long.
  void notice(uint32_t id, const uint32_t* percepts, const float* nums, uint32_t who);
  void rest(uint32_t id) { *whoOf(id) = 0; }  // does not think this minute
  void think(uint32_t id);                    // on the CPU
  // notice() and think() in one. Who notices the same as the last time, with the same in mind, and whose numbers are still
  // on the same side of everything they are compared with, comes to the same decision, which is still there.
  void consider(uint32_t id, const uint32_t* percepts, const float* nums, uint32_t who);
  static constexpr uint32_t kMemoWords = 6;   // sets of atoms longer than that are thought through every time
  size_t actCount(uint32_t id) const { return mindAt(id)[kLanes * 2 * tables.words]; }
  uint16_t act(uint32_t id, size_t k) const { return (uint16_t)mindAt(id)[kLanes * (2 * tables.words + 1 + k)]; }

  // For a card: the tables as they lie in memory, and a way to have them in memory it can read faster.
  uint32_t inFields() const { return tables.words + MN_Count + 1; }
  uint32_t mindFields() const { return 2 * tables.words + 1 + tables.maxActs; }
  size_t inWords() const { return blocks() * kLanes * inFields(); }
  size_t mindWords() const { return blocks() * kLanes * mindFields(); }
  uint32_t* in() { return in_; }
  uint32_t* mind() { return mind_; }
  void moveTo(uint32_t* in, uint32_t* mind);  // 64-byte aligned, inWords() and mindWords() long; stays the caller's
  void moveHome();                            // back into memory of its own

 private:
  size_t blocks() const { return (count_ + kLanes - 1) / kLanes; }
  const uint32_t* mindAt(uint32_t id) const { return mind_ + (id / kLanes) * kLanes * mindFields() + id % kLanes; }
  uint32_t* mindAt(uint32_t id) { return mind_ + (id / kLanes) * kLanes * mindFields() + id % kLanes; }
  uint32_t* inAt(uint32_t id) { return in_ + (id / kLanes) * kLanes * inFields() + id % kLanes; }
  uint32_t* whoOf(uint32_t id) { return inAt(id) + kLanes * (tables.words + MN_Count); }
  bool has(uint32_t id, uint32_t field, uint16_t atom) const {
    return id < count_ && atom / 32u < laidWords_ && (mindAt(id)[kLanes * (field + atom / 32u)] >> (atom % 32u) & 1u);
  }
  goal::Bits bits(uint32_t id, uint32_t field) const;
  void put(uint32_t id, uint32_t field, const goal::Bits& b);

  struct Line { alignas(64) uint32_t w[kLanes]; };
  struct alignas(64) Memo {
    float lo[24], hi[24];                     // the numbers may move between these, without touching them
    uint32_t who = 0;                         // 0: nothing remembered
    uint32_t percepts[kMemoWords];
    uint32_t before[2 * kMemoWords], after[2 * kMemoWords];  // beliefs and goals
  };
  static_assert(MN_Count <= 24);
  std::vector<Memo> memo_;
  std::vector<Line> ownIn_, ownMind_;
  uint32_t *in_ = nullptr, *mind_ = nullptr;
  size_t count_ = 0;
  uint32_t laidWords_ = 0, laidActs_ = 0;  // the layout that mind_ has: differs from the tables only inside fit()
  uint32_t version_ = 0;
};
