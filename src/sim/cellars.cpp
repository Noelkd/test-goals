#include "sim/cellars.h"

#include <algorithm>

#include "sim/sim.h"

namespace {
constexpr int kYear = Sim::kDaysPerYear;
bool in(uint16_t months, int dayOfYear) { return months >> (dayOfYear / 10) & 1; }
int daysOf(uint16_t months) {
  int n = 0;
  for (int m = 0; m < 12; ++m) n += 10 * (months >> m & 1);
  return n;
}
// 0 while it is being brought in
int daysToHarvest(uint16_t months, int dayOfYear) {
  for (int d = 0; d < kYear; ++d)
    if (in(months, (dayOfYear + d) % kYear)) return d;
  return kYear;
}
float rot(const CellarRules& r, const ResourceDef& d) { return d.keeps > 0 ? r.rots / d.keeps : 0.f; }
// What leaves the cellar in a day. Over the harvest as much as on average over the year, and then an equal part every day.
float comesOut(float laid, float aDay, uint16_t months, int dayOfYear) {
  const int left = daysToHarvest(months, dayOfYear);
  return std::min(laid, left == 0 ? aDay : laid / (float)left);
}
const Cellars::Store kNone;
}  // namespace

const Cellars::Store& Cellars::of(const Sim& sim, int town, int occ, size_t ware) const {
  const size_t at = (size_t)town * (size_t)sim.jobs.occCount() + (size_t)occ;
  return at < stores_.size() && ware < stores_[at].size() ? stores_[at][ware] : kNone;
}

// Two years of it, as if everybody did an average day's work, beginning with an empty cellar before a harvest.
float Cellars::usual(const Sim& sim, const Occupation& oc, size_t ware, int dayOfYear) const {
  const Occupation::Kept& k = oc.keeps[ware];
  int first = 0;
  while (first < kYear && !(in(k.picked, first) && !in(k.picked, (first + kYear - 1) % kYear))) ++first;
  float brings[12] = {};
  for (int m = 0; m < 12; ++m) {
    float all = 0, sum = 0;
    for (auto& t : oc.tasks) {
      if (!(t.months >> m & 1)) continue;
      all += (float)t.often;
      for (auto& i : t.laysUp)
        if (i.res == k.res) sum += (float)t.often * i.qty;
    }
    if (all > 0) brings[m] = sum / all * rules.pace;
  }
  float laid = 0;
  for (int d = first; d < first + 2 * kYear; ++d) {
    if (d >= first + kYear && d % kYear == dayOfYear) break;
    laid = (laid + brings[d % kYear / 10]) * (1.f - rot(rules, sim.econ.def(k.res)));
    laid -= comesOut(laid, k.aDay * rules.pace, k.picked, d % kYear);
  }
  return laid;
}

void Cellars::settle(Sim& sim) {
  const size_t O = (size_t)sim.jobs.occCount();
  stores_.assign(sim.world.settlements.size() * O, {});
  tally.assign((size_t)sim.econ.count(), {});
  const int doy = sim.dayOfYear();
  for (size_t o = 0; o < O; ++o) {
    const Occupation& oc = sim.jobs.occ((int)o);
    for (size_t k = 0; k < oc.keeps.size(); ++k) {
      const Occupation::Kept& w = oc.keeps[k];
      const float laid = usual(sim, oc, k, doy);
      float sown = 1, seed = 0;
      if (w.seed > 0) {  // sown in spring, which is when the year begins; what is kept back of the harvest is for the next
        int past = 0, harvest = 0;
        for (int d = 0; d < doy; ++d) past += in(w.sown, d), harvest += in(w.picked, d);
        const float done = (float)past / (float)daysOf(w.sown);
        if (in(w.sown, doy)) sown = done;
        seed = done < 1.f ? w.seed * (1.f - done) : harvest >= 10 ? w.seed : 0.f;
      }
      for (size_t t = 0; t < sim.world.settlements.size(); ++t) {
        int hands = 0;
        for (const Agent& a : sim.agents) hands += a.alive && a.settlement == t && a.occ == o;
        stores_[t * O + o].resize(oc.keeps.size());
        stores_[t * O + o][k] = {laid * (float)hands, seed * (float)hands, sown};
      }
    }
  }
  for (Agent& a : sim.agents) a.picked.clear();
}

float Cellars::comesUp(const Sim& sim, const Agent& a, size_t ware) const { return std::clamp(of(sim, a.settlement, a.occ, ware).sown, 0.f, 1.f); }

void Cellars::night(Sim& sim) {
  const size_t O = (size_t)sim.jobs.occCount();
  if (stores_.size() != sim.world.settlements.size() * O || tally.size() != (size_t)sim.econ.count()) settle(sim);
  const int doy = (sim.dayOfYear() + kYear - 1) % kYear;  // the day that is over
  std::vector<std::vector<Agent*>> growers(stores_.size());
  for (Agent& a : sim.agents)
    if (a.alive && !sim.jobs.occ(a.occ).keeps.empty()) growers[a.settlement * O + a.occ].push_back(&a);
    else a.picked.clear();
  for (size_t at = 0; at < stores_.size(); ++at) {
    const Occupation& oc = sim.jobs.occ((int)(at % O));
    if (oc.keeps.empty()) continue;
    stores_[at].resize(oc.keeps.size());
    Settlement& town = sim.world.settlements[at / O];
    std::vector<Agent*>& who = growers[at];
    const float n = (float)who.size();
    for (size_t k = 0; k < oc.keeps.size(); ++k) {
      const Occupation::Kept& w = oc.keeps[k];
      const ResourceDef& rd = sim.econ.def(w.res);
      Store& st = stores_[at][k];
      Tally& t = tally[(size_t)w.res];
      const float lost = st.laid * rot(rules, rd);
      st.laid -= lost, t.rotted += lost;
      if (who.empty()) {  // nobody is left who grows it: the neighbours clear the cellar
        town.marketStock[(size_t)w.res] += st.laid + st.seed;
        st = {0, 0, 1};
        continue;
      }
      float picked = 0;
      for (Agent* a : who) picked += Sim::heldIn(a->picked, w.res);
      picked = std::min(picked, std::max(0.f, rules.full * w.aDay * (float)kYear * n - st.laid));
      t.picked += picked;
      const float kept = std::clamp(w.seed * n - st.seed, 0.f, picked * rules.seedShare);
      st.seed += kept, st.laid += picked - kept;
      if (w.seed > 0 && in(w.sown, doy)) {
        if (!in(w.sown, (doy + kYear - 1) % kYear)) st.sown = 0;
        const float wanted = w.seed * n / (float)daysOf(w.sown);
        float got = std::min(wanted, st.seed);
        st.seed -= got;
        if (const float more = std::min(wanted - got, st.laid); more > 0) st.laid -= more, got += more;
        if (got < wanted) {  // whoever has most coin pays for it
          Agent& buyer = **std::max_element(who.begin(), who.end(), [](const Agent* x, const Agent* y) { return x->coin != y->coin ? x->coin < y->coin : x->id > y->id; });
          const float price = sim.priceOf(town.id, w.res), q = std::min({wanted - got, town.marketStock[(size_t)w.res], std::max(0.f, buyer.coin - 5.f) / price});
          town.demandToday[(size_t)w.res] += wanted - got;
          if (q > 0) town.marketStock[(size_t)w.res] -= q, town.marketCoin += q * price, buyer.coin -= q * price, got += q, t.bought += q;
        }
        st.sown += got / (w.seed * n), t.sown += got;
      }
      float out = comesOut(st.laid, w.aDay * rules.pace * n, w.picked, doy), has = 0;
      for (const Agent* a : who) has += Sim::stored(*a, w.res);
      out = std::min(out, std::max(0.f, rules.unsold * w.aDay * n - has));
      if (out <= 0) continue;
      st.laid -= out, t.sold += out;
      for (Agent* a : who) Sim::stow(*a, w.res, out / n);
      town.supplyToday[(size_t)w.res] += out;
      sim.dayFoodProd_ += (double)out * rd.foodValue();
    }
    for (Agent* a : who) a->picked.clear();
  }
}

std::vector<Ware> Cellars::at(const Sim& sim, int building) const {
  std::vector<Ware> all;
  if (building < 0) return all;
  for (const Agent& a : sim.agents) {
    if (!a.alive || a.storeB != building) continue;
    const Occupation& oc = sim.jobs.occ(a.occ);
    for (size_t k = 0; k < oc.keeps.size(); ++k) {
      const float part = of(sim, a.settlement, a.occ, k).laid / (float)std::max(1, sim.world.settlements[a.settlement].occCounts[a.occ]);
      const auto it = std::find_if(all.begin(), all.end(), [&](const Ware& w) { return w.res == oc.keeps[k].res; });
      if (it == all.end()) all.push_back({oc.keeps[k].res, part});
      else it->qty += part;
    }
  }
  std::sort(all.begin(), all.end(), [](const Ware& x, const Ware& y) { return x.qty != y.qty ? x.qty > y.qty : x.res < y.res; });
  return all;
}

double Cellars::inStore(const Sim& sim, int res) const {
  double sum = 0;
  for (size_t at = 0; at < stores_.size(); ++at) {
    const Occupation& oc = sim.jobs.occ((int)(at % (size_t)sim.jobs.occCount()));
    for (size_t k = 0; k < oc.keeps.size() && k < stores_[at].size(); ++k)
      if (oc.keeps[k].res == res) sum += stores_[at][k].laid;
  }
  return sum;
}
