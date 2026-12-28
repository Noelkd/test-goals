#include "sim/diplomacy.h"

#include <algorithm>

#include "core/rng.h"
#include "core/util.h"

// GUESS: how fast wrongs are forgotten and how long wars last are first guesses, to be tuned by playing.
namespace {
constexpr float kForget = 1.5f;               // a day, back towards the old enmity between two peoples
constexpr float kAfterWar = 35.f;             // what is left of it when peace is made
constexpr int kWarLeast = 6, kWarMost = 12;   // days
constexpr int32_t kDay = 1440, kRemember = 10 * kDay;
}  // namespace

const char* folkName(uint8_t f) {
  static const char* n[FK_COUNT] = {"humans", "dwarves", "goblins", "orcs"};
  return f < FK_COUNT ? n[f] : "strangers";
}

void Diplomacy::reset(uint32_t seed) {
  seed_ = seed;
  incidents_.clear();
  tidings_.clear();
  for (Relation& r : rel_) r = {};
  auto set = [&](uint8_t a, uint8_t b, float grudge, float old, int warDays) {
    rel(a, b) = {warDays > 0, grudge, 0, warDays * kDay, old, warDays > 0};
  };
  set(FK_human, FK_dwarf, 0.f, 0.f, 0);
  set(FK_human, FK_goblin, 100.f, 60.f, 7);  // the island begins with a goblin war
  set(FK_human, FK_orc, 55.f, 50.f, 0);
  set(FK_dwarf, FK_goblin, 70.f, 50.f, 0);
  set(FK_dwarf, FK_orc, 100.f, 60.f, 9);
  set(FK_goblin, FK_orc, 20.f, 20.f, 0);
}

void Diplomacy::declareWar(uint8_t a, uint8_t b, int32_t minute, const std::string& why) {
  if (a == b || a >= FK_COUNT || b >= FK_COUNT) return;
  Relation& r = rel(a, b);
  if (r.war) return;
  const int days = kWarLeast + (int)(hash2(index(a, b), minute, seed_) % (uint64_t)(kWarMost - kWarLeast + 1));
  r.war = true, r.grudge = 100.f, r.since = minute, r.until = minute + days * kDay, ++r.wars;
  tidings_.push_back({minute, util::fmt("War between the %s and the %s%s", folkName(a), folkName(b), why.empty() ? "." : (": " + why).c_str())});
}

void Diplomacy::makePeace(uint8_t a, uint8_t b, int32_t minute) {
  if (a == b || a >= FK_COUNT || b >= FK_COUNT) return;
  Relation& r = rel(a, b);
  if (!r.war) return;
  r.war = false, r.grudge = kAfterWar, r.since = minute;
  tidings_.push_back({minute, util::fmt("The %s and the %s have made peace. Trade is open again.", folkName(a), folkName(b))});
}

void Diplomacy::wrong(const Incident& i, float weight) {
  if (i.by == i.against || i.by >= FK_COUNT || i.against >= FK_COUNT) return;
  incidents_.push_back(i);
  Relation& r = rel(i.by, i.against);
  r.grudge = std::min(100.f, r.grudge + weight);
  if (r.grudge >= 100.f && !r.war && !ruled(i.by, i.against)) declareWar(i.against, i.by, i.minute, i.text);
}

void Diplomacy::soothe(uint8_t a, uint8_t b, float weight) {
  if (a == b || a >= FK_COUNT || b >= FK_COUNT) return;
  Relation& r = rel(a, b);
  r.grudge = std::max(std::min(r.grudge, r.old * 0.5f), r.grudge - weight);
}

void Diplomacy::hasten(uint8_t a, uint8_t b, int32_t minutes) {
  if (atWar(a, b)) rel(a, b).until -= minutes;
}

void Diplomacy::passDay(int32_t minute) {
  for (uint8_t a = 0; a < FK_COUNT; ++a)
    for (uint8_t b = (uint8_t)(a + 1); b < FK_COUNT; ++b) {
      Relation& r = rel(a, b);
      if (!r.war) r.grudge = r.grudge > r.old ? std::max(r.old, r.grudge - kForget) : std::min(r.old, r.grudge + kForget);
      else if (minute >= r.until && !ruled(a, b)) makePeace(a, b, minute);
    }
  incidents_.erase(std::remove_if(incidents_.begin(), incidents_.end(), [&](const Incident& i) { return minute - i.minute > kRemember; }), incidents_.end());
}

std::vector<Tiding> Diplomacy::takeTidings() {
  std::vector<Tiding> t;
  t.swap(tidings_);
  return t;
}
