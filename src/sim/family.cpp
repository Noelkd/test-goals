#include "sim/family.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "core/util.h"
#include "core/xml.h"

namespace {

const std::vector<std::string> kMen = {
    "Aldric", "Bryn", "Cedric", "Edric", "Gareth", "Ivo", "Kael", "Merek", "Orin", "Perrin", "Tomas", "Ulric", "Yorick", "Ansel", "Corwin",
    "Ewan", "Gideon", "Jorah", "Marlow", "Osric", "Rhys", "Tobin", "Vance", "Zephyr", "Alaric", "Bertram", "Conrad", "Dunstan", "Emrys",
    "Falk", "Godwin", "Hamo", "Hugh", "Jocelyn", "Lambert", "Miles", "Nicol", "Odo", "Piers", "Quentin", "Ranulf", "Roland", "Simon",
    "Tancred", "Walter", "Warin", "Wymond", "Adam", "Baldwin", "Drogo"};
const std::vector<std::string> kWomen = {
    "Dagna", "Fenna", "Hilda", "Jenna", "Liora", "Nessa", "Rowan", "Sable", "Vera", "Wren", "Zara", "Bettina", "Delia", "Freya", "Halcyon",
    "Isolde", "Kestrel", "Lena", "Nadia", "Petra", "Selene", "Ursula", "Willa", "Yara", "Alba", "Quin", "Agnes", "Beatrix", "Cecily",
    "Denise", "Edith", "Elinor", "Emma", "Giselle", "Ida", "Joan", "Juliana", "Katrin", "Mabel", "Margery", "Matilda", "Maud", "Muriel",
    "Odette", "Philippa", "Rosamund", "Sabina", "Sibyl", "Thea", "Winifred"};
const char* kSurA[] = {"Ash", "Brook", "Black", "Cold", "Dun", "East", "Fair", "Frost", "Grey", "Hawk", "Hollow", "Iron", "King", "Lark",
                       "Mill", "North", "Oak", "Red", "Stone", "Thorn", "Under", "Vale", "West", "White", "Winter", "Yarrow", "Ember", "Raven",
                       "Marsh", "Fern", "Goose", "Salt", "Birch", "Copper", "Long", "Wolf"};
const char* kSurB[] = {"down", "water", "more", "wick", "holm", "moor", "ley", "vale", "sleigh", "brook", "gate", "hurst", "bridge", "wood",
                       "hill", "lock", "briar", "bane", "field", "well", "ford", "stead", "worth", "croft", "by", "combe"};

std::string makeSurname(Rng& r) {
  for (;;) {
    std::string a = kSurA[r.next() % std::size(kSurA)], b = kSurB[r.next() % std::size(kSurB)];
    if (util::lower(a) != b && a.back() != b[0]) return a + b;
  }
}

}  // namespace

const char* deathCauseText(uint8_t c) {
  static const char* n[] = {"", "of old age", "of an illness", "in childhood", "of want", "by violence"};
  return c < std::size(n) ? n[c] : "";
}

// ============================================================ rules

bool FamilyRules::load(const std::string& assetsDir, std::string& err) {
  const std::string path = util::pathJoin(assetsDir, "family/family.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  if (root.tag != "family") return err = path + ": root element must be <family>", false;
  struct Field { const char* name; float* to; float least, most; };
  const Field fields[] = {{"days-per-year", &daysPerYear, 0.1f, 10000}, {"grown", &grown, 5, 30}, {"marry-men", &marryMen, 10, 60},
                          {"marry-women", &marryWomen, 10, 60}, {"wedding", &wedding, 0, 1}, {"fertile", &fertile, 15, 80}, {"birth", &birth, 0, 1},
                          {"infant-death", &infantDeath, 0, 1}, {"child-death", &childDeath, 0, 1}, {"adult-death", &adultDeath, 0, 1},
                          {"ageing", &ageing, 0, 1}, {"ageing-rise", &ageingRise, 0, 1}, {"founding-years", &foundingYears, 0, 400}, {"child-food", &childFood, 0, 1}};
  for (auto& [key, value] : root.attrs) {
    auto f = std::find_if(std::begin(fields), std::end(fields), [&k = key](const Field& x) { return k == x.name; });
    if (f == std::end(fields)) return err = path + ": unknown setting '" + key + "'", false;
    char* end = nullptr;
    const float v = std::strtof(value.c_str(), &end);
    if (end == value.c_str() || *end || !(v >= f->least && v <= f->most))
      return err = util::fmt("%s: %s must be a number from %g to %g", path.c_str(), f->name, f->least, f->most), false;
    *f->to = v;
  }
  return true;
}

float FamilyRules::deathRate(float age) const {
  if (age < 1.f) return infantDeath;
  if (age < grown) return childDeath;
  return std::min(1.f, adultDeath + ageing * std::exp(ageingRise * (age - 20.f)));
}

float FamilyRules::childrenPerAdult() const {
  double alive = 1, young = 0, old = 0;
  for (int a = 0; a < 120; ++a) {
    (a < (int)grown ? young : old) += alive;
    alive *= 1.0 - deathRate((float)a);
  }
  return (float)(young / std::max(1.0, old));
}

// ============================================================ looking things up

const std::vector<PersonId>& Families::atHome(int b) const {
  static const std::vector<PersonId> none;
  return b >= 0 && (size_t)b < homes_.size() ? homes_[(size_t)b] : none;
}

float Families::age(PersonId id) const {
  const Person& p = person(id);
  return std::max(0.f, (p.cause != DC_none ? p.died : now_) - p.born);
}

PersonId Families::spouseOf(PersonId id) const {
  const PersonId s = person(id).spouse;
  return person(s).alive() ? s : kNoPerson;
}

std::vector<PersonId> Families::childrenOf(PersonId id, bool livingOnly) const {
  std::vector<PersonId> out;
  for (PersonId c : person(id).children)
    if (!livingOnly || person(c).alive()) out.push_back(c);
  return out;
}

std::vector<PersonId> Families::siblingsOf(PersonId id, bool livingOnly) const {
  std::vector<PersonId> out;
  const Person& p = person(id);
  for (PersonId parent : {p.father, p.mother})
    for (PersonId c : person(parent).children)
      if (c != id && (!livingOnly || person(c).alive()) && std::find(out.begin(), out.end(), c) == out.end()) out.push_back(c);
  std::stable_sort(out.begin(), out.end(), [&](PersonId a, PersonId b) { return person(a).born < person(b).born; });
  return out;
}

bool Families::related(PersonId a, PersonId b) const {
  if (a == b) return true;
  auto roots = [&](PersonId id, PersonId out[7]) {
    const Person& p = person(id);
    out[0] = id, out[1] = p.mother, out[2] = p.father;
    out[3] = person(p.mother).mother, out[4] = person(p.mother).father;
    out[5] = person(p.father).mother, out[6] = person(p.father).father;
  };
  PersonId ra[7], rb[7];
  roots(a, ra), roots(b, rb);
  for (PersonId x : ra)
    for (PersonId y : rb)
      if (x != kNoPerson && x == y) return true;
  return false;
}

// The first of somebody's descendants, eldest line first.
bool Families::lineOf(PersonId id, PersonId except, int depth, PersonId& out, const std::function<bool(const Person&)>& fit) const {
  for (PersonId c : person(id).children) {
    if (c == except) continue;
    if (person(c).alive() && (!fit || fit(person(c)))) return out = c, true;
    if (depth > 0 && lineOf(c, except, depth - 1, out, fit)) return true;
  }
  return false;
}

PersonId Families::heirOf(PersonId id, const std::function<bool(const Person&)>& fit) const {
  const Person& p = person(id);
  PersonId out = kNoPerson;
  auto ok = [&](PersonId x) { return person(x).alive() && (!fit || fit(person(x))); };
  if (lineOf(id, id, 4, out, fit)) return out;
  const auto siblings = siblingsOf(id, false);
  for (PersonId s : siblings)
    if (ok(s)) return s;
  for (PersonId s : siblings)
    if (lineOf(s, id, 3, out, fit)) return out;
  for (PersonId q : {p.father, p.mother, p.spouse})
    if (ok(q)) return q;
  for (PersonId parent : {p.father, p.mother})  // uncles, aunts and cousins
    for (PersonId s : siblingsOf(parent, false)) {
      if (ok(s)) return s;
      if (lineOf(s, id, 3, out, fit)) return out;
    }
  return kNoPerson;
}

const std::string& Families::householdName(int b) const {
  static const std::string none;
  const std::string* best = &none;
  int bestN = 0;
  const auto& in = atHome(b);
  for (PersonId id : in) {
    const std::string& s = person(id).surname;
    const int n = (int)std::count_if(in.begin(), in.end(), [&](PersonId o) { return person(o).surname == s; });
    if (n > bestN) bestN = n, best = &s;
  }
  return *best;
}

std::string Families::kinship(PersonId of, PersonId who) const {
  const Person &a = person(of), &b = person(who);
  if (of == who || !a.id || !b.id) return {};
  const bool w = b.woman;
  if (a.spouse == who) return b.cause != DC_none ? (w ? "late wife" : "late husband") : (w ? "wife" : "husband");
  if (a.mother == who) return "mother";
  if (a.father == who) return "father";
  if (b.mother == of || b.father == of) return w ? "daughter" : "son";
  auto parent = [&](const Person& child, PersonId x) { return x && (child.mother == x || child.father == x); };
  auto siblings = [&](const Person& x, const Person& y) { return x.id != y.id && ((x.mother && x.mother == y.mother) || (x.father && x.father == y.father)); };
  if (siblings(a, b)) return w ? "sister" : "brother";
  for (PersonId q : {a.mother, a.father}) {
    if (!q) continue;
    if (parent(person(q), who)) return w ? "grandmother" : "grandfather";
    if (siblings(person(q), b)) return w ? "aunt" : "uncle";
  }
  for (PersonId q : {b.mother, b.father}) {
    if (!q) continue;
    if (parent(person(q), of)) return w ? "granddaughter" : "grandson";
    if (siblings(person(q), a)) return w ? "niece" : "nephew";
  }
  return related(of, who) ? "cousin" : "";
}

// ============================================================ what happens to people

PersonId Families::add() {
  Person p;
  p.id = (PersonId)people_.size();
  people_.push_back(std::move(p));
  return people_.back().id;
}

void Families::report(uint8_t kind, PersonId who, PersonId other, int town, int32_t day) {
  if (history_) return;
  news_.push_back({kind, who, other, town, day});
  recent_.push_back(news_.back());
}

void Families::settle(Person& p, int building) {
  if (p.home >= 0) {
    auto& h = homes_[(size_t)p.home];
    h.erase(std::remove(h.begin(), h.end(), p.id), h.end());
  }
  p.home = building;
  if (building < 0) return;
  if ((size_t)building >= homes_.size()) homes_.resize((size_t)building + 1);
  homes_[(size_t)building].push_back(p.id);
}

void Families::leaveTown(Person& p) {
  settle(p, -1);
  auto& l = living_[(size_t)p.town];
  l.erase(std::remove(l.begin(), l.end(), p.id), l.end());
}

void Families::moveHome(PersonId id, int building) {
  for (PersonId c : person(id).children) {
    Person& k = person(c);
    if (k.alive() && !grown(c) && k.town == person(id).town) settle(k, building);
  }
  settle(person(id), building);
}

void Families::moveTown(PersonId id, int town) {
  std::vector<PersonId> all = childrenOf(id);
  all.erase(std::remove_if(all.begin(), all.end(), [&](PersonId c) { return grown(c); }), all.end());
  all.push_back(id);
  for (PersonId x : all) {
    Person& p = person(x);
    if (p.town == town) continue;
    leaveTown(p);
    p.town = town;
    living_[(size_t)town].push_back(x);
  }
}

void Families::founderLooks(Person& p) {
  static const float kSkin[10] = {0, 0, 0, 1, 1, 1, 2, 2, 3, 4};
  p.skin = std::clamp(kSkin[rng_.next() % 10] + rng_.range(-0.3f, 0.3f), 0.f, 4.f);
  p.build = rng_.range(0.95f, 1.05f);
  for (uint8_t& g : p.hair) g = (uint8_t)(p.skin >= 2.5f ? rng_.next() % 2 : 1 + rng_.next() % 5);
}

PersonId Families::traveller(float age) {
  const PersonId id = add();
  Person& p = person(id);
  p.first = rng_.pick(kMen);
  p.surname = p.maiden = makeSurname(rng_);
  p.born = now_ - age;
  p.skin = 1.f, p.hair[0] = p.hair[1] = 2;  // as FigureRenderer::dress draws the player
  return id;
}

PersonId Families::arrive(int town, bool woman, float age, int32_t day) {
  const PersonId id = add();
  Person& p = person(id);
  p.woman = woman;
  p.first = rng_.pick(woman ? kWomen : kMen);
  p.surname = p.maiden = makeSurname(rng_);
  p.born = now_ - age;
  p.town = town;
  founderLooks(p);
  living_[(size_t)town].push_back(id);
  report(FamilyNews::Arrival, id, kNoPerson, town, day);
  return id;
}

PersonId Families::bear(PersonId mother, int32_t day) {
  const PersonId father = person(mother).spouse, id = add();
  Person& p = person(id);
  Person &m = person(mother), &f = person(father);
  p.mother = mother, p.father = father;
  p.woman = rng_.chance(0.5f);
  p.born = now_ - rng_.f() * step_;  // some time since the last night, or year of the island's history
  p.surname = p.maiden = f.surname;
  p.house = f.house >= 0 ? f.house : m.house;
  p.town = m.town;
  // often named after a grandparent, never like a living brother or sister
  const auto& pool = p.woman ? kWomen : kMen;
  if (rng_.chance(0.35f)) p.first = person(p.woman ? (rng_.chance(0.5f) ? m.mother : f.mother) : (rng_.chance(0.5f) ? f.father : m.father)).first;
  auto taken = [&] {
    for (PersonId s : {mother, father})
      for (PersonId c : person(s).children)
        if (person(c).alive() && person(c).first == p.first) return true;
    return p.first.empty();
  };
  for (int k = 0; k < 20 && taken(); ++k) p.first = rng_.pick(pool);
  p.skin = std::clamp(m.skin + (f.skin - m.skin) * rng_.range(0.3f, 0.7f) + rng_.range(-0.2f, 0.2f), 0.f, 4.f);
  p.build = std::clamp(1.f + 0.8f * ((m.build + f.build) * 0.5f - 1.f) + rng_.range(-0.03f, 0.03f), 0.92f, 1.08f);
  p.hair[0] = m.hair[rng_.next() & 1], p.hair[1] = f.hair[rng_.next() & 1];
  m.children.push_back(id);
  f.children.push_back(id);
  living_[(size_t)p.town].push_back(id);
  settle(p, m.home);
  report(FamilyNews::Birth, id, mother, p.town, day);
  return id;
}

bool Families::canWed(PersonId a, PersonId b) const {
  const Person &p = person(a), &q = person(b);
  return p.alive() && q.alive() && p.woman != q.woman && !p.celibate && !q.celibate && !spouseOf(a) && !spouseOf(b) && grown(a) && grown(b) && !related(a, b);
}

bool Families::wed(PersonId a, PersonId b, int32_t day) {
  if (!canWed(a, b)) return false;
  Person &man = person(person(a).woman ? b : a), &wife = person(person(a).woman ? a : b);
  man.spouse = wife.id;
  wife.spouse = man.id;
  wife.surname = man.surname;
  report(FamilyNews::Wedding, man.id, wife.id, man.town, day);
  return true;
}

void Families::die(PersonId id, uint8_t cause, int32_t day) {
  Person& p = person(id);
  if (!p.alive()) return;
  p.cause = cause == DC_none ? (uint8_t)DC_illness : cause;
  p.died = now_;
  p.agent = -1;
  leaveTown(p);
  report(FamilyNews::Death, id, kNoPerson, p.town, day);
  for (PersonId c : p.children)
    if (person(c).alive() && !grown(c)) adopt(c);  // unless the other parent lives
}

void Families::depart(PersonId id, int32_t day) {
  Person& p = person(id);
  if (!p.alive()) return;
  p.agent = -1;
  leaveTown(p);
  p.gone = true;
  report(FamilyNews::Departure, id, kNoPerson, p.town, day);
}

void Families::adopt(PersonId child) {
  Person& c = person(child);
  if (person(c.mother).alive() || person(c.father).alive()) return;
  PersonId to = kNoPerson;
  auto offer = [&](PersonId x) {
    if (!to && person(x).alive() && grown(x) && person(x).town == c.town) to = x;
  };
  for (PersonId s : siblingsOf(child)) offer(s);
  for (PersonId q : {c.mother, c.father}) offer(person(q).mother), offer(person(q).father);
  for (PersonId q : {c.mother, c.father})
    for (PersonId s : siblingsOf(q)) offer(s);
  const auto& l = living_[(size_t)c.town];
  for (int k = 0; k < 40 && !to; ++k) offer(l[rng_.next() % l.size()]);
  if (to) settle(c, person(to).home);
}

void Families::houseOrphans(int town) {
  const std::vector<PersonId> all = living_[(size_t)town];
  for (PersonId id : all)
    if (person(id).home < 0 && !grown(id)) adopt(id);
}

// Every single woman of age has a chance to marry the best match among a few men of her town.
void Families::matchmaking(float years, int32_t day) {
  std::vector<PersonId> men, women;
  for (auto& town : living_) {
    men.clear(), women.clear();
    for (PersonId id : town) {
      const Person& p = person(id);
      const float a = now_ - p.born;
      if (p.house >= 0 || p.celibate || a < (p.woman ? rules.marryWomen : rules.marryMen) || a > (p.woman ? 50.f : 60.f) || spouseOf(id)) continue;
      (p.woman ? women : men).push_back(id);
    }
    for (PersonId w : women) {
      if (men.empty()) break;
      if (!rng_.chance(rules.wedding * years)) continue;
      int best = -1;
      float bestGap = 14.f;
      for (int k = 0; k < 10; ++k) {
        const int i = (int)(rng_.next() % men.size());
        const float gap = std::fabs((person(w).born - person(men[(size_t)i]).born) - 3.f);  // he is usually a little older
        if (gap < bestGap && canWed(men[(size_t)i], w)) best = i, bestGap = gap;
      }
      if (best < 0 || (refuses && refuses(w, men[(size_t)best]))) continue;  // he asks, and she may bear him a grudge
      wed(men[(size_t)best], w, day);
      men[(size_t)best] = men.back();
      men.pop_back();
    }
  }
}

void Families::newDay(int32_t day) {
  news_.clear();
  recent_.erase(recent_.begin(), std::find_if(recent_.begin(), recent_.end(), [&](const FamilyNews& n) { return n.day >= day - 14; }));
}

void Families::pass(float years, int32_t day, const std::function<bool(const Person&)>& spare) {
  now_ += years;
  step_ = years;
  const float kids = rules.childrenPerAdult();
  std::vector<PersonId> lot;
  for (size_t t = 0; t < living_.size(); ++t) {
    lot = living_[t];  // deaths and births change the list
    const float full = (float)std::max(1, target_[t]) * (1.f + kids);
    const float room = std::clamp(1.f + 6.f * (1.f - (float)lot.size() / full), 0.15f, 2.5f);
    for (PersonId id : lot) {
      const Person& p = person(id);
      const float a = now_ - p.born;
      if (rng_.f() < rules.deathRate(a) * years) {
        if (spare && spare(p)) continue;
        const bool old = a >= rules.grown && rng_.f() * rules.deathRate(a) > rules.adultDeath && a > 50.f;
        die(id, a < rules.grown ? DC_childhood : (old ? DC_age : DC_illness), day);
      } else if (p.woman && a >= rules.marryWomen && a < rules.fertile && spouseOf(id) && person(p.spouse).town == p.town && rng_.f() < rules.birth * room * years) {
        bear(id, day);
      }
    }
  }
  matchmaking(years, day);
}

void Families::found(uint64_t seed, const std::vector<int>& grownPerTown) {
  people_.assign(1, Person{});
  living_.assign(grownPerTown.size(), {});
  homes_.clear();
  news_.clear(), recent_.clear();
  target_ = grownPerTown;
  rng_ = Rng::fromSeed(seed, 6060);
  now_ = 0;
  history_ = true;
  const float kids = rules.childrenPerAdult();
  for (size_t t = 0; t < target_.size(); ++t)
    for (int i = 0; i < (int)((float)target_[t] * (1.f + kids)); ++i) arrive((int)t, i & 1, rng_.range(0.f, 58.f), 0);
  for (int y = 0; y < (int)rules.foundingYears; ++y) pass(1.f, 0);
  history_ = false;
}
