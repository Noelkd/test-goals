#pragma once
// GOAL-style agent language subset (Hindriks & Bordini):
//   knowledge / beliefs / goals / percept-rules / rules / program
// Conditions are compiled into small trees over interned atoms and numeric percept slots,
// so evaluating an agent cycle costs nanoseconds instead of Prolog resolution.
#include <bitset>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/xml.h"

namespace goal {

constexpr size_t MAX_ATOMS = 1536;
using Bits = std::bitset<MAX_ATOMS>;
constexpr uint16_t kNoAtom = 0xFFFF;

uint16_t intern(std::string_view atom);       // returns id (adds if new); kNoAtom if table full
uint16_t find(std::string_view atom);         // kNoAtom if unknown
const std::string& name(uint16_t id);
size_t atomCount();
std::string normalizeAtom(std::string_view s);  // trim + strip whitespace

// kNoAtom (0xFFFF) is greater than MAX_ATOMS, so std::bitset::test(kNoAtom) throws.
// Always go through these guards for atom ids that come from XML, the table or runtime lookups.
inline bool holds(const Bits& b, uint16_t atom) { return atom < MAX_ATOMS && b.test(atom); }
inline void assign(Bits& b, uint16_t atom, bool on = true) {
  if (atom >= MAX_ATOMS) return;
  if (on) b.set(atom);
  else b.reset(atom);
}

// Numeric percept slots (engine fills a Percept each cycle).
enum NumSlot : uint8_t {
  N_hunger, N_thirst, N_fatigue, N_health, N_warmth, N_coin, N_larder, N_skill,
  N_standing, N_rank, N_maxrank, N_hour, N_day, N_townfood, N_foodprice, N_drunk, N_flask, N_Count
};
int numSlot(std::string_view n);  // -1 unknown
const char* numName(int slot);

struct Percept {
  Bits bits;
  float num[N_Count] = {};
};

enum class ActKind : uint8_t { Insert, Delete, Adopt, Drop, External };

struct Action {
  ActKind kind = ActKind::External;
  uint16_t atom = 0;
};

struct Cond {
  enum class Op : uint8_t { True, False, Atom, Goal, Know, Percept, Not, And, Or, Cmp } op = Op::True;
  uint16_t atom = 0;
  uint8_t cmp = 0;  // 0 lt, 1 le, 2 gt, 3 ge, 4 eq, 5 ne
  bool lhsNum = false, rhsNum = false;
  float lhs = 0, rhs = 0;
  uint8_t lhsSlot = 0, rhsSlot = 0;
  std::vector<Cond> kids;  // Not:[0], And/Or:[0,1], Percept:[0]

  bool eval(const Bits& B, const Bits& G, const Bits& K, const Percept* P, bool useP = false) const;
};

// A condition flattened into tests and jumps: the same answer as Cond::eval, without walking a tree
// for every rule of every villager every minute.
class CondCode {
 public:
  void compile(const Cond& c);
  bool empty() const { return steps_.empty(); }
  bool eval(const Bits& B, const Bits& G, const Bits& K, const Percept& P) const;

  enum Test : uint8_t { T_belief, T_goal, T_know, T_percept, T_cmp };
  static constexpr uint16_t kTrue = 0xFFFE, kFalse = 0xFFFF;  // jump targets that end the evaluation
  struct Step {
    uint8_t test = T_belief, cmp = 0;
    bool lhsNum = false, rhsNum = false;
    uint8_t lhsSlot = 0, rhsSlot = 0;
    uint16_t atom = 0;
    uint16_t onTrue = kTrue, onFalse = kFalse;
    float lhs = 0, rhs = 0;
  };
  const std::vector<Step>& steps() const { return steps_; }
  uint16_t start() const { return start_; }

 private:
  // Appends the steps of c and returns where to start; steps are laid out back to front.
  uint16_t emit(const Cond& c, bool useP, uint16_t onTrue, uint16_t onFalse);
  std::vector<Step> steps_;
  uint16_t start_ = kFalse;
};

struct Rule {
  Cond cond;
  CondCode code;  // cond, compiled by parseRule
  bool holds(const Bits& B, const Bits& G, const Bits& K, const Percept& P) const {
    return code.empty() ? cond.eval(B, G, K, &P) : code.eval(B, G, K, P);
  }
  std::vector<Action> thenA, elseA;
};

struct Program {
  std::string id, label, source;
  // knowledge is populated from <knowledge><fact> entries and can be queried with K(atom)
  // conditions; the shipped agent XML only uses it as documentation today.
  Bits knowledge, beliefs, goals;
  std::vector<uint16_t> initialGoals;
  std::vector<Rule> perceptRules, rules, program;
};

// Checks that every atom id referenced by a compiled program is inside the Bits range
// (guards against a hot reload that fills the atom table while parsing).
bool validateAtoms(const Program& p, std::string& err);

// Parsers. Conditions support: true/false, atoms, G(atom), K(atom), P(cond), not/and/or,
// lt/le/gt/ge/eq/ne(value, value) where value is a number or a numeric slot (only inside P(...)).
bool parseCondition(std::string_view text, Cond& out, std::string& err);
bool parseActionList(std::string_view text, std::vector<Action>& out, std::string& err);
bool parseRule(std::string_view text, Rule& out, bool allowElse, std::string& err);
bool compileAgentXml(const xml::Node& agentNode, Program& out, std::string& err);

}  // namespace goal
