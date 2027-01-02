#include "sim/minds.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>

namespace {
using uint = uint32_t;
using std::fabs;
inline float asFloat(uint v) {
  float f;
  std::memcpy(&f, &v, sizeof f);
  return f;
}
inline uint asWord(float f) {
  uint v;
  std::memcpy(&v, &f, sizeof v);
  return v;
}
constexpr uint MAX_WORDS = goal::MAX_ATOMS / 32, MAX_NUMS = MN_Count;
#define GLOBAL
#define THINK_CORE(...) __VA_ARGS__
#include "sim/think.inl"
#undef THINK_CORE
#undef GLOBAL
}  // namespace

// ============================================================ the tables

bool ThinkTables::build(const std::vector<const goal::Program*>& all, const std::vector<Need>& maslow, size_t trades) {
  *this = ThinkTables{};
  words = (uint32_t)std::max<size_t>(1, (goal::atomCount() + 31) / 32);
  programs = (uint32_t)all.size();
  needs = (uint32_t)maslow.size();
  auto mark = [&](std::vector<uint32_t>& sets, size_t set, uint16_t atom) {
    if (atom < goal::MAX_ATOMS && atom / 32u < words) sets[set * words + atom / 32u] |= 1u << (atom % 32u);
  };

  std::map<std::vector<uint32_t>, uint32_t> known;  // rules already there, by all that is in them
  auto outward = [](const std::vector<goal::Action>& v) { return (uint32_t)std::count_if(v.begin(), v.end(), [](const goal::Action& a) { return a.kind == goal::ActKind::External; }); };
  auto addRule = [&](const goal::Rule& r) {
    goal::CondCode code;
    code.compile(r.cond);
    std::vector<uint32_t> key;
    std::vector<uint32_t> mine;
    for (auto& s : code.steps()) {
      const bool cmp = s.test == goal::CondCode::T_cmp;
      mine.push_back((uint32_t)s.test | (uint32_t)s.cmp << 3 | (uint32_t)s.lhsNum << 6 | (uint32_t)s.rhsNum << 7 | (uint32_t)s.lhsSlot << 8 | (uint32_t)s.rhsSlot << 16);
      mine.push_back((uint32_t)s.onTrue | (uint32_t)s.onFalse << 16);  // made absolute below
      mine.push_back(cmp ? asWord(s.lhs) : s.atom);
      mine.push_back(cmp ? asWord(s.rhs) : 0);
    }
    key = mine;
    key.push_back(code.start());
    std::vector<uint32_t> doing[2];
    for (int e = 0; e < 2; ++e) {
      for (auto& a : e ? r.elseA : r.thenA)
        if (a.atom < goal::MAX_ATOMS) doing[e].push_back((uint32_t)a.kind << 16 | a.atom);
      key.push_back((uint32_t)doing[e].size() | 0x80000000u);
      key.insert(key.end(), doing[e].begin(), doing[e].end());
    }
    auto [it, fresh] = known.emplace(key, (uint32_t)(rules.size() / 4));
    if (fresh) {
      const uint32_t first = (uint32_t)(steps.size() / 4);
      auto moved = [&](uint32_t to) { return to >= 0xFFFEu ? to : to + first; };
      for (size_t i = 1; i < mine.size(); i += 4) mine[i] = moved(mine[i] & 0xFFFF) | moved(mine[i] >> 16) << 16;
      steps.insert(steps.end(), mine.begin(), mine.end());
      rules.push_back(moved(code.start()));
      for (auto& d : doing) rules.push_back((uint32_t)acts.size()), acts.insert(acts.end(), d.begin(), d.end());
      rules.push_back((uint32_t)doing[0].size() | (uint32_t)doing[1].size() << 16);
    }
    refs.push_back(it->second);
  };
  std::vector<std::vector<float>> at(all.size() * MN_Count);
  touchy.assign(at.size(), 0);
  auto edgesOf = [&](const goal::Rule& r, size_t p) {
    goal::CondCode code;
    code.compile(r.cond);
    for (auto& s : code.steps()) {
      if (s.test != goal::CondCode::T_cmp) continue;
      const bool one = s.lhsNum != s.rhsNum;  // a number of theirs against a fixed one
      if (one && s.cmp < 4) at[p * MN_Count + (s.lhsNum ? s.rhsSlot : s.lhsSlot)].push_back(s.lhsNum ? s.lhs : s.rhs);
      else {
        if (!s.lhsNum) touchy[p * MN_Count + s.lhsSlot] = 1;
        if (!s.rhsNum) touchy[p * MN_Count + s.rhsSlot] = 1;
      }
    }
  };
  for (size_t p = 0; p < all.size(); ++p) {
    for (auto* v : {&all[p]->perceptRules, &all[p]->rules, &all[p]->program})
      for (auto& r : *v) edgesOf(r, p);
    for (auto& d : maslow) at[p * MN_Count + d.num].push_back(d.threshold), at[p * MN_Count + d.num].push_back(d.satisfied);
  }
  firstEdge.push_back(0);
  for (auto& v : at) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    edges.insert(edges.end(), v.begin(), v.end());
    firstEdge.push_back((uint32_t)edges.size());
  }

  for (auto* p : all) {
    uint32_t most = 0, last = 0;
    program.push_back((uint32_t)refs.size());
    for (auto& r : p->perceptRules) addRule(r), most += outward(r.thenA);
    program.push_back((uint32_t)refs.size());
    for (auto& r : p->rules) addRule(r), most += std::max(outward(r.thenA), outward(r.elseA));
    program.push_back((uint32_t)refs.size());
    for (auto& r : p->program) addRule(r), last = std::max({last, outward(r.thenA), outward(r.elseA)});
    program.push_back((uint32_t)refs.size());
    maxActs = std::max(maxActs, most + last);
    know.resize(know.size() + words, 0);
    for (uint32_t a = 0; a < words * 32u && a < goal::MAX_ATOMS; ++a)
      if (p->knowledge.test(a)) mark(know, know.size() / words - 1, (uint16_t)a);
  }

  masks.assign((size_t)(needs + 1) * words, 0);
  needGoal.assign((size_t)needs * programs, goal::kNoAtom);
  for (size_t n = 0; n < maslow.size(); ++n) {
    const Need& d = maslow[n];
    need.push_back((uint32_t)d.level | (d.deficit ? 256u : 0u) | (d.needsRank ? 512u : 0u) | (d.goal != goal::kNoAtom ? 1024u : 0u) | (uint32_t)d.num << 16);
    need.push_back(d.alt);
    need.push_back(asWord(d.threshold));
    need.push_back(asWord(d.satisfied));
    for (uint16_t g : {d.goal, d.alt}) mark(masks, 0, g), mark(masks, n + 1, g);
    for (auto& jg : d.jobGoals) mark(masks, 0, jg.second), mark(masks, n + 1, jg.second);
    for (uint32_t p = 0; p < programs; ++p) {
      uint16_t g = d.goal;
      for (auto& jg : d.jobGoals)
        if (trades > 0 && jg.first == p % trades) {
          g = jg.second;
          break;
        }
      needGoal[n * programs + p] = g;
    }
  }
  return steps.size() / 4 < 0xFFFEu;  // jumps are 16 bits
}

// ============================================================ the minds

void Minds::fit(size_t villagers) {
  ++version_;
  std::vector<std::pair<goal::Bits, goal::Bits>> kept(std::min(count_, villagers));
  const uint32_t words = tables.words, acts = tables.maxActs;
  if (laidWords_ > 0) {  // read them out in the old layout
    tables.words = laidWords_, tables.maxActs = laidActs_;
    for (size_t i = 0; i < kept.size(); ++i) kept[i] = {beliefs((uint32_t)i), goals((uint32_t)i)};
    tables.words = words, tables.maxActs = acts;
  }
  count_ = villagers, laidWords_ = words, laidActs_ = acts;
  memo_.assign(villagers, Memo{});
  ownIn_.assign(inWords() / kLanes, Line{});
  ownMind_.assign(mindWords() / kLanes, Line{});
  in_ = ownIn_.empty() ? nullptr : ownIn_[0].w, mind_ = ownMind_.empty() ? nullptr : ownMind_[0].w;
  for (size_t i = 0; i < kept.size(); ++i) begin((uint32_t)i, kept[i].first, kept[i].second);
}

void Minds::moveTo(uint32_t* in, uint32_t* mind) {
  std::copy(in_, in_ + inWords(), in);
  std::copy(mind_, mind_ + mindWords(), mind);
  in_ = in, mind_ = mind;
}

void Minds::moveHome() {
  if (ownIn_.empty() || in_ == ownIn_[0].w) return;
  moveTo(ownIn_[0].w, ownMind_[0].w);
}

goal::Bits Minds::bits(uint32_t id, uint32_t field) const {
  goal::Bits b;
  for (uint32_t a = 0; a < tables.words * 32u && a < goal::MAX_ATOMS; ++a)
    if (has(id, field, (uint16_t)a)) b.set(a);
  return b;
}

void Minds::put(uint32_t id, uint32_t field, const goal::Bits& b) {
  if (id >= count_) return;
  for (uint32_t w = 0; w < tables.words; ++w) {
    uint32_t v = 0;
    for (uint32_t k = 0; k < 32 && w * 32 + k < goal::MAX_ATOMS; ++k) v |= (uint32_t)b.test(w * 32 + k) << k;
    mindAt(id)[kLanes * (field + w)] = v;
  }
}

void Minds::begin(uint32_t id, const goal::Bits& beliefs, const goal::Bits& goals) { put(id, 0, beliefs), put(id, tables.words, goals); }

void Minds::adopt(uint32_t id, const goal::Bits& which, bool on) {
  const goal::Bits now = goals(id);
  put(id, tables.words, on ? now | which : now & ~which);
}

void Minds::setGoal(uint32_t id, uint16_t goal, bool on) {
  if (id >= count_ || goal / 32u >= tables.words) return;
  uint32_t& w = mindAt(id)[kLanes * (tables.words + goal / 32u)];
  w = on ? w | 1u << (goal % 32u) : w & ~(1u << (goal % 32u));
}

void Minds::notice(uint32_t id, const uint32_t* percepts, const float* nums, uint32_t who) {
  uint32_t* at = inAt(id);
  for (uint32_t w = 0; w < tables.words; ++w) at[kLanes * w] = percepts[w];
  for (uint32_t k = 0; k < MN_Count; ++k) at[kLanes * (tables.words + k)] = asWord(nums[k]);
  *whoOf(id) = who | kThinks;
}

void Minds::think(uint32_t id) {
  const ThinkTables& t = tables;
  thinkOne(inAt(id), mindAt(id), t.words, MN_Count, t.needs, t.programs, t.program.data(), t.refs.data(), t.rules.data(), t.steps.data(), t.acts.data(), t.know.data(),
           t.need.data(), t.masks.data(), t.needGoal.data());
}

void Minds::consider(uint32_t id, const uint32_t* percepts, const float* nums, uint32_t who) {
  const uint32_t words = tables.words;
  if (words > kMemoWords) {
    notice(id, percepts, nums, who);
    return think(id);
  }
  Memo& k = memo_[id];
  uint32_t* mind = mindAt(id);
  if (k.who == (who | kThinks)) {
    uint32_t other = 0;
    for (uint32_t n = 0; n < MN_Count; ++n) other |= (uint32_t)!(nums[n] > k.lo[n]) | (uint32_t)!(nums[n] < k.hi[n]);
    for (uint32_t w = 0; w < words; ++w) other |= percepts[w] ^ k.percepts[w];
    for (uint32_t w = 0; w < 2 * words; ++w) other |= mind[kLanes * w] ^ k.before[w];
    if (!other) {
      for (uint32_t w = 0; w < 2 * words; ++w)
        if (k.after[w] != k.before[w]) mind[kLanes * w] = k.after[w];
      return;  // what they decided to do still stands behind it
    }
  }
  k.who = who | kThinks;
  const size_t first = (size_t)(who & 0xFFFFu) * MN_Count;
  for (uint32_t n = 0; n < MN_Count; ++n) {
    const float v = nums[n];
    float lo = -std::numeric_limits<float>::infinity(), hi = -lo;
    bool same = tables.touchy[first + n] != 0;
    for (uint32_t e = tables.firstEdge[first + n]; e < tables.firstEdge[first + n + 1]; ++e) {
      const float c = tables.edges[e];
      if (c < v) lo = c;
      else if (c > v) { hi = c; break; }
      else same = true;
    }
    if (same) lo = std::nextafter(v, -std::numeric_limits<float>::infinity()), hi = std::nextafter(v, std::numeric_limits<float>::infinity());
    k.lo[n] = lo, k.hi[n] = hi;
  }
  for (uint32_t w = 0; w < words; ++w) k.percepts[w] = percepts[w];
  for (uint32_t w = 0; w < 2 * words; ++w) k.before[w] = mind[kLanes * w];
  notice(id, percepts, nums, who);
  think(id);
  for (uint32_t w = 0; w < 2 * words; ++w) k.after[w] = mind[kLanes * w];
}
