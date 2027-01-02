#include "sim/stables.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "core/rng.h"
#include "sim/sim.h"

namespace {
constexpr float kBulk = 0.78f;       // of the price, what a dealer pays the breeder
constexpr float kSecondHand = 0.5f;  // of its worth, what a dealer gives for one that is no longer needed
constexpr float kHay = 0.7f;         // a day, for a horse that stands at home; grooms use as much (assets/jobs/28_carters.xml)
constexpr float kFoodCoin = 3.f;     // never spent on a horse
constexpr int kKeeps = 2, kMostKept = 5;  // horses a dealer likes to have, and at most when people are waiting
constexpr int kOpen = 7, kShut = 16;  // o'clock
constexpr float kPace = 70.f;        // metres a minute from town to town
constexpr int kStarved = 8;          // days without hay after which the owner gives it up
constexpr int kUnsold = 3;           // and after which a dealer turns it out to grass
// GUESS: what the work loses
constexpr float kNoHorse = 0.35f, kNoShoes = 0.75f, kNoHarness = 0.85f;
constexpr float kShabby = 0.5f;         // harness that a house of nobles no longer rides out with

float roll(uint32_t id, int day, int what) { return (float)(hash64((uint64_t)id * 2654435761u + (uint64_t)day * 7919u + (uint64_t)what * 104729u) >> 40) / 16777216.f; }
bool theirs(const Horse& h, const Agent& a) { return h.owner == (int)a.id && h.ownerWas == a.person; }
Vec2 center(const Building& b) { return {b.x, b.y}; }
}  // namespace

Horse* Stables::get(uint32_t id) {
  for (Horse& h : all)
    if (id && h.beast.id == id) return &h;
  return nullptr;
}

const Horse* Stables::of(const Agent& a) const { return find(a.horse); }

bool Stables::deals(const Sim& sim, const Agent& a) {
  if (sim.econ.horses < 0) return false;
  for (auto& i : sim.jobs.occ(a.occ).outputs)
    if (i.res == sim.econ.horses) return i.resold;
  return false;
}

bool Stables::needs(const Sim& sim, const Agent& a) const { return a.alive && sim.jobs.occ(a.occ).horse; }

float Stables::worth(const Sim& sim, const Horse& h, int town) const {
  const float age = (float)(sim.day() - h.beast.born);
  return sim.priceOf(town, sim.econ.horses) * std::clamp(1.f - (age - 480.f) / 720.f, 0.3f, 1.f);
}

// Coin for something they need more than they have: from the house for those who belong to it, else the stallkeepers
// advance it to whoever sells something, and are paid back out of that.
bool Stables::fund(Sim& sim, Agent& a, float need) const {
  float lack = need + kFoodCoin - a.coin;
  if (lack <= 0.f) return true;
  if (sim.jobs.at(a.job).closed && a.settlement < sim.nobility.seats.size()) {
    double& coffer = sim.nobility.seats[a.settlement].coffer;
    if (coffer < lack) return false;
    coffer -= lack, a.coin += lack;
    return true;
  }
  const Occupation& oc = sim.jobs.occ(a.occ);
  double& till = sim.world.settlements[a.settlement].marketCoin;
  if (oc.loot > 0 || sim.salaried(oc) || a.slate > 0.3f * need || lack > till * 0.1) return false;
  till -= lack, a.coin += lack, a.slate += lack;
  return true;
}

void Stables::own(Sim& sim, Horse& h, Agent& a) {
  h.owner = (int)a.id, h.ownerWas = a.person, h.promised = false, h.unfed = 0;
  h.sale = deals(sim, a);
  if (!h.sale) a.horse = h.beast.id;
}

// The stable of the town that is nearest to its owner, or the owner's own yard when no groom has time for it.
void Stables::place(Sim& sim, Horse& h) {
  const Agent* a = h.owner >= 0 ? &sim.agents[(size_t)h.owner] : nullptr;
  if (a) h.town = a->settlement;
  int at = a ? (a->storeB >= 0 && h.sale ? a->storeB : a->homeB) : h.at;
  if (h.groomed || h.sale || !a) {
    float best = 1e30f;
    const Vec2 from = at >= 0 ? center(sim.world.buildings[(size_t)at]) : sim.world.settlements[(size_t)h.town].center;
    for (int b : yards_[(size_t)h.town])
      if (const float d = dist2(center(sim.world.buildings[(size_t)b]), from); d < best) best = d, at = b;
  }
  if (at == h.at) return;
  h.at = at;
  for (h.slot = 0; std::any_of(all.begin(), all.end(), [&](const Horse& o) { return &o != &h && o.at == at && o.slot == h.slot; });) ++h.slot;
}

// A dealer who has too many, or no hay for one, turns it out with the nearest herd of mares, whose keeper sells it another day.
bool Stables::toGrass(Sim& sim, const Horse& h) {
  Herd* best = nullptr;
  float bestD = 1e30f;
  for (Herd& k : sim.livestock.herds) {
    if (k.kind != SK_horses || k.farm < 0 || k.keeper < 0) continue;
    if (const float d = dist2(sim.world.settlements[(size_t)h.town].center, center(sim.world.buildings[(size_t)k.farm])); d < bestD) bestD = d, best = &k;
  }
  if (!best) return false;
  best->beasts.push_back(h.beast), ++tally.turnedOut;
  return true;
}

// Somebody has no use for it any more, or has died: the dealer with the fewest takes it, in this town if there is one.
void Stables::toDealer(Sim& sim, Horse& h, Agent* from) {
  Agent* best = nullptr;
  int least = 1 << 30;
  for (Agent& a : sim.agents) {
    if (!a.alive || !deals(sim, a) || theirs(h, a)) continue;
    const int has = (int)std::count_if(all.begin(), all.end(), [&](const Horse& o) { return theirs(o, a); }) + (a.settlement == h.town ? 0 : 100);
    if (has < least) least = has, best = &a;
  }
  ++tally.returned;
  if (from) from->horse = 0;
  h.sale = true, h.promised = false, h.unfed = 0;
  h.owner = -1, h.ownerWas = kNoPerson;
  if (!best) return;  // the town sells it
  if (from) {
    const float pays = std::clamp(worth(sim, h, best->settlement) * kSecondHand, 0.f, std::max(0.f, best->coin - kFoodCoin));
    best->coin -= pays, best->earned -= pays, from->coin += pays;
  }
  if (best->settlement != h.town)
    h.arrives = sim.minute() + (int32_t)(dist(sim.world.settlements[(size_t)h.town].center, sim.world.settlements[best->settlement].center) / kPace);
  own(sim, h, *best);
  place(sim, h);
}

void Stables::refit(Sim& sim) {
  std::unordered_map<uint32_t, const Horse*> byId;
  for (const Horse& h : all) byId[h.beast.id] = &h;
  for (Agent& a : sim.agents) {
    if (!a.horse && !sim.jobs.occ(a.occ).horse) continue;
    const auto it = byId.find(a.horse);
    const Horse* h = it != byId.end() && theirs(*it->second, a) ? it->second : nullptr;
    if (!h) a.horse = 0;
    if (h && h->arrives > sim.minute()) h = nullptr;
    a.pull = h ? (h->shoes > 0 ? 1.f : kNoShoes) * (h->harness > 0 ? 1.f : kNoHarness) * (0.7f + 0.3f * std::min(1.f, h->care / 0.85f)) : kNoHorse;
    if (sim.jobs.occ(a.occ).tool == sim.econ.horses) a.toolWear = h ? std::min(0.95f, (float)(sim.day() - h->beast.born) / (float)(kOld + 240)) : 1.f, a.toolAsked = true;  // asked for in night()
  }
}

void Stables::found(Sim& sim) {
  all.clear(), kept_.clear(), tally = Tally{};
  for (Agent& a : sim.agents) a.horse = 0, a.pull = 1.f;
  if (sim.econ.horses < 0) return;
  yards_.assign(sim.world.settlements.size(), {});
  auto one = [&](Agent& a, int k) {
    Horse h;
    h.beast.id = sim.livestock.nextId();
    const float r = roll(h.beast.id, k, 1);
    h.beast.born = sim.day() - (deals(sim, a) ? 130 + (int)(r * 200.f) : 130 + (int)(r * 800.f));
    h.beast.coat = (uint8_t)(roll(h.beast.id, k, 2) * 4.f), h.beast.male = roll(h.beast.id, k, 3) < 0.6f;
    h.shoes = roll(h.beast.id, k, 4), h.harness = roll(h.beast.id, k, 5), h.groomed = true;
    h.town = a.settlement;
    own(sim, h, a);
    all.push_back(h);
  };
  for (Agent& a : sim.agents) {
    if (needs(sim, a)) one(a, 0);
    if (a.alive && deals(sim, a)) one(a, 0), one(a, 1);
  }
  for (const Building& b : sim.world.buildings)
    if (b.structureId == "carters_workshop" || b.structureId == "carters_workshop_great") yards_[(size_t)b.settlement].push_back(b.id);
  for (Horse& h : all) place(sim, h);
  refit(sim);
}

void Stables::bought(Sim& sim, const Drive& d) {
  Agent& a = sim.agents[(size_t)d.shares[0].buyer];
  const bool there = a.alive && a.person == d.shares[0].buyerWas && deals(sim, a);
  for (const Beast& b : d.beasts) {
    all.emplace_back();
    Horse& h = all.back();
    h.beast = b, h.beast.keep = false, h.town = d.town, h.sale = true;
    h.shoes = h.harness = 0;  // whoever buys it sees to that
    if (there) own(sim, h, a);
    place(sim, h);
    ++tally.bred;
  }
}

void Stables::handOver(Sim& sim, const Order& o) {
  Horse* h = get(o.horse);
  if (!h) return;  // died on the way
  Agent& a = sim.agents[(size_t)o.buyer];
  h->promised = false;
  if (a.person == o.buyerWas && needs(sim, a) && !a.horse) {
    own(sim, *h, a), place(sim, *h);
    if (const auto it = kept_.find(o.sellerWas); it != kept_.end() && it->second > h->harness) h->harness = it->second, kept_.erase(it);  // the dealer had one left
    if (h->shoes <= 0.f) shoe(sim, a, *h);
    if (h->harness <= 0.f) harness(sim, a, *h);
    refit(sim);
    ++tally.sold;
  } else {
    h->owner = -1, h->ownerWas = kNoPerson, h->sale = true;  // paid for, and nobody there: the night finds it a dealer
  }
}

void Stables::onOffer(const Sim& sim, std::vector<float>& shelves) const {
  if (sim.econ.horses < 0) return;
  for (const Horse& h : all)
    if (h.sale) shelves[(size_t)h.town * (size_t)sim.econ.count() + (size_t)sim.econ.horses] += 1.f;
}

// Whoever has none looks at what the dealers of the town have, then at what there is elsewhere.
void Stables::customers(Sim& sim) {
  const int32_t m = sim.minute();
  const size_t n = sim.agents.size(), start = n ? (size_t)(hash64((uint64_t)m) % n) : 0;
  for (size_t k = 0; k < n; ++k) {
    Agent& a = sim.agents[(start + k) % n];
    if (a.horse || !needs(sim, a) || a.spell || a.homeB < 0 || sim.feuds.prisoner(a)) continue;
    const bool walks = sim.freeToFetch(a, m);
    if (!walks && sim.hour() != kShut) continue;  // the others have it brought in the evening
    if (std::any_of(sim.orders.begin(), sim.orders.end(), [&](const Order& o) { return o.horse && o.buyer == (int)a.id; })) continue;
    Horse* best = nullptr;
    float bestV = 1e30f;
    for (Horse& h : all) {
      if (!h.sale || h.promised || h.arrives > m || h.at < 0) continue;
      const float way = h.town == a.settlement ? 0.f : 1.f + dist(sim.world.settlements[(size_t)h.town].center, sim.world.settlements[a.settlement].center) / 1000.f;
      if (const float v = worth(sim, h, h.town) + 15.f * way; v < bestV) bestV = v, best = &h;
    }
    if (!best) return;
    const float price = worth(sim, *best, best->town);
    if (!fund(sim, a, price)) continue;
    a.coin -= price, a.earned -= price;
    Order o;
    o.town = best->town, o.buyer = o.runner = (int)a.id, o.buyerWas = a.person, o.res = sim.econ.horses, o.qty = 1, o.coin = price, o.placed = m;
    o.seller = best->owner, o.sellerWas = best->ownerWas, o.from = best->at, o.to = a.homeB, o.horse = best->beast.id;
    if (walks && best->town == a.settlement) {
      best->promised = true, a.fetching = true;
      sim.orders.push_back(o);
      continue;
    }
    if (best->town != a.settlement) best->arrives = m + (int32_t)(dist(sim.world.settlements[(size_t)best->town].center, sim.world.settlements[a.settlement].center) / kPace);
    sim.pickUp(o);  // the dealer is paid, and rides it over
    handOver(sim, o);
  }
}

// Dealers who are running short buy from a breeder: from the nearest herd that has one to sell.
void Stables::restock(Sim& sim) {
  const int32_t m = sim.minute();
  const int day = sim.day();
  int waiting = 0, dealers = 0;
  for (const Agent& a : sim.agents) waiting += needs(sim, a) && !a.horse, dealers += a.alive && deals(sim, a);
  if (!dealers) return;
  const int wanted = std::min(kMostKept, kKeeps + (waiting + dealers - 1) / dealers);
  for (Agent& a : sim.agents) {
    if (!a.alive || !deals(sim, a) || a.storeB < 0 || !sim.freeToFetch(a, m)) continue;
    const int has = (int)std::count_if(all.begin(), all.end(), [&](const Horse& h) { return h.sale && !h.promised && theirs(h, a); });
    if (has >= wanted) continue;
    const Building& shop = sim.world.buildings[(size_t)a.storeB];
    Herd* from = nullptr;
    float bestD = 1e30f;
    for (Herd& h : sim.livestock.herds) {
      if (h.kind != SK_horses || h.farm < 0 || h.keeper < 0 || h.due < 1.f) continue;
      const Agent& k = sim.agents[(size_t)h.keeper];
      if (sim.grudges.bears(k.person, a.person)) continue;
      const float d = dist(center(shop), center(sim.world.buildings[(size_t)h.farm])) + (h.town == a.settlement ? 0.f : 1e5f);
      if (d < bestD) bestD = d, from = &h;
    }
    if (!from) continue;
    Drive d;
    d.town = a.settlement, d.driver = (int)a.id, d.kind = SK_horses, d.keeper = from->keeper, d.keeperWas = from->keeperWas, d.from = from->farm, d.to = a.storeB, d.placed = m;
    for (size_t i = 0; i < from->beasts.size() && (int)d.beasts.size() < wanted - has && from->due >= 1.f;) {
      const Beast b = from->beasts[i];
      Horse h;
      h.beast = b;
      const float price = worth(sim, h, a.settlement) * kBulk;
      if (b.keep || !sim.livestock.grown(b, day) || !fund(sim, a, price)) {
        ++i;
        continue;
      }
      a.coin -= price, a.earned -= price, d.coin += price;
      d.beasts.push_back(b), from->due -= 1.f;
      from->beasts.erase(from->beasts.begin() + (std::ptrdiff_t)i);
    }
    if (d.beasts.empty()) continue;
    d.shares.push_back({(int)a.id, a.person, (float)d.beasts.size()});
    sim.world.settlements[(size_t)from->town].supplyToday[(size_t)sim.econ.horses] += (float)d.beasts.size();
    if (from->town == a.settlement) {
      a.fetching = true;
      sim.livestock.drives.push_back(std::move(d));
      continue;
    }
    Agent& k = sim.agents[(size_t)d.keeper];  // from another town the breeder sends them
    k.coin += d.coin, k.earned += d.coin;
    sim.sales.sold(sim, (int)k.id, d.from, sim.econ.horses, (float)d.beasts.size(), d.coin, Sales::Someone, a.person);
    bought(sim, d);
    for (size_t i = all.size() - d.beasts.size(); i < all.size(); ++i)
      all[i].arrives = m + (int32_t)(dist(sim.world.settlements[(size_t)from->town].center, sim.world.settlements[a.settlement].center) / kPace);
  }
}

void Stables::minute(Sim& sim) {
  if (sim.econ.horses < 0) return;
  bool came = false;
  for (Horse& h : all)
    if (h.arrives && h.arrives <= sim.minute()) h.arrives = 0, came = true;
  if (came) refit(sim);
  if (sim.minute() % 60 || sim.hour() < kOpen || sim.hour() > kShut) return;
  customers(sim);
  restock(sim);
}

// At the farrier's of the town, or at one they pass on the road.
bool Stables::shoe(Sim& sim, Agent& a, Horse& h) {
  const size_t r = (size_t)sim.econ.farriery, n = sim.world.settlements.size();
  for (size_t k = 0; k < n; ++k) {
    const size_t t = k == 0 ? a.settlement : (k <= a.settlement ? k - 1 : k);
    Settlement& s = sim.world.settlements[t];
    if (s.marketStock[r] < 1.f) continue;
    const float price = sim.priceOf((int)t, (int)r);
    if (a.coin < price + 1.f) return false;
    a.coin -= price, a.earned -= sim.salaried(sim.jobs.occ(a.occ)) ? 0.f : price;
    s.marketStock[r] -= 1.f, s.marketCoin += price, sim.serviceCoin_[t * (size_t)sim.econ.count() + r] += price;
    s.demandToday[r] += 1.f;
    sim.daySold_ += price, tally.shoeing += price;
    h.shoes = 1.f;
    return true;
  }
  return false;
}

float Stables::keptHarness(PersonId who) const {
  const auto it = kept_.find(who);
  return it == kept_.end() ? 0.f : it->second;
}

bool Stables::harness(Sim& sim, Agent& a, Horse& h) {
  if (const auto it = kept_.find(a.person); it != kept_.end()) {
    const bool better = it->second > h.harness;
    if (better) h.harness = it->second;
    kept_.erase(it);
    if (better) return true;
  }
  const size_t r = (size_t)sim.econ.saddlery;
  Settlement& s = sim.world.settlements[(size_t)h.town];
  const float price = sim.priceOf(h.town, (int)r);
  if (s.marketStock[r] < 1.f || !(a.coin >= price + 5.f || fund(sim, a, price)) || a.coin < price) return false;
  a.coin -= price, a.earned -= sim.salaried(sim.jobs.occ(a.occ)) ? 0.f : price;
  s.marketCoin += price, sim.daySold_ += price;
  s.marketStock[r] -= 1.f, s.demandToday[r] += 1.f;
  h.harness = 1.f;
  return true;
}

void Stables::night(Sim& sim) {
  const Economy& e = sim.econ;
  if (e.horses < 0) return;
  const int day = sim.day();
  const size_t R = (size_t)e.count();
  yards_.assign(sim.world.settlements.size(), {});
  for (const Building& b : sim.world.buildings)
    if (b.structureId == "carters_workshop" || b.structureId == "carters_workshop_great") yards_[(size_t)b.settlement].push_back(b.id);
  // ---- old age, and hunger
  all.erase(std::remove_if(all.begin(), all.end(), [&](const Horse& h) {
    const int age = day - h.beast.born;
    const bool dies = !h.promised && roll(h.beast.id, day, 6) < (age > kOld ? 0.008f : 0.0001f) + (h.care < 0.2f ? 0.02f : 0.f);
    if (!dies) return false;
    ++tally.died;
    if (h.owner >= 0 && theirs(h, sim.agents[(size_t)h.owner]) && sim.agents[(size_t)h.owner].alive && e.hides >= 0) {  // the knacker pays for the hide
      Agent& a = sim.agents[(size_t)h.owner];
      Settlement& s = sim.world.settlements[a.settlement];
      const float q = Livestock::skinOf(e, SK_horses, true).qty;
      const double coin = std::min((double)q * sim.priceOf(a.settlement, e.hides) * 0.88, std::max(0.0, s.marketCoin));
      s.marketStock[(size_t)e.hides] += q, s.supplyToday[(size_t)e.hides] += q;
      s.marketCoin -= coin, a.coin += (float)coin, a.earned += (float)coin;
      if (h.harness > 0.f) kept_[a.person] = std::max(keptHarness(a.person), h.harness);  // for the next one
    }
    if (h.owner >= 0 && theirs(h, sim.agents[(size_t)h.owner])) sim.agents[(size_t)h.owner].horse = 0;
    return true;
  }), all.end());
  // ---- owners who died, or took up something else; and those who cannot feed it
  for (Horse& h : all) {
    if (h.promised) continue;
    Agent* a = h.owner >= 0 ? &sim.agents[(size_t)h.owner] : nullptr;
    const bool still = a && a->alive && theirs(h, *a);
    if (h.sale ? !still || !deals(sim, *a) : !still || !needs(sim, *a)) toDealer(sim, h, still ? a : nullptr);
    else if (!h.sale && h.unfed >= kStarved) toDealer(sim, h, a);
  }
  for (size_t i = 0; i < all.size();) {
    const Horse& h = all[i];
    const auto same = [&](const Horse& o) { return o.sale && !o.promised && o.owner == h.owner; };
    const bool spare = h.sale && !h.promised && h.arrives <= sim.minute() && (h.owner < 0 || h.unfed >= kUnsold || std::count_if(all.begin(), all.end(), same) > kMostKept);
    if (spare && toGrass(sim, h)) all.erase(all.begin() + (std::ptrdiff_t)i);
    else ++i;
  }
  // ---- their keep, shoes and harness; nobody is always the first the groom sees to
  tally.unshod = tally.unfed = tally.lacking = 0;
  const size_t n = all.size(), start = n ? (size_t)(hash64((uint64_t)day * 31u + 5u) % n) : 0;
  for (size_t k = 0; k < n; ++k) {
    Horse& h = all[(start + k) % n];
    Agent* a = h.owner >= 0 ? &sim.agents[(size_t)h.owner] : nullptr;
    if (a) h.town = a->settlement;
    Settlement& s = sim.world.settlements[(size_t)h.town];
    const size_t base = (size_t)h.town * R;
    const bool own = a && !sim.salaried(sim.jobs.occ(a->occ));
    auto pays = [&](float coin) {
      if (!a) {
        if (s.treasury < coin) return false;
        s.treasury -= coin;
      } else {
        if (a->coin < coin && (!sim.jobs.at(a->job).closed || !fund(sim, *a, coin))) return false;
        a->coin -= coin, a->earned -= own ? coin : 0.f;
      }
      s.marketCoin += coin, sim.daySold_ += coin;
      return true;
    };
    bool fed = false;
    h.groomed = false;
    if (e.livery >= 0) {
      const float price = sim.priceOf(h.town, e.livery);
      s.demandToday[(size_t)e.livery] += 1.f;
      if (s.marketStock[(size_t)e.livery] >= 1.f && pays(price)) {
        s.marketStock[(size_t)e.livery] -= 1.f, sim.serviceCoin_[base + (size_t)e.livery] += price;
        h.groomed = fed = true, tally.livery += price;
      }
    }
    if (!fed && e.hay >= 0) {
      const float price = kHay * sim.priceOf(h.town, e.hay);
      s.demandToday[(size_t)e.hay] += kHay;
      if (s.marketStock[(size_t)e.hay] >= kHay && pays(price)) s.marketStock[(size_t)e.hay] -= kHay, fed = true, tally.hay += price;
    }
    h.unfed = fed ? 0 : h.unfed + 1;
    tally.unfed += !fed;
    h.care += ((fed ? (h.groomed ? 1.f : 0.85f) : 0.f) - h.care) * 0.1f;
    if (a && !h.sale) {
      h.shoes = std::max(0.f, h.shoes - 1.f / std::max(1.f, e.def(e.farriery).lifeDays));
      h.harness = std::max(0.f, h.harness - 1.f / std::max(1.f, e.def(e.saddlery).lifeDays));
      if (h.shoes <= 0.f && (sim.jobs.at(a->job).closed ? fund(sim, *a, 6.f) : true) && !shoe(sim, *a, h)) ++tally.unshod, s.demandToday[(size_t)e.farriery] += 1.f;
      if (h.harness <= (sim.jobs.at(a->job).closed ? kShabby : 0.f) && !harness(sim, *a, h)) s.demandToday[(size_t)e.saddlery] += 0.1f;
    }
    place(sim, h);
  }
  for (const Agent& a : sim.agents)
    if (needs(sim, a) && !a.horse) ++tally.lacking, sim.world.settlements[a.settlement].demandToday[(size_t)e.horses] += 0.1f;
  refit(sim);
}

int Stables::with(const Sim& sim, const Horse& h) const {
  if (h.promised) {
    for (const Order& o : sim.orders)
      if (o.horse == h.beast.id) return o.picked ? o.runner : -1;
    return -1;
  }
  if (h.sale || h.owner < 0 || h.arrives) return -1;
  const Agent& a = sim.agents[(size_t)h.owner];
  const bool abroad = a.alive && theirs(h, a) && a.workB < 0 && (a.workAt == AT_road || a.workAt == AT_street) && !a.hallDay && !sim.salaried(sim.jobs.occ(a.occ));
  const bool out = a.moving ? a.moveTo == LOC_work || (a.moveTo == LOC_home && sim.hour() >= 15) : a.loc == LOC_work;  // there and back
  return abroad && !a.fetching && out ? h.owner : -1;
}

// Side by side along the walls, with their heads to the house; more of them in a second row.
bool Stables::standsAt(const Sim& sim, const Horse& h, Vec2* p, float* yaw) const {
  if (h.at < 0 || h.arrives > sim.minute() || with(sim, h) >= 0) return false;
  const Building& b = sim.world.buildings[(size_t)h.at];
  int left = h.slot;
  for (const float row : {1.7f, 4.9f})
    for (const Vec2 side : {Vec2{1, 0}, Vec2{-1, 0}, Vec2{0, -1}}) {
      const float along = side.x != 0 ? b.d : b.w, off = (side.x != 0 ? b.w : b.d) * 0.5f + row;
      const int room = std::max(1, (int)((along - 1.f) / 1.7f));
      for (int k = 0; k < room; ++k) {
        const float t = ((float)k - 0.5f * (float)(room - 1)) * 1.7f;
        const Vec2 l = side.x != 0 ? Vec2{side.x * off, t} : Vec2{t, side.y * off};
        const Vec2 at = b.toWorld(l.x, l.y);
        if (sim.world.isWaterCell(sim.world.toCell(at.x), sim.world.toCell(at.y)) || sim.world.blocked(at.x, at.y, 0.5f) || sim.world.insideOf(at.x, at.y) >= 0 || left-- > 0) continue;
        const Vec2 wall = b.toWorld(l.x - side.x, l.y - side.y);
        *p = at;
        if (yaw) *yaw = std::atan2(wall.y - at.y, wall.x - at.x);
        return true;
      }
    }
  return false;
}

std::string Stables::title(const Sim& sim, const Horse& h) const {
  const int years = std::max(1, (sim.day() - h.beast.born) / Sim::kDaysPerYear);
  std::string s = h.beast.male ? "A gelding" : "A mare";
  s += years == 1 ? ", a year old" : ", " + std::to_string(years) + " years old";
  if (h.sale) return s + util::fmt(", for sale for %.0f coins", worth(sim, h, h.town));
  if (h.owner >= 0) s += ", belongs to " + sim.agents[(size_t)h.owner].name;
  if (h.care < 0.4f) s += ", thin";
  else if (h.shoes <= 0.f) s += ", needs shoes";
  return s;
}
