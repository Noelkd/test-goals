#include "game/held.h"

#include <string>

#include "game/figure.h"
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
    if (sim.rustlers.fighting(a)) {
      h.model = FigureRenderer::toolIndex("weapons"), h.carry = 1;
      return h;
    }
    const Order* o = sim.orderFetchedBy(a);
    const Debts::Round* r = o ? nullptr : sim.debts.roundOf(body.agent);  // or with somebody's belongings
    if (r ? r->goods.empty() : !o || !o->picked) return h;
    if (o) h.res = o->res;
    h.model = FigureRenderer::toolIndex("sacks"), h.carry = 3;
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
  }
  return h;
}
