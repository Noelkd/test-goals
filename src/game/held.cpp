#include "game/held.h"

#include <string>

#include "game/figure.h"
#include "game/wares.h"
#include "sim/crowd.h"
#include "sim/sim.h"

namespace {
struct Model { const char *res, *mug, *tray; };
const Model kModels[] = {{"ale", "mug of ale", "tray of ale"}, {"beer", "mug of beer", "tray of beer"}, {"wine", "cup of wine", "tray of wine"}};

int modelOf(const Sim& sim, int res, bool tray) {
  const std::string& id = sim.econ.def(res).id;
  for (const Model& k : kModels)
    if (id == k.res) return FigureRenderer::toolIndex(tray ? k.tray : k.mug);
  return FigureRenderer::toolIndex(tray ? "tray of ale" : "mug of ale");
}

// Before the chest: the ware itself, several of it, or the sack or barrel it comes in.
void carry(Held& h, const Sim& sim, int res, float qty) {
  const Load load = loadOf(sim.econ.def(res).id);
  h.res = res, h.carry = 3;
  h.model = load == Load::Sack ? FigureRenderer::toolIndex("sacks") : (load == Load::Barrel && qty > 1.5f ? FigureRenderer::toolIndex("barrels") : FigureRenderer::wareIndex(res, qty > 1.5f));
}
}  // namespace

Held heldBy(const Sim& sim, const Agent& a, const Body& body) {
  Held h;
  if (a.fetching) {  // with the goods before the chest on the way back, and empty hands before that
    h.busy = true;
    if (const Foraging::Trip* t = sim.foraging.of(a)) {  // a basket, set down while they pick
      if (!t->until || !body.arrived || body.walking) h.model = FigureRenderer::toolIndex("baskets"), h.carry = 2;
      return h;
    }
    if (sim.dairy.milkingOf(body.agent) || sim.dairy.roundOf(body.agent)) {  // the pail stands under the cow while she milks
      if (!sim.dairy.milkingNow(body.agent) || body.walking) h.model = FigureRenderer::toolIndex("pail"), h.carry = 2;
      return h;
    }
    if (const Expeditions::Member* m = sim.expeditions.memberOf(a)) {
      if (body.climbing()) h.model = FigureRenderer::toolIndex("climbing hooks");
      else if (body.arrived && !body.walking && (m->deed == Expeditions::Digs || (m->deed == Expeditions::Searches && Outfitters::carries(a, Outfitters::gearOf(sim, "spade"))))) h.model = FigureRenderer::toolIndex("spade");
      else if (body.arrived && !body.walking && m->deed == Expeditions::Pitches) h.model = FigureRenderer::toolIndex("tools");
      return h;
    }
    if (const Goldfields::Member* m = sim.gold.memberOf(a); m && !sim.gold.fighting(a)) {
      static const int spade = FigureRenderer::toolIndex("spade"), pick = FigureRenderer::toolIndex("pick"), tools = FigureRenderer::toolIndex("tools"), sacks = FigureRenderer::toolIndex("sacks"), weapons = FigureRenderer::toolIndex("weapons");
      const Goldfields::Company& c = *sim.gold.of(a);
      const bool at = body.arrived && !body.walking;
      if (c.stage == Goldfields::Company::Meeting) {
        if (m->deed == Goldfields::Brings) h.model = sacks, h.carry = 3;
      } else if (at && m->deed == Goldfields::Searches) {
        h.model = m == &c.who[0] ? pick : spade;
      } else if (at && m->deed == Goldfields::Mines) {
        h.model = pick;
      } else if (at && m->deed == Goldfields::Pitches) {
        h.model = tools;
      } else if (m->role == Goldfields::Guard && (body.walking || m->deed == Goldfields::Watches)) {
        h.model = weapons, h.carry = 1;
      } else if (m->role == Goldfields::Miner && body.walking && m->deed == Goldfields::Walks) {
        h.model = pick, h.carry = 1;
      }
      return h;
    }
    if (const Goldfields::Minting* k = sim.gold.mintingOf(a)) {
      if (k->step == Goldfields::Minting::Bringing || (k->bars > 0 && k->step == Goldfields::Minting::ToMint)) h.model = FigureRenderer::toolIndex("sacks"), h.carry = 3;
      else if (body.arrived && !body.walking && k->step >= Goldfields::Minting::Smelting) h.model = FigureRenderer::toolIndex("tools");
      return h;
    }
    if (sim.rustlers.fighting(a) || sim.gold.raidOf(a) || sim.gold.fighting(a)) {
      h.model = FigureRenderer::toolIndex("weapons"), h.carry = 1;
      return h;
    }
    const Order* o = sim.orderFetchedBy(a);
    const Debts::Round* r = o ? nullptr : sim.debts.roundOf(body.agent);  // or with somebody's belongings
    if (r ? r->goods.empty() : !o || !o->picked) return a.bought >= 0 && body.building < 0 ? (carry(h, sim, a.bought, 1.f), h) : h;
    if (o) return carry(h, sim, o->res, o->qty), h;
    if (r->goods.size() > 1) return h.model = FigureRenderer::toolIndex("sacks"), h.carry = 3, h;  // all of it in one
    carry(h, sim, r->goods[0].res, r->goods[0].qty);
  } else if (a.drink >= 0 && a.nips && a.tray == 0 && !body.lying) {  // their own flask, wherever they are
    static const int flask = FigureRenderer::toolIndex("flask");
    h.busy = h.sips = true;
    h.res = a.drink, h.model = flask, h.carry = 1;
  } else if (a.tray > 0 && a.trayOf >= 0) {
    h.busy = true;
    h.res = a.trayOf, h.model = modelOf(sim, a.trayOf, true), h.carry = 4;
  } else if (a.tavern >= 0 && a.loc == LOC_work) {
    h.busy = true;  // the barrels stay where they are
  } else if (a.loc == LOC_tavern && body.building >= 0 && body.building == a.locBuilding) {
    h.busy = true;  // nets and hoes are left at the door
    if (a.drink < 0) return h;
    h.sips = true;
    h.res = a.drink, h.model = modelOf(sim, a.drink, false), h.carry = 1;
  } else if (body.building < 0 && sim.tables.carries(a)) {
    static const int table = FigureRenderer::toolIndex("folded table");
    h.busy = true;
    h.model = table, h.carry = 2;
  } else if (a.bought >= 0 && body.building < 0 && a.loc != LOC_work) {
    h.busy = true;  // home from the market with it
    carry(h, sim, a.bought, 1.f);
  }
  return h;
}
