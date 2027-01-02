#include "sim/pets.h"

#include <algorithm>
#include <cmath>
#include <set>

#include "sim/sim.h"

// GUESS: all the numbers here are first guesses, to be tuned by looking at the towns.
namespace {
constexpr float kPeoplePerStray[PK_COUNT] = {60.f, 110.f, 16.f};
constexpr float kHomesWithPet[PK_COUNT] = {0.20f, 0.13f, 0.02f};  // share of the homes that keep one
// Mice. With as many cats as a town usually has these come to one for every ten to sixteen people, with none at all to one for six.
constexpr float kPeoplePerMouse = 6.f;  // where nothing stops them
constexpr float kLitters = 0.16f;       // young for each in a night, while there is room and corn
constexpr float kCatches = 1.27f;       // the part of the mice caught in a night, for every cat to a head of people
constexpr float kMouseCorn = 0.1f;      // a night: each that one sees stands for a nest of them
constexpr float kCornForAll = 1.f;      // for each head of people in the granary, below which there is less for the mice too
constexpr float kBite[PK_COUNT] = {0.02f, 0.08f, 0.f};  // food units a day for a pet, from a larder
constexpr float kLeastLarder = 1.5f;    // in which there are more than these
constexpr float kMovedIn = 0.12f;  // share of the homes still without that get one on any night

const std::vector<std::string>& names(uint8_t kind) {
  static const std::vector<std::string> cats = {"Tib", "Gyb", "Mitten", "Soot", "Pounce", "Whisker", "Ginger", "Velvet", "Smudge", "Thistle", "Cinder", "Moth", "Pepper", "Clover", "Bramble", "Nettle", "Tansy", "Marble", "Fig", "Dusty"};
  static const std::vector<std::string> dogs = {"Rufus", "Bran", "Holdfast", "Nosewise", "Troy", "Garm", "Biscuit", "Patch", "Amble", "Clout", "Merry", "Hazel", "Bailey", "Tuck", "Burr", "Sorrel", "Ranger", "Gyp", "Ash", "Truelove"};
  static const std::vector<std::string> mice = {"Crumb", "Barley", "Pip", "Nibble", "Button", "Acorn", "Thimble", "Oat", "Speck", "Teasel"};
  return kind == PK_cat ? cats : (kind == PK_dog ? dogs : mice);
}
}  // namespace

const char* petKindName(uint8_t kind) {
  static const char* n[PK_COUNT] = {"cat", "dog", "mouse"};
  return kind < PK_COUNT ? n[kind] : "?";
}

const Pet* Pets::find(uint32_t id) const {
  const auto it = at_.find(id);
  return it == at_.end() ? nullptr : &pets_[it->second];
}

std::vector<const Pet*> Pets::of(PersonId owner) const {
  std::vector<const Pet*> v;
  if (owner == kNoPerson) return v;
  for (const Pet& p : pets_)
    if (p.owner == owner) v.push_back(&p);
  return v;
}

int Pets::homeOf(const Sim& sim, const Pet& p) const {
  if (p.owner == kNoPerson) return -1;
  int home = sim.families.person(p.owner).home;
  if (home < 0) home = sim.families.person(sim.families.spouseOf(p.owner)).home;
  return home >= 0 && home < (int)sim.world.buildings.size() && !sim.world.buildings[(size_t)home].rooms.empty() ? home : -1;
}

int Pets::count(uint8_t kind, bool strays) const {
  return (int)std::count_if(pets_.begin(), pets_.end(), [&](const Pet& p) { return p.kind == kind && (p.owner == kNoPerson) == strays; });
}

// ============================================================ how many, and where

void Pets::homesOf(const Sim& sim, int town, std::vector<int>& homes) const {
  homes.clear();
  for (PersonId id : sim.families.living(town)) {
    const int h = sim.families.person(id).home;
    if (h >= 0 && h < (int)sim.world.buildings.size() && !sim.world.buildings[(size_t)h].rooms.empty()) homes.push_back(h);
  }
  std::sort(homes.begin(), homes.end());
  homes.erase(std::unique(homes.begin(), homes.end()), homes.end());
}

std::array<int, PK_COUNT> Pets::strayTarget(const Sim& sim, int town) const {
  std::array<int, PK_COUNT> n{};
  for (int k = 0; k < PK_COUNT; ++k) n[(size_t)k] = std::max(1, (int)std::lround((float)sim.families.living(town).size() / kPeoplePerStray[k]));
  return n;
}

std::array<int, PK_COUNT> Pets::petTarget(const Sim& sim, int town) const {
  std::vector<int> homes;
  homesOf(sim, town, homes);
  std::array<int, PK_COUNT> n{};
  for (int k = 0; k < PK_COUNT; ++k) n[(size_t)k] = (int)std::lround((float)homes.size() * kHomesWithPet[k]);
  return n;
}

PersonId Pets::keeperIn(const Sim& sim, int home) const {
  for (PersonId id : sim.families.atHome(home)) {
    const Person& p = sim.families.person(id);
    if (p.alive() && p.agent >= 0 && sim.families.grown(id)) return id;
  }
  return kNoPerson;
}

// Cats and dogs keep to a corner by a house, mice to the foot of its wall.
bool Pets::findHaunt(const Sim& sim, Pet& p) {
  const World& w = sim.world;
  int village = -1;  // as many live in the villages as people do
  for (int among = rng_.irange(0, std::max(0, w.settlements[(size_t)p.town].population - 1)); const Settlement& v : w.villages)
    if (v.town == p.town && village < 0)
      if ((among -= v.population) < 0) village = v.id;
  const Settlement& s = w.place(p.town, village);
  std::vector<int> near;
  for (int t = 0; t < 40; ++t) {
    const float a = 6.2832f * rng_.f(), r = s.radius * std::sqrt(rng_.f());
    w.buildingsNear(s.center.x + std::cos(a) * r, s.center.y + std::sin(a) * r, 25.f, near);
    if (near.empty()) continue;
    const Building& b = w.buildings[(size_t)rng_.pick(near)];
    if (!b.solid || b.yard || b.rooms.empty() || b.settlement != p.town) continue;
    const float side = rng_.chance(0.5f) ? 1.f : -1.f;
    const float u = side * rng_.range(doorHalf(b) + 0.8f, std::max(doorHalf(b) + 0.9f, b.w * 0.5f - 0.2f));
    const Vec2 q = b.toWorld(u, b.d * 0.5f + (p.kind == PK_mouse ? 0.35f : 0.9f));
    if (w.blocked(q.x, q.y, p.kind == PK_mouse ? 0.12f : 0.32f) || w.insideOf(q.x, q.y) >= 0 || w.surfaceAt(q.x, q.y) < 0.5f) continue;
    p.haunt = q;
    return true;
  }
  return false;
}

Pet& Pets::add(const Sim& sim, uint8_t kind, int town) {
  Pet p;
  p.id = ++last_;
  p.kind = kind, p.town = town;
  p.coat = (uint8_t)rng_.irange(0, kCoats - 1);
  p.male = rng_.chance(0.5f);
  p.size = kind == PK_dog ? rng_.range(0.72f, 1.2f) : rng_.range(0.88f, 1.12f);
  if (!findHaunt(sim, p)) p.haunt = sim.world.settlements[(size_t)town].plaza;
  at_[p.id] = pets_.size();
  pets_.push_back(std::move(p));
  return pets_.back();
}

void Pets::remove(size_t i) {
  at_.erase(pets_[i].id);
  if (i + 1 < pets_.size()) {
    pets_[i] = std::move(pets_.back());
    at_[pets_[i].id] = i;
  }
  pets_.pop_back();
}

// ============================================================ owners

// The families do not know where the player is.
int Pets::townOf(const Sim& sim, PersonId owner) { return owner == sim.player.person ? std::max(0, sim.player.settlement) : sim.families.person(owner).town; }

void Pets::give(const Sim& sim, Pet& p, PersonId owner) {
  p.owner = owner;
  p.town = townOf(sim, owner);
  p.along = false;
  if (!p.name.empty()) return;
  const auto& list = names(p.kind);
  const auto theirs = of(owner);
  const size_t first = (size_t)(rng_.next() % list.size());
  for (size_t k = 0; k < list.size(); ++k) {
    const std::string& n = list[(first + k) % list.size()];
    if (std::any_of(theirs.begin(), theirs.end(), [&](const Pet* o) { return o->name == n; })) continue;
    p.name = n;
    return;
  }
  p.name = list[first];
}

Pets::Adopted Pets::adopt(const Sim& sim, uint32_t id, PersonId owner) {
  const auto it = at_.find(id);
  if (it == at_.end() || owner == kNoPerson || !sim.families.person(owner).alive()) return Adopted::Gone;
  if (pets_[it->second].owner != kNoPerson) return Adopted::Taken;
  if ((int)of(owner).size() >= kMost) return Adopted::TooMany;
  give(sim, pets_[it->second], owner);
  return Adopted::Yes;
}

void Pets::release(uint32_t id, Vec2 where, int town) {
  const auto it = at_.find(id);
  if (it == at_.end()) return;
  Pet& p = pets_[it->second];
  p.owner = kNoPerson, p.along = false;
  p.haunt = where, p.town = town;
}

void Pets::bring(uint32_t id, bool along) {
  const auto it = at_.find(id);
  if (it != at_.end()) pets_[it->second].along = along;
}

void Pets::caught(uint32_t id) {
  const auto it = at_.find(id);
  if (it != at_.end() && pets_[it->second].kind == PK_mouse && pets_[it->second].owner == kNoPerson) remove(it->second);
}

// ============================================================ the years go by

void Pets::found(const Sim& sim) {
  pets_.clear(), at_.clear();
  last_ = 0, tally = Tally{};
  rng_ = Rng::fromSeed(sim.world.params.seed, 6601);
  std::vector<int> homes;
  for (const Settlement& s : sim.world.settlements) {
    const auto strays = strayTarget(sim, s.id), kept = petTarget(sim, s.id);
    homesOf(sim, s.id, homes);
    for (uint8_t k = 0; k < PK_COUNT; ++k) {
      for (int i = 0; i < strays[k]; ++i) add(sim, k, s.id);
      for (size_t i = homes.size(); i > 1; --i) std::swap(homes[i - 1], homes[(size_t)(rng_.next() % i)]);
      int left = kept[k];
      for (size_t i = 0; i < homes.size() && left > 0; ++i)
        if (const PersonId keeper = keeperIn(sim, homes[i])) give(sim, add(sim, k, s.id), keeper), --left;
    }
  }
}

void Pets::feed(Sim& sim) {
  std::vector<int> mice(sim.world.settlements.size(), 0);
  for (const Pet& p : pets_) {
    if (p.kind == PK_mouse) {
      if (p.owner == kNoPerson) ++mice[(size_t)p.town];
      continue;
    }
    const int who = p.owner != kNoPerson && p.owner != sim.player.person ? sim.families.person(p.owner).agent : -1;
    if (who < 0 || !sim.agents[(size_t)who].alive) continue;
    if (float& larder = sim.agents[(size_t)who].larder; larder > kLeastLarder) larder -= kBite[p.kind], tally.scraps += kBite[p.kind];
  }
  tally.cornToday = 0;
  if (sim.econ.grain < 0) return;
  for (Settlement& s : sim.world.settlements) {
    float& corn = s.marketStock[(size_t)sim.econ.grain];
    const float q = std::min(corn, kMouseCorn * (float)mice[(size_t)s.id]);
    corn -= q, tally.cornToday += q * sim.econ.def(sim.econ.grain).foodValue();
  }
  tally.corn += tally.cornToday;
}

// The more there are the more the cats find, and the less room there is for young ones.
void Pets::breedMice(const Sim& sim, int town, std::vector<uint32_t>& mice, int cats) {
  const float people = (float)std::max<size_t>(1, sim.families.living(town).size()), n = (float)mice.size();
  const int grain = sim.econ.grain;
  const float corn = grain >= 0 ? std::min(1.f, sim.world.settlements[(size_t)town].marketStock[(size_t)grain] / (kCornForAll * people)) : 1.f;
  auto whole = [&](float x) { return (int)x + (rng_.chance(x - std::floor(x)) ? 1 : 0); };
  const int born = whole(kLitters * n * std::max(0.f, corn - n * kPeoplePerMouse / people)) + (n < 2.f ? 1 : 0);  // now and then one comes in with a cart
  const int caught = std::min((int)mice.size(), whole(n * std::min(0.5f, kCatches * (float)cats / people)));
  for (int k = 0; k < caught; ++k) {
    const size_t i = (size_t)(rng_.next() % mice.size());
    if (const auto it = at_.find(mice[i]); it != at_.end()) remove(it->second);
    mice[i] = mice.back(), mice.pop_back();
  }
  for (int k = 0; k < born; ++k) add(sim, PK_mouse, town);
  tally.born += born, tally.caught += caught;
}

void Pets::night(const Sim& sim) {
  const Families& fam = sim.families;
  // pets of those who have died or left
  for (Pet& p : pets_) {
    if (p.owner == kNoPerson) continue;
    const Person& o = fam.person(p.owner);
    if (o.alive()) {
      p.town = townOf(sim, o.id);
      continue;
    }
    PersonId next = fam.person(o.spouse).alive() ? o.spouse : (o.home >= 0 ? keeperIn(sim, o.home) : kNoPerson);
    if (!next) next = fam.heirOf(o.id, [&](const Person& q) { return q.alive() && q.home >= 0 && fam.grown(q.id); });
    const int home = homeOf(sim, p);
    if (next && (int)of(next).size() < kMost) {
      give(sim, p, next);
    } else {  // before the door it knows
      p.owner = kNoPerson, p.along = false;
      if (home >= 0) {
        const Building& b = sim.world.buildings[(size_t)home];
        p.haunt = b.toWorld(doorHalf(b) + 0.8f, b.d * 0.5f + 0.9f);
        if (!sim.world.blocked(p.haunt.x, p.haunt.y, 0.3f)) continue;
      }
      if (!findHaunt(sim, p)) p.haunt = sim.world.settlements[(size_t)p.town].plaza;
    }
  }
  std::vector<int> homes;
  for (const Settlement& s : sim.world.settlements) {
    std::array<std::vector<uint32_t>, PK_COUNT> strays;
    std::array<int, PK_COUNT> kept{};
    std::array<std::set<int>, PK_COUNT> with;
    for (const Pet& p : pets_) {
      if (p.town != s.id) continue;
      if (p.owner == kNoPerson) strays[p.kind].push_back(p.id);
      else if (p.owner != sim.player.person) ++kept[p.kind], with[p.kind].insert(homeOf(sim, p));
    }
    const auto wantStrays = strayTarget(sim, s.id), wantKept = petTarget(sim, s.id);
    homesOf(sim, s.id, homes);
    for (uint8_t k = 0; k < PK_COUNT && !homes.empty(); ++k) {
      // some households take in a stray
      const int missing = wantKept[k] - kept[k];
      int moves = missing > 0 ? (int)std::ceil((float)missing * kMovedIn) : 0;
      for (int t = 0; t < moves * 8 && moves > 0 && !strays[k].empty(); ++t) {
        const int home = rng_.pick(homes);
        const PersonId keeper = keeperIn(sim, home);
        if (!keeper || with[k].count(home)) continue;
        const size_t i = (size_t)(rng_.next() % strays[k].size());
        if (adopt(sim, strays[k][i], keeper) != Adopted::Yes) continue;
        strays[k][i] = strays[k].back(), strays[k].pop_back();
        with[k].insert(home), --moves;
      }
      if (k == PK_mouse) {
        breedMice(sim, s.id, strays[k], (int)std::count_if(pets_.begin(), pets_.end(), [&](const Pet& p) { return p.kind == PK_cat && p.town == s.id && !p.along; }));
        continue;
      }
      // young ones take the free corners; where there are too many, some wander off
      const int free = wantStrays[k] - (int)strays[k].size();
      for (int i = 0; i < (free > 0 ? (free + 1) / 2 : 0); ++i) add(sim, k, s.id);
      if (free < -(wantStrays[k] / 2 + 1)) {
        const auto it = at_.find(strays[k][(size_t)(rng_.next() % strays[k].size())]);
        if (it != at_.end()) remove(it->second);
      }
    }
    // mended or new houses may stand where a stray used to sit
    for (Pet& p : pets_)
      if (p.town == s.id && p.owner == kNoPerson && sim.world.blocked(p.haunt.x, p.haunt.y, 0.1f)) findHaunt(sim, p);
  }
}
