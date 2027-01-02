#include "sim/belongings.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>

#include "core/rng.h"
#include "core/util.h"
#include "sim/sim.h"
#include "world/roomlamps.h"

namespace belongings {
namespace {

// Whatever is not named here lies on a shelf.
const std::unordered_map<std::string, Kept>& places() {
  static const std::unordered_map<std::string, Kept> k = [] {
    std::unordered_map<std::string, Kept> m;
    auto put = [&](Kept at, std::initializer_list<const char*> ids) { for (const char* id : ids) m[id] = at; };
    put(Kept::Table, {"grain", "vegetables", "fish", "meat", "bread", "pies", "cheese", "butter", "fruit", "wild_greens", "berries", "nuts", "wafers", "poultry", "stockfish", "honey", "ale", "beer", "wine", "milk", "food_pack"});
    put(Kept::Chest, {"garments", "old_clothes", "hats", "veils", "hose", "gloves", "shoes", "pattens", "belts", "purses", "embroidery", "linen", "furs", "jewellery", "beads", "pins",
                      "buckles", "laces", "needles", "fish_hooks", "locks", "trinkets", "maps", "books", "armour", "weapons", "contraband", "climbing_hooks", "tinderbox"});
    put(Kept::Wall, {"paintings", "tapestry", "clocks", "bows", "instruments"});
    put(Kept::Floor, {"baskets", "barrels", "rope", "tools", "sacks", "wood", "coal", "bark", "bran", "draff", "slag", "whey", "hops", "straw", "tar", "soot", "fish_oil", "scrap_iron", "scrap_copper", "ash", "mussels", "iron_ore", "copper_ore", "tin_ore", "lead_ore", "silver_ore", "planks", "saddlery", "hardware", "arrows", "tents", "spade", "camp_roll"});
    put(Kept::Hearth, {"cauldron"});
    put(Kept::Bed, {"bedding"});
    put(Kept::Nowhere, {"furniture", "chests", "carts", "boats", "horses", "ploughs", "hay", "livestock", "loom", "presses"});
    return m;
  }();
  return k;
}

// Some of what is in a larder is bread, and lies there to be seen: one loaf as long as there is enough for a day, two when it is well filled.
constexpr int kLoaves = 2;
float loavesFrom(const Sim& sim, int bread, int unit) { return sim.econ.def(bread).nutrition * (1.f + 1.5f * (float)unit); }

struct Cell {
  int furniture = -1, floor = 0;
  float u = 0, y = 0, v = 0;
  float clear = 0.4f;  // room above it, for more on top
  float turn = 0;
};
using Cells = std::vector<Cell>;

// Places in rows on a level piece of furniture, the front row first.
void spread(Cells& out, const Building& b, int i, float y, float clear, float gap, float edge, int most = 1000) {
  const Furniture& f = b.furniture[(size_t)i];
  const Room& r = b.rooms[f.room];
  const bool alongU = f.w > f.d;
  const float len = (alongU ? f.w : f.d) - 2.f * edge, dep = (alongU ? f.d : f.w) - 2.f * edge;
  const int cols = std::max(1, (int)(len / gap)), rows = std::max(1, (int)(dep / gap + 0.15f));
  // the front is the side away from the nearer wall
  const float front = alongU ? (f.v < (r.v0 + r.v1) * 0.5f ? 1.f : -1.f) : (f.u < (r.u0 + r.u1) * 0.5f ? 1.f : -1.f);
  const float turn = alongU ? (front > 0 ? 0.f : 3.14159265f) : (front > 0 ? 1.5707963f : -1.5707963f);
  for (int q = 0; q < rows && most > 0; ++q)
    for (int c = 0; c < cols && most > 0; ++c, --most) {
      const float s = len * (((float)c + 0.5f) / (float)cols - 0.5f), t = front * dep * (0.5f - ((float)q + 0.5f) / (float)rows);
      out.push_back({i, r.floor, f.u + (alongU ? s : t), y, f.v + (alongU ? t : s), clear, turn});
    }
}

struct Room4 {  // the places of a building, by kind of furniture
  Cells table, shelf, under, wall, hearth, bench;
  Cells spare;  // on the tables, for what the shelves do not hold
  std::vector<Cells> chests;
  int beds = 0;
};

// A picture hangs on the wall behind something low, if no window is painted there.
void hang(Cells& out, const Building& b, int i, float y) {
  const Furniture& f = b.furniture[(size_t)i];
  const Room& r = b.rooms[f.room];
  const float gap[4] = {f.v - f.d * 0.5f - r.v0, r.v1 - f.v - f.d * 0.5f, f.u - f.w * 0.5f - r.u0, r.u1 - f.u - f.w * 0.5f};
  const int side = (int)(std::min_element(gap, gap + 4) - gap);
  if (gap[side] > 0.12f) return;
  Cell c{i, r.floor, f.u, y, f.v, 0.f, 0.f};
  constexpr float kOff = 0.035f;
  if (side == 0) c.v = r.v0 + kOff, c.turn = 0.f;
  if (side == 1) c.v = r.v1 - kOff, c.turn = 3.14159265f;
  if (side == 2) c.u = r.u0 + kOff, c.turn = 1.5707963f;
  if (side == 3) c.u = r.u1 - kOff, c.turn = -1.5707963f;
  const float reach = 1.15f;
  if (side < 2 && std::fabs(c.v) > b.d * 0.5f - 0.6f && (r.floor > 0 || side == 1) && std::fabs(std::fabs(c.u) - b.w * 0.26f) < reach) return;
  for (const Cell& o : out)
    if (o.floor == c.floor && std::hypot(o.u - c.u, o.v - c.v) < 0.8f) return;
  out.push_back(c);
}

Room4 placesIn(const Building& b) {
  Room4 p;
  const bool home = b.kind == BK_home || b.kind == BK_farmhouse;
  Cells tops;  // of the shelves
  for (int i = 0; i < (int)b.furniture.size(); ++i) {
    const Furniture& f = b.furniture[(size_t)i];
    if (f.room >= b.rooms.size()) continue;
    const uint8_t room = b.rooms[f.room].type;
    switch (f.type) {
      case FU_shelf:
        for (int s : {2, 1, 0}) spread(p.shelf, b, i, 0.16f + 0.5f * (float)s, 0.44f, 0.155f, 0.02f);
        spread(tops, b, i, 1.66f, 0.42f, 0.36f, 0.f);
        break;
      case FU_table:
        if (!home && room != RM_kitchen) break;  // laid for guests, or for the council
        {
          Cells top;
          spread(top, b, i, 0.79f, 0.3f, 0.21f, 0.06f);
          for (size_t c = 0; c < top.size(); ++c) (c % 2 ? p.spare : p.table).push_back(top[c]);
        }
        spread(p.under, b, i, 0.f, 0.6f, 0.38f, 0.1f);
        break;
      case FU_chest: if (standsOpen(b, f)) p.chests.emplace_back(), spread(p.chests.back(), b, i, 0.30f, 0.32f, 0.19f, 0.04f); hang(p.wall, b, i, 1.30f); break;
      case FU_bench: hang(p.wall, b, i, 1.25f); break;
      case FU_barrel: if (home) hang(p.wall, b, i, 1.45f); break;
      case FU_bed: ++p.beds; if (home) hang(p.wall, b, i, 1.25f); break;
      case FU_hearth: if (home) p.hearth.push_back({i, b.rooms[f.room].floor, f.u, 0.62f, f.v, 0.f, 0.f}); break;
      case FU_counter: spread(p.bench, b, i, 1.01f, 0.5f, 0.22f, 0.04f); break;
      case FU_workbench: if (!b.yard) spread(p.bench, b, i, 0.92f, 0.5f, 0.24f, 0.05f); break;
      default: break;
    }
  }
  p.under.insert(p.under.end(), tops.begin(), tops.end());
  // nothing lies where a candle stands
  for (const RoomLamp& l : lampsInside(b)) {
    if (!l.candle() || l.furniture < 0) continue;
    for (Cells* c : {&p.table, &p.spare, &p.bench}) {
      auto close = [&](const Cell& x) { return x.furniture == l.furniture && std::hypot(x.u - l.u, x.v - l.v) < 0.17f; };
      if (std::count_if(c->begin(), c->end(), close) < (std::ptrdiff_t)c->size()) std::erase_if(*c, close);
    }
  }
  return p;
}

// How much higher the next one stands on top of it.
float stepOf(const Sim& sim, const Thing& t) {
  if (t.at == Kept::Chest) return 0.05f;
  if (t.res < 0) return 0.03f;
  static const std::unordered_map<std::string, float> tall = {{"ale", 0.16f}, {"beer", 0.16f}, {"wine", 0.16f}, {"milk", 0.16f}, {"bottles", 0.17f}, {"lanterns", 0.17f}, {"cauldron", 0.21f},
                                                              {"barrels", 0.21f}, {"wood", 0.17f}, {"coal", 0.10f}, {"bark", 0.10f}, {"iron_ore", 0.10f}, {"copper_ore", 0.10f}, {"tin_ore", 0.10f}, {"lead_ore", 0.10f}, {"silver_ore", 0.10f}, {"ash", 0.10f}, {"tar", 0.21f}, {"saddlery", 0.17f}, {"baskets", 0.10f}, {"paintings", 0.03f}, {"tapestry", 0.02f}};
  const auto it = tall.find(sim.econ.def(t.res).family);
  return it == tall.end() ? 0.065f : it->second;
}

bool heavy(const Sim& sim, int res) {
  if (res < 0) return false;
  const std::string& id = sim.econ.def(res).family;
  return id == "wood" || id == "coal" || id == "bark" || id == "tar" || id == "ash" || id.ends_with("_ore") || id == "planks" || id == "barrels" || id == "cauldron" || id == "saddlery";
}

// Puts things into places. When there are more things than places, those of one kind are piled up, the most numerous
// first. A pile closes up when something is taken out of it. Only how many places are spoken for matters, and not
// what is there, so nothing else moves.
int lay(const Sim& sim, std::vector<Thing>& all, std::vector<int> which, const Cells& cells, size_t from = 0, bool heavyFirst = false) {
  if (which.empty()) return 0;
  if (cells.size() <= from) return (int)which.size();
  const size_t room = cells.size() - from;
  std::stable_sort(which.begin(), which.end(), [&](int x, int y) { return all[(size_t)x].res < all[(size_t)y].res; });
  if (heavyFirst) std::stable_partition(which.begin(), which.end(), [&](int i) { return heavy(sim, all[(size_t)i].res); });
  std::vector<std::vector<int>> piles;
  if (which.size() <= room) {
    for (int i : which) piles.push_back({i});
  } else {
    struct Sort { size_t first, count, piles; };
    std::vector<Sort> sorts;
    for (size_t k = 0; k < which.size(); ++k) {
      if (k == 0 || all[(size_t)which[k]].res != all[(size_t)which[k - 1]].res) sorts.push_back({k, 0, 0});
      ++sorts.back().count, ++sorts.back().piles;
    }
    for (size_t sum = which.size(); sum > room; --sum) {
      auto most = std::max_element(sorts.begin(), sorts.end(), [](const Sort& a, const Sort& b) { return a.piles < b.piles; });
      if (most->piles <= 1) break;
      --most->piles;
    }
    for (const Sort& s : sorts)
      for (size_t p = 0; p < s.piles; ++p) piles.emplace_back(which.begin() + (std::ptrdiff_t)(s.first + s.count * p / s.piles), which.begin() + (std::ptrdiff_t)(s.first + s.count * (p + 1) / s.piles));
    for (size_t p = room; p < piles.size(); ++p) piles[p % room].insert(piles[p % room].end(), piles[p].begin(), piles[p].end());  // more kinds than places
    piles.resize(std::min(piles.size(), room));
  }
  for (size_t p = 0; p < piles.size(); ++p) {
    const Cell& at = cells[from + p];
    float high = 0, y = at.y;
    for (int i : piles[p]) high += all[(size_t)i].there ? stepOf(sim, all[(size_t)i]) : 0.f;
    const float squeeze = high > at.clear ? at.clear / high : 1.f;
    float size = 1.f;
    for (int i : piles[p]) {
      Thing& t = all[(size_t)i];
      t.size = size;
      t.furniture = (int16_t)at.furniture, t.floor = (uint8_t)at.floor;
      t.u = at.u, t.v = at.v, t.y = y;
      t.turn = at.turn + (t.at == Kept::Wall ? 0.f : 0.5f * (hashFloat(t.owner, t.res, 9201u + (uint32_t)t.unit) - 0.5f));
      if (!t.there) continue;
      const float step = stepOf(sim, t);
      y += squeeze * step * size;
      if (step > 0.15f) size *= 0.76f;  // tall things
    }
  }
  return 0;
}

struct People { std::vector<int> live, keep; };  // agents who live there, and who keep their goods there

bool isThere(const Agent& a, size_t k, int res) {
  if (a.wear[k] == 0 || a.wear[k] == Agent::kNoUse) return false;
  return a.bought != res;  // still in their hands
}

void furnishHome(const Sim& sim, const Building& b, const People& who, const Room4& p, bool shared, Inside& in) {
  std::vector<Thing>& all = in.things;
  std::vector<int> table, shelf, under, wall, hearth;
  std::vector<std::vector<int>> chest(std::max<size_t>(1, p.chests.size()));
  const std::vector<int>& wants = sim.econ.wants();
  auto add = [&](const Thing& t, size_t nth) {
    const int i = (int)all.size();
    all.push_back(t);
    switch (t.at) {
      case Kept::Table: table.push_back(i); break;
      case Kept::Shelf: shelf.push_back(i); break;
      case Kept::Chest: chest[nth % chest.size()].push_back(i); break;
      case Kept::Wall: wall.push_back(i); break;
      case Kept::Floor: under.push_back(i); break;
      case Kept::Hearth: hearth.push_back(i); break;
      default: break;
    }
  };
  float larder = 0;
  for (size_t n = 0; n < who.live.size(); ++n) {
    const Agent& a = sim.agents[(size_t)who.live[n]];
    larder += a.larder;
    for (size_t k = 0; k < wants.size() && k < a.wear.size(); ++k) {
      if (a.wear[k] == Agent::kNoUse) continue;
      const Kept at = keptAt(sim, wants[k]);
      if (at == Kept::Nowhere) continue;
      if (at == Kept::Bed) {
        if (p.beds && a.homeSlot < 2 * p.beds && isThere(a, k, sim.ownKind(a, k))) in.covers[(size_t)(a.homeSlot % p.beds)] = 1;
      }
      Thing t;
      t.res = (int16_t)sim.ownKind(a, k), t.owner = (int32_t)a.id, t.want = (int16_t)k, t.at = at, t.there = isThere(a, k, t.res);
      if (wants[k] == sim.econ.candles) {
        const int n = Candles::inBundle(sim, a.wear[k]);
        t.there = t.there && n > 0, t.left = (float)n / (float)Candles::bundle(sim);
      }
      add(t, n);
    }
    if (const int bread = sim.econ.index("bread"); bread >= 0 && sim.econ.def(bread).food)
      for (int unit = 0; unit < kLoaves; ++unit) {
        Thing t;
        t.kind = Thing::Loaf, t.res = (int16_t)bread, t.owner = (int32_t)a.id, t.unit = (int16_t)unit, t.at = Kept::Table;
        t.there = a.larder >= loavesFrom(sim, bread, unit);
        add(t, n);
      }
    Thing coin;  // the purse goes where its owner goes
    coin.kind = Thing::Coin, coin.owner = (int32_t)a.id, coin.at = Kept::Chest;
    coin.there = a.coin >= 1.f && a.loc == LOC_home && !a.moving;
    coin.unit = (int16_t)std::clamp((int)(a.coin / 8.f), 0, 3);  // how big the heap is
    add(coin, n);
  }
  if (!shared)
    for (int w : who.keep) {  // those who work out of doors keep their wares at home
      const Agent& a = sim.agents[(size_t)w];
      if (sim.tables.of(w)) continue;  // on the market with it
      for (const Ware& s : a.store)
        for (int unit = 0; unit < 3; ++unit) {
          Thing t;
          t.kind = Thing::Store, t.res = (int16_t)s.res, t.owner = (int32_t)a.id, t.unit = (int16_t)unit, t.at = keptAt(sim, s.res);
          if (t.at == Kept::Nowhere || t.at == Kept::Bed) break;
          if (t.at != Kept::Chest) t.at = Kept::Floor;
          t.there = s.qty >= (float)unit + (unit ? 0.5f : 0.05f);
          add(t, (size_t)unit);
        }
    }
  // the hearth has room for one pot, the walls for a few pictures; the rest stands about
  while (hearth.size() > p.hearth.size()) all[(size_t)hearth.back()].at = Kept::Floor, under.push_back(hearth.back()), hearth.pop_back();
  while (wall.size() > p.wall.size()) all[(size_t)wall.back()].at = Kept::Floor, under.push_back(wall.back()), wall.pop_back();
  // every other thing to eat goes on the table until that is full
  std::vector<int> laid, rest;
  for (size_t k = 0; k < table.size(); ++k) (k % 3 == 0 && laid.size() < p.table.size() ? laid : rest).push_back(table[k]);
  for (int i : rest) all[(size_t)i].at = Kept::Shelf;
  shelf.insert(shelf.begin(), rest.begin(), rest.end());
  const size_t from = shared ? p.shelf.size() * 2 / 3 : 0;  // the rest of the shelves is the shop's
  Cells low = p.under;
  if (low.empty()) low = p.shelf;
  if (low.empty()) low = p.table;
  in.unseen += lay(sim, all, laid, p.table);
  Cells boards = p.shelf;
  if (from + shelf.size() > boards.size()) boards.insert(boards.end(), p.spare.begin(), p.spare.end());
  if (boards.size() <= from) in.unseen += lay(sim, all, shelf, p.table.empty() ? low : p.table);
  else in.unseen += lay(sim, all, shelf, boards, from);
  in.unseen += lay(sim, all, under, low, 0, true);
  in.unseen += lay(sim, all, wall, p.wall), in.unseen += lay(sim, all, hearth, p.hearth);
  for (size_t c = 0; c < chest.size(); ++c) in.unseen += lay(sim, all, chest[c], p.chests.empty() ? low : p.chests[c]);
  const float full = sim.econ.larderCap * 0.6f * (float)std::max<size_t>(1, who.live.size());
  in.level = (uint8_t)std::clamp((int)std::ceil(8.f * larder / full - 0.2f), 0, 8);
}

// Every ware has a part of the shelves, the counter and the benches to itself, and fills it as far as it goes.
void stockShop(const Sim& sim, const std::vector<int>& keepers, const Room4& p, bool shared, Inside& in) {
  std::vector<Ware> wares;  // also those that have run out, whose place stays empty
  float worth = 0;
  for (int w : keepers)
    for (const Ware& s : sim.agents[(size_t)w].store) {
      worth += s.qty * sim.econ.def(s.res).price;
      const Kept at = keptAt(sim, s.res);
      if (at == Kept::Nowhere) continue;
      auto it = std::find_if(wares.begin(), wares.end(), [&](const Ware& x) { return x.res == s.res; });
      if (it == wares.end()) wares.push_back(s);
      else it->qty += s.qty;
    }
  if (in.building == sim.outfitters.shop.building)  // what belongs to the guild, and not to the keeper
    for (size_t g = 0; g < sim.outfitters.shop.shelves.size(); ++g) {
      const Ware s{sim.econ.gear()[g], sim.outfitters.shop.shelves[g].have};
      worth += s.qty * sim.econ.def(s.res).price;
      wares.push_back(s);
    }
  std::sort(wares.begin(), wares.end(), [](const Ware& x, const Ware& y) { return x.res < y.res; });
  in.level = (uint8_t)std::clamp((int)std::ceil(8.f * worth / (60.f * (float)std::max<size_t>(1, keepers.size())) - 0.2f), 0, 8);
  Cells cells(p.shelf.begin(), p.shelf.begin() + (std::ptrdiff_t)(shared ? p.shelf.size() * 2 / 3 : p.shelf.size()));
  cells.insert(cells.end(), p.bench.begin(), p.bench.end());
  if (in.building == sim.outfitters.shop.building) {  // laid out on the long tables of the hall, for all to see
    const Building& b = sim.world.buildings[(size_t)in.building];
    Cells laid;
    for (int i = 0; i < (int)b.furniture.size(); ++i)
      if (const Furniture& f = b.furniture[(size_t)i]; f.type == FU_table && f.room < b.rooms.size() && b.rooms[f.room].floor == 0) spread(laid, b, i, 0.79f, 0.4f, 0.26f, 0.08f);
    if (laid.size() >= wares.size()) cells = laid;
  }
  if (wares.empty()) return;
  if (cells.empty()) return void(in.unseen += (int)wares.size());
  for (size_t k = 0; k < wares.size(); ++k) {
    const size_t a = cells.size() * k / wares.size(), z = std::max(a + 1, cells.size() * (k + 1) / wares.size());
    for (size_t c = a; c < z && c < cells.size(); ++c) {
      Thing t;
      t.kind = Thing::Store, t.res = (int16_t)wares[k].res, t.unit = (int16_t)(c - a), t.at = Kept::Shelf;
      t.there = wares[k].qty >= (float)t.unit + (t.unit ? 0.5f : 0.05f);
      const int i = (int)in.things.size();
      in.things.push_back(t);
      lay(sim, in.things, {i}, cells, c);
    }
  }
}

// Contracts, as Contracts has them: private copies on top in the owner's chest, records on the shelves of the office. Where
// one lies follows from its key, so it stays there while others come and go. The book of a guild or a temple lies on a table.
void layPapers(const Sim& sim, const Building& b, const People& who, const Room4& p, Inside& in) {
  const int lines = sim.contracts.bookLines(b.id) + sim.sales.booksIn(b.id);
  if (lines > 0) {
    int best = -1;
    auto rank = [&](int i) {  // what one would open it on
      const uint8_t f = b.furniture[(size_t)i].type;
      return f == FU_desk ? 3 : f == FU_table ? 2 : f == FU_counter ? 1 : 0;
    };
    for (int i = 0; i < (int)b.furniture.size(); ++i)
      if (b.furniture[(size_t)i].room < b.rooms.size() && rank(i) > (best < 0 ? 0 : rank(best))) best = i;
    Thing t;
    t.kind = Thing::Book, t.at = Kept::Table, t.there = true;
    if (best >= 0) {
      const Furniture& f = b.furniture[(size_t)best];
      t.furniture = (int16_t)best, t.floor = b.rooms[f.room].floor, t.y = f.type == FU_counter ? 1.01f : f.type == FU_desk ? 0.80f : 0.79f, t.size = 1.8f;
      t.u = f.u + (f.w > f.d ? f.w * 0.29f : 0.f), t.v = f.v + (f.w > f.d ? 0.f : f.d * 0.29f);  // beside the sheet somebody is writing on
      in.things.push_back(t);
    } else if (!p.shelf.empty()) {
      const Cell& c = p.shelf.back();
      t.furniture = (int16_t)c.furniture, t.floor = (uint8_t)c.floor, t.u = c.u, t.v = c.v, t.y = c.y, t.turn = c.turn, t.at = Kept::Shelf;
      in.things.push_back(t);
    } else ++in.unseen;
  }
  std::unordered_map<int, int> high;  // papers on each place
  const bool stocked = !who.keep.empty() || !who.live.empty();
  for (const Contracts::Lying& l : sim.contracts.lyingIn(b.id)) {
    Thing t;
    t.kind = Thing::Paper, t.paper = l.key, t.there = true;
    const Cells* at = stocked || p.shelf.empty() ? &p.under : &p.shelf;
    int place = 0;
    if (!l.record()) {
      size_t nth = 0;
      while (nth < who.live.size() && sim.agents[(size_t)who.live[nth]].person != l.owner) ++nth;
      if (nth < who.live.size()) t.owner = who.live[nth];
      if (!p.chests.empty()) place = (int)(nth % p.chests.size()), at = &p.chests[(size_t)place], ++place;
    }
    if (at->empty()) at = !p.shelf.empty() ? &p.shelf : &p.bench;
    if (at->empty()) {
      ++in.unseen;
      continue;
    }
    const int cell = (int)(hash64(l.key) % at->size()), n = high[place * 4096 + cell]++;
    const Cell& c = (*at)[(size_t)cell];
    t.at = place ? Kept::Chest : Kept::Shelf;
    t.furniture = (int16_t)c.furniture, t.floor = (uint8_t)c.floor, t.u = c.u, t.v = c.v, t.turn = c.turn + 0.6f * (hashFloat((int)l.key, 0, 9207) - 0.5f);
    t.y = c.y + (place ? 0.18f : 0.f) + 0.035f * (float)std::min(n, 9);
    in.things.push_back(t);
  }
}

// The candles in their holders, and an empty place for each that has burnt down; and the bundle that is put by.
void setCandles(const Sim& sim, const Building& b, const People& who, const Room4& p, Inside& in) {
  if (b.id >= (int)sim.candles.houses.size() || sim.econ.candles < 0) return;
  const Candles::House& h = sim.candles.houses[(size_t)b.id];
  const std::vector<RoomLamp> lamps = lampsInside(b);
  for (size_t i = 0; i < h.sticks.size(); ++i) {
    const Candles::Stick& s = h.sticks[i];
    if (s.lamp >= (int)lamps.size()) break;  // furnished anew this minute
    const RoomLamp& l = lamps[(size_t)s.lamp];
    Thing t;
    t.kind = Thing::Candle, t.res = (int16_t)sim.econ.candles, t.unit = (int16_t)i, t.at = Kept::Table;
    t.owner = who.live.empty() ? -1 : who.live.front();
    t.room = (int8_t)l.room, t.furniture = l.furniture, t.floor = (uint8_t)b.rooms[(size_t)l.room].floor;
    t.u = l.u, t.v = l.v, t.y = l.y + kDish;
    t.there = s.left > 0.f, t.left = s.left;
    in.things.push_back(t);
  }
  const Cells& at = !p.under.empty() ? p.under : p.shelf;
  if (at.empty() || h.sticks.empty() || b.kind == BK_home || b.kind == BK_farmhouse) return;
  Thing t;
  t.kind = Thing::Spare, t.res = (int16_t)sim.econ.candles, t.at = Kept::Floor;
  t.there = h.spare > 0, t.left = std::min(1.f, (float)h.spare / (float)Candles::bundle(sim));
  in.things.push_back(t);
  lay(sim, in.things, {(int)in.things.size() - 1}, at, at.size() - 1);
}

int stallsSelling(const Sim& sim, const Building& b) {
  int n = 0;
  for (int s : sim.world.settlements[(size_t)b.settlement].marketStalls)
    n += s >= 0 && sim.world.buildings[(size_t)s].stallRes == b.stallRes;
  return std::max(1, n);
}

void stockStall(const Sim& sim, const Building& b, Inside& in) {
  if (b.stallRes < 0 || b.stallRes >= sim.econ.count()) return;
  const float share = sim.world.settlements[(size_t)b.settlement].marketStock[(size_t)b.stallRes] / (float)stallsSelling(sim, b);
  const float hw = b.w * 0.5f, back = -b.d * 0.5f;
  const int cols = std::max(1, (int)((b.w - 0.3f) / 0.26f));
  for (int row = 0; row < 2; ++row)
    for (int c = 0; c < cols; ++c) {
      Thing t;
      t.kind = Thing::OnSale, t.res = b.stallRes, t.at = Kept::Table, t.unit = (int16_t)(row * cols + c);
      t.u = -hw + 0.15f + (b.w - 0.3f) * ((float)c + 0.5f) / (float)cols;
      t.v = back + (row ? 0.19f : 0.51f), t.y = 0.95f + (row ? 0.10f : 0.f);  // the back row on a step
      t.turn = 0.6f * (hashFloat(b.id, t.unit, 9203) - 0.5f);
      t.there = share >= (float)t.unit + (t.unit ? 0.5f : 0.05f);
      in.things.push_back(t);
    }
}

// The rows of a table from the buyers' side inwards, and a part of its length for each kind.
constexpr int kTableCols = 6, kTableRows = 3;
}  // namespace

Inside onTable(const Sim& sim, const FoldTable& t) {
  Inside in;
  const Agent& a = sim.agents[(size_t)t.agent];
  const Occupation& oc = sim.jobs.occ(a.occ);
  const Settlement& s = sim.world.settlements[(size_t)t.town];
  const int stall = s.marketStalls.empty() ? -1 : s.marketStalls[0], most = sim.tables.laidOut(t, sim.minute());
  in.building = a.storeB >= 0 ? a.storeB : stall;
  in.level = most < 0 ? 0 : most == 0 ? 1 : 2;  // half folded, bare, laid
  struct Kind { int res; float qty; bool own; };
  std::vector<Kind> kinds;
  auto lies = [&](int r) { return !sim.econ.def(r).service && sim.econ.def(r).id != "horses" && std::none_of(kinds.begin(), kinds.end(), [&](const Kind& k) { return k.res == r; }); };
  if (a.storeB >= 0)
    for (int r : sim.waresOf(a))
      if (lies(r) && Sim::stored(a, r) > 0.05f) kinds.push_back({r, Sim::stored(a, r), true});
  std::stable_sort(kinds.begin(), kinds.end(), [&](const Kind& x, const Kind& y) { return x.qty * sim.econ.def(x.res).price > y.qty * sim.econ.def(y.res).price; });
  if (kinds.size() > 3) kinds.resize(3);
  if (stall >= 0)  // a few of them share what the town has
    for (int r : oc.deals)
      if (kinds.size() < 3 && lies(r) && s.marketStock[(size_t)r] >= 1.f) kinds.push_back({r, std::max(1.f, s.marketStock[(size_t)r] * 0.25f), false});
  if (kinds.empty()) return in.look = in.level, in;
  // what there is little of takes less room
  std::vector<int> cols(kinds.size(), 1);
  for (int left = kTableCols - (int)kinds.size(); left > 0; --left) {
    size_t to = 0;
    for (size_t k = 1; k < kinds.size(); ++k)
      if (std::min(kinds[k].qty, 9.f) / (float)cols[k] > std::min(kinds[to].qty, 9.f) / (float)cols[to] + 0.01f) to = k;
    ++cols[to];
  }
  int col = 0, laid = 0;
  for (size_t k = 0; k < kinds.size(); col += cols[k], ++k)
    for (int n = 0; n < cols[k] * kTableRows; ++n) {
      const int row = n / cols[k], c = col + n % cols[k];
      Thing th;
      th.kind = kinds[k].own ? Thing::Store : Thing::OnSale, th.res = (int16_t)kinds[k].res, th.owner = kinds[k].own ? t.agent : -1;
      th.unit = (int16_t)n, th.at = Kept::Table, th.table = t.agent;
      const float slack = 0.05f * (hashFloat(t.agent * 64 + c, row, 9811) - 0.5f);
      th.u = FoldTable::kWide * (((float)c + 0.5f) / (float)kTableCols - 0.5f) * 0.93f + slack;
      th.v = FoldTable::kDeep * (0.5f - ((float)row + 0.5f) / (float)kTableRows) * 0.92f;
      th.y = FoldTable::kHigh;
      th.turn = 0.7f * (hashFloat(t.agent * 64 + c, row, 9812) - 0.5f);
      th.there = kinds[k].qty >= (float)n + (n ? 0.5f : 0.05f) && laid < most;
      laid += th.there;
      in.things.push_back(th);
    }
  uint64_t h = hash64((uint64_t)in.level * 31u + in.things.size());
  for (const Thing& th : in.things) h = hash64(h ^ ((uint64_t)(uint16_t)th.res << 8 ^ (uint64_t)th.unit << 32 ^ (uint64_t)th.there));
  in.look = h;
  return in;
}

bool standsAt(const Sim& sim, int building, const Thing& t, Vec2* at, float* y) {
  if (t.table >= 0) {
    const FoldTable* f = sim.tables.of(t.table);
    if (!f) return false;
    *at = f->frame(sim.world).toWorld(t.u, t.v), *y = sim.world.surfaceAt(f->at.x, f->at.y) + t.y;
    return true;
  }
  const Building& b = sim.world.buildings[(size_t)building];
  *at = b.toWorld(t.u, t.v), *y = (b.kind == BK_stall ? sim.world.heightAt(b.x, b.y) - 0.35f : floorLevel(b, t.floor)) + t.y;
  return true;
}

Kept keptAt(const Sim& sim, int res) {
  const ResourceDef& d = sim.econ.def(res);
  if (d.service) return Kept::Nowhere;
  const auto it = places().find(d.family);
  return it == places().end() ? Kept::Shelf : it->second;
}

bool standsOpen(const Building& b, const Furniture& f) {
  return b.kind == BK_home || b.kind == BK_farmhouse || b.rooms[f.room].type == RM_chamber || b.rooms[f.room].type == RM_landing;
}

std::vector<Inside> lookInto(const Sim& sim, const std::vector<int>& buildings) {
  const World& w = sim.world;
  std::vector<Inside> out(buildings.size());
  std::vector<int> nth(w.buildings.size(), -1);
  std::vector<People> who(buildings.size());
  for (size_t i = 0; i < buildings.size(); ++i) nth[(size_t)buildings[i]] = (int)i;
  auto at = [&](int b) { return b >= 0 && b < (int)nth.size() ? nth[(size_t)b] : -1; };
  for (const Agent& a : sim.agents) {
    if (!a.alive) continue;
    if (const int i = at(a.homeB); i >= 0) who[(size_t)i].live.push_back((int)a.id);
    if (const int i = at(a.storeB); i >= 0 && !a.store.empty()) who[(size_t)i].keep.push_back((int)a.id);
  }
  for (size_t i = 0; i < buildings.size(); ++i) {
    Inside& in = out[i];
    in.building = buildings[i];
    const Building& b = w.buildings[(size_t)buildings[i]];
    if (b.kind == BK_stall) stockStall(sim, b, in);
    else if (!b.rooms.empty()) {
      const Room4 p = placesIn(b);
      in.covers.assign((size_t)p.beds, 0);
      const bool home = b.kind == BK_home || b.kind == BK_farmhouse, shop = !home && (!who[i].keep.empty() || b.id == sim.outfitters.shop.building);
      if (b.structureId == "granary") in.level = (uint8_t)std::clamp((int)std::ceil(sim.foodDays(b.settlement) / 5.f), 0, 8);
      if (home || !who[i].live.empty()) furnishHome(sim, b, who[i], p, shop, in);
      if (shop) stockShop(sim, who[i].keep, p, !who[i].live.empty(), in);
      layPapers(sim, b, who[i], p, in);
      setCandles(sim, b, who[i], p, in);
    }
    uint64_t h = hash64((uint64_t)in.level * 31u + in.things.size());
    for (uint8_t c : in.covers) h = hash64(h + c);
    for (const Thing& t : in.things) h = hash64(h ^ ((uint64_t)(uint16_t)t.res << 40 ^ (uint64_t)(uint32_t)t.owner << 3 ^ (uint64_t)t.there ^ (uint64_t)t.paper << 20 ^ (t.kind == Thing::Coin ? (uint64_t)t.unit << 1 : 0)) ^ ((uint64_t)(stepOfCandle(t.left) * (float)kCandleSteps + 0.5f) << 50));
    in.look = h;
  }
  return out;
}

Ware take(Sim& sim, int building, const Thing& t) {
  Ware got;
  auto from = [&](Agent& a) {
    const float q = std::min(1.f, Sim::stored(a, t.res));
    if (q <= 0.f) return;
    Sim::stow(a, t.res, -q);
    got = {t.res, q};
  };
  if (t.kind == Thing::Book) return got;
  if (t.kind == Thing::Paper) {
    got.qty = sim.contracts.lose(t.paper) ? 1.f : 0.f;
    return got;
  }
  if (t.kind == Thing::Candle) {
    const float q = sim.candles.remove(building, t.unit) / (float)Candles::bundle(sim);
    if (q > 0.f) got = {t.res, q};
    return got;
  }
  if (t.kind == Thing::Spare) {
    int& spare = sim.candles.houses[(size_t)building].spare;
    const int n = std::min(spare, Candles::bundle(sim));
    if (n > 0) spare -= n, got = {t.res, (float)n / (float)Candles::bundle(sim)};
    return got;
  }
  if (t.kind == Thing::OnSale) {
    float& stock = sim.world.settlements[(size_t)sim.world.buildings[(size_t)building].settlement].marketStock[(size_t)t.res];
    const float q = std::min(1.f, std::max(0.f, stock));
    if (q > 0.f) stock -= q, got = {t.res, q};
    return got;
  }
  if (t.owner < 0) {  // the workshop's: from whoever there has the most of it
    Agent* most = nullptr;
    for (Agent& a : sim.agents)
      if (a.alive && a.storeB == building && Sim::stored(a, t.res) > 0.f && (!most || Sim::stored(a, t.res) > Sim::stored(*most, t.res))) most = &a;
    if (most) from(*most);
    else if (const int g = sim.econ.gearIndex(t.res); g >= 0 && building == sim.outfitters.shop.building) {
      float& have = sim.outfitters.shop.shelves[(size_t)g].have;
      const float q = std::min(1.f, have);
      if (q > 0.f) have -= q, got = {t.res, q};
    }
    return got;
  }
  if (t.owner >= (int)sim.agents.size() || !sim.agents[(size_t)t.owner].alive) return got;
  Agent& a = sim.agents[(size_t)t.owner];
  if ((t.kind == Thing::Store ? a.storeB : a.homeB) != building) return got;
  if (t.kind == Thing::Store) from(a);
  else if (t.kind == Thing::Loaf) {
    if (a.larder >= loavesFrom(sim, t.res, t.unit)) a.larder -= sim.econ.def(t.res).nutrition, got = {t.res, 1.f};
  } else if (t.kind == Thing::Coin) {
    if (a.loc == LOC_home && !a.moving) got.qty = std::max(0.f, a.coin), a.coin = std::min(a.coin, 0.f);
  } else if (t.want >= 0 && t.want < (int)a.wear.size() && isThere(a, (size_t)t.want, t.res)) {
    const int second = sim.econ.def(sim.econ.base(t.res)).second;
    got = {second >= 0 && a.secondHand ? second : (int)t.res, (float)a.wear[(size_t)t.want] / 250.f};
    if (second >= 0) a.looksForSecond = false;  // they ask for new ones, below
    a.wear[(size_t)t.want] = 0;
    sim.world.settlements[a.settlement].demandToday[(size_t)t.res] += 1.f;
  }
  return got;
}

bool putBack(Sim& sim, int building, const Thing& t, const Ware& w) {
  if (w.qty <= 0.f || building < 0 || building >= (int)sim.world.buildings.size()) return false;
  if (t.kind == Thing::Paper) return sim.contracts.recover(t.paper);
  if (t.kind == Thing::OnSale) {
    sim.world.settlements[(size_t)sim.world.buildings[(size_t)building].settlement].marketStock[(size_t)t.res] += w.qty;
    return true;
  }
  if (t.kind == Thing::Book) return false;
  if (t.kind == Thing::Candle) return sim.candles.place(building, t.unit, w.qty * (float)Candles::bundle(sim));
  if (t.kind == Thing::Spare) return sim.candles.houses[(size_t)building].spare += (int)std::lround(w.qty * (float)Candles::bundle(sim)), true;
  if (t.owner < 0) {  // the workshop's: to whoever has a place for it
    const int to = ownerOf(sim, building, t).agent;
    if (to < 0) return false;
    Sim::stow(sim.agents[(size_t)to], t.res, w.qty);
    return true;
  }
  if (t.owner >= (int)sim.agents.size() || !sim.agents[(size_t)t.owner].alive) return false;
  Agent& a = sim.agents[(size_t)t.owner];
  if ((t.kind == Thing::Store ? a.storeB : a.homeB) != building) return false;
  if (t.kind == Thing::Store) Sim::stow(a, t.res, w.qty);
  else if (t.kind == Thing::Loaf) a.larder += w.qty * sim.econ.def(t.res).nutrition;
  else if (t.kind == Thing::Coin) a.coin += w.qty;
  else {
    if (t.want < 0 || t.want >= (int)a.wear.size() || a.wear[(size_t)t.want] != 0) return false;  // they have another by now
    a.wear[(size_t)t.want] = (uint8_t)std::clamp((int)std::lround(w.qty * 250.f), 1, 250);
    sim.giveKind(a, (size_t)t.want, t.res);
    float& wanted = sim.world.settlements[a.settlement].demandToday[(size_t)t.res];
    wanted = std::max(0.f, wanted - 1.f);
  }
  return true;
}

Owner ownerOf(const Sim& sim, int building, const Thing& t) {
  Owner o;
  const Building& b = sim.world.buildings[(size_t)building];
  if (t.kind == Thing::OnSale) return {Owner::Market, -1, "the market of " + sim.world.settlements[(size_t)b.settlement].name};
  if (t.owner >= 0 && t.owner < (int)sim.agents.size()) return {Owner::Person, t.owner, sim.agents[(size_t)t.owner].name};
  const std::string house = "the " + util::lower(b.name);
  if (t.kind == Thing::Paper)
    for (const Contracts::Lying& l : sim.contracts.lyingIn(building))
      if (l.key == t.paper && !l.record()) return {Owner::Person, -1, sim.families.person(l.owner).name()};  // whoever has no hand in the game yet
  if (t.kind == Thing::Paper || t.kind == Thing::Book || t.kind == Thing::Candle || t.kind == Thing::Spare) return {Owner::Office, -1, house};
  if (t.kind != Thing::Store) return o;
  o.kind = Owner::Workshop, o.name = house;
  float most = -1.f;
  for (const Agent& a : sim.agents)
    if (a.alive && a.storeB == building && !a.store.empty() && Sim::stored(a, t.res) > most) most = Sim::stored(a, t.res), o.agent = (int)a.id;
  return o;
}

Tags tagsOf(const Sim& sim, int building, const Thing& t) {
  if (const Thefts::Theft* lot = sim.thefts.lotAt(sim, building, t)) return lot->tags;
  const Owner o = ownerOf(sim, building, t);
  Tags tags;
  tags.ownedBy = tags.soldBy = o.name;
  if (o.kind == Owner::Person && o.agent >= 0) tags.owner = tags.seller = sim.personOf(o.agent);
  return tags;
}

bool mayTake(const Sim& sim, PersonId who, int building, const Thing& t) {
  if (who == kNoPerson || t.kind == Thing::Book) return false;
  const Person& p = sim.families.person(who);
  if (t.kind == Thing::Candle && t.owner < 0) return p.home == building;  // alone at home
  const Owner o = ownerOf(sim, building, t);
  if (o.kind == Owner::Workshop) return p.agent >= 0 && sim.agents[(size_t)p.agent].alive && sim.agents[(size_t)p.agent].person == who && sim.agents[(size_t)p.agent].storeB == building;
  if (o.kind != Owner::Person || o.agent < 0) return false;
  const PersonId owner = sim.agents[(size_t)o.agent].person;
  if (owner == who) return true;
  if (owner == kNoPerson) return false;
  const Person& q = sim.families.person(owner);
  return p.home >= 0 && p.home == q.home && (q.spouse == who || q.mother == who || q.father == who || p.mother == owner || p.father == owner);
}

float condition(const Sim& sim, const Thing& t) {
  if (t.kind == Thing::Candle || t.kind == Thing::Spare) return t.left;
  if (t.kind != Thing::Owned || t.owner < 0 || t.want < 0) return 1.f;
  const uint8_t w = sim.agents[(size_t)t.owner].wear[(size_t)t.want];
  return w == Agent::kNoUse ? 0.f : (float)w / 250.f;
}

float worth(const Sim& sim, int town, const Ware& w) { return w.res < 0 ? 0.f : w.qty * sim.priceOf(town, w.res); }

float weight(const Sim& sim, const Ware& w, uint8_t kind) {
  if (kind == Thing::Coin) return 0.003f * w.qty;
  if (kind == Thing::Paper) return 0.05f;
  if (w.res < 0) return kind == Thing::Book ? 4.f : 0.f;
  return sim.econ.def(w.res).weight * (kind == Thing::Owned && w.res != sim.econ.candles ? 1.f : w.qty);  // worn things weigh what they did
}

std::string nameOf(const Sim& sim, const Thing& t) {
  if (t.kind == Thing::Coin) return "Coins";
  if (t.kind == Thing::Book) return "Book of records";
  if (t.kind == Thing::Paper) {
    const Contracts::Contract* c = sim.contracts.find(t.paper / 4);
    return c ? sim.contracts.title(sim, *c) : "Paper";
  }
  if (t.kind == Thing::Candle) return "Candle";
  return t.res >= 0 ? sim.econ.def(t.res).name : "";
}

}  // namespace belongings
