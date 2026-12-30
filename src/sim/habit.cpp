#include "sim/habit.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "core/rng.h"

bool Habit::load(const xml::Node& root, const std::string& file, std::string& err) {
  bool ok = true;
  auto num = [&](const char* key, float def, float least, float most) {
    const std::string s = root.attr(key);
    if (s.empty()) return def;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end || !(v >= least && v <= most)) {
      if (ok) err = file + ": " + key + "=\"" + s + "\" is no number that will do";
      ok = false;
      return def;
    }
    return v;
  };
  Habit h;
  h.share = num("share", 0.f, 0.f, 1.f);
  h.men = num("men", 1.f, 0.f, 100.f);
  h.from = num("from", 18.f, 0.f, 200.f);
  h.purse = num("purse", 0.f, 0.f, 1e6f);
  h.flask = (int)num("flask", 6.f, 0.f, 100.f);
  if (!ok || !goal::compileAgentXml(root, h.extra, err) || !goal::validateAtoms(h.extra, err)) {
    if (ok) err = file + ": " + err;
    return false;
  }
  *this = std::move(h);
  return true;
}

bool Habit::has(const Person& p, float age, uint64_t seed) const {
  if (p.id == kNoPerson || age < from || share <= 0.f) return false;
  const float women = 2.f * share / (1.f + men);
  return hashFloat((int)p.id, 1, (uint32_t)hash64(seed + 8301u)) < (p.woman ? women : women * men);
}

std::shared_ptr<const goal::Program> Habit::on(const goal::Program& trade) const {
  auto p = std::make_shared<goal::Program>(trade);
  p->knowledge |= extra.knowledge, p->beliefs |= extra.beliefs, p->goals |= extra.goals;
  p->initialGoals.insert(p->initialGoals.end(), extra.initialGoals.begin(), extra.initialGoals.end());
  p->perceptRules.insert(p->perceptRules.end(), extra.perceptRules.begin(), extra.perceptRules.end());
  p->rules.insert(p->rules.end(), extra.rules.begin(), extra.rules.end());
  p->program.insert(p->program.begin(), extra.program.begin(), extra.program.end());
  return p;
}
