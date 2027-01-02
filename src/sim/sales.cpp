#include "sim/sales.h"

#include <algorithm>
#include <cstdlib>

#include "core/xml.h"
#include "sim/sim.h"

bool SalesRules::load(const std::string& assetsDir, std::string& err) {
  const std::string path = util::pathJoin(assetsDir, "economy/contracts.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  const xml::Node* n = root.child("sales");
  if (!n) return err = path + ": no <sales>", false;
  bool good = true;
  auto number = [&](const char* key, float usual, float least, float most) {
    const std::string s = n->attr(key);
    if (s.empty()) return usual;
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || *end || !(v >= least && v <= most)) good = false, err = path + ": bad value '" + s + "' for " + key;
    return v;
  };
  keep = (int)number("keep", (float)keep, 1, 1000), lines = number("lines", lines, 1, 100000);
  return good;
}

void Sales::found() { shops_.clear(), guilds_.clear(), tally = {}; }

// Today's lines are at the end.
void Sales::add(Book& b, const Line& l, bool names) {
  b.total += l.coin;
  if (l.seller) b.last = l.seller;
  for (size_t i = b.lines.size(); i-- > 0 && b.lines[i].day == l.day;) {
    Line& x = b.lines[i];
    if (x.res != l.res || (names && (x.to != l.to || x.buyer != l.buyer || (l.to == Someone && x.seller != l.seller)))) continue;  // what goes to the market goes there together
    x.times += l.times, x.qty += l.qty, x.coin += l.coin;
    return;
  }
  if (b.written >= rules.margin * rules.lines) {  // there is no room left on the sheet, and nobody has found a new one
    ++tally.unwritten;
    return;
  }
  b.lines.push_back(l);
  if (!names) b.lines.back().buyer = b.lines.back().seller = kNoPerson;
  b.written += 1.f, ++tally.lines;
}

void Sales::sold(Sim& sim, int seller, int building, int res, float qty, double coin, uint8_t to, PersonId buyer) {
  if (qty <= 1e-3f || coin <= 1e-3 || res < 0) return;
  Line l;
  l.day = std::max(0, sim.minute() - 1) / Sim::kMinutesPerDay;  // what is settled at midnight belongs to the day before
  l.res = (int16_t)res, l.to = to, l.buyer = buyer, l.times = 1, l.qty = qty, l.coin = (float)coin;
  const Agent* a = seller >= 0 ? &sim.agents[(size_t)seller] : nullptr;
  if (a) {
    if (sim.jobs.at(a->job).underworld) return;
    l.seller = a->person;
    if (building < 0) building = a->storeB >= 0 ? a->storeB : a->homeB;
  }
  ++tally.sales, tally.coin += coin;
  if (building >= 0) {
    Book& b = shops_[building];
    b.building = building;
    add(b, l, true);
  }
  if (!a) return;
  const std::vector<int>& halls = sim.world.settlements[a->settlement].guildHall;
  const int hall = a->job < halls.size() ? halls[a->job] : -1;
  if (hall < 0) return;
  Book& g = guilds_[hall];
  g.building = hall, g.guild = a->job;
  add(g, l, false);
}

void Sales::sold(Sim& sim, const Agent& seller, int res, float qty, double coin, uint8_t to, PersonId buyer) { sold(sim, (int)seller.id, -1, res, qty, coin, to, buyer); }

// Each stall sells one ware. What has none of its own lies on one of the others, where the porters fetch it, too.
void Sales::retail(Sim& sim, const std::vector<float>& qty) {
  const size_t R = (size_t)sim.econ.count();
  for (const Settlement& s : sim.world.settlements) {
    if (s.marketStalls.empty()) continue;
    for (size_t r = 0; r < R; ++r) {
      const float q = qty[(size_t)s.id * R + r];
      if (q <= 0 || sim.econ.def((int)r).service) continue;
      std::vector<int> at;
      for (int b : s.marketStalls)
        if (sim.world.buildings[(size_t)b].stallRes == (int)r) at.push_back(b);
      if (at.empty()) at.push_back(s.marketStalls[r % s.marketStalls.size()]);
      for (int b : at) sold(sim, -1, b, (int)r, q / (float)at.size(), (double)q / (double)at.size() * sim.priceOf(s.id, (int)r), Townsfolk);
    }
  }
}

int Sales::stallFor(const Sim& sim, int town, int res) {
  const std::vector<int>& stalls = sim.world.settlements[(size_t)town].marketStalls;
  for (int b : stalls)
    if (sim.world.buildings[(size_t)b].stallRes == res) return b;
  return stalls.empty() ? -1 : stalls[(size_t)res % stalls.size()];
}

void Sales::night(Sim& sim) {
  const int first = sim.day() - rules.keep, paper = sim.econ.index("paper"), parchment = sim.econ.index("parchment");
  for (auto* books : {&shops_, &guilds_})
    for (auto it = books->begin(); it != books->end();) {
      Book& b = it->second;
      b.lines.erase(b.lines.begin(), std::find_if(b.lines.begin(), b.lines.end(), [&](const Line& l) { return l.day >= first; }));
      if (b.lines.empty() && b.written < rules.lines) {
        it = books->erase(it);
        continue;
      }
      ++it;
      while (b.written >= rules.lines) {  // a big guild fills several in a day
        // the sheet is full: whoever sold the last thing buys the next one, or the guild, or the stallkeepers
        Settlement& s = sim.world.settlements[(size_t)sim.world.buildings[(size_t)b.building].settlement];
        const int on = paper >= 0 && s.marketStock[(size_t)paper] >= 1.f ? paper : parchment;
        s.demandToday[(size_t)(paper >= 0 ? paper : parchment)] += 1.f;
        const float cost = on >= 0 ? sim.priceOf(s.id, on) : 0.f;
        if (on < 0 || s.marketStock[(size_t)on] < 1.f) {
          ++tally.noSheet;  // they write between the lines, as long as there is room
          break;
        }
        if (b.guild >= 0) {
          double& purse = sim.planning.purses[(size_t)s.id * (size_t)sim.jobs.count() + (size_t)b.guild];
          if (purse < cost) break;
          purse -= cost, s.marketCoin += cost;
        } else if (const PersonId who = b.last) {
          const int i = sim.families.person(who).agent;
          if (i < 0 || sim.agents[(size_t)i].coin < cost + 3.f) break;
          sim.agents[(size_t)i].coin -= cost, s.marketCoin += cost;
        }
        s.marketStock[(size_t)on] -= 1.f, b.written -= rules.lines, tally.sheets += 1;
      }
    }
}

const Sales::Book* Sales::of(int building) const {
  const auto it = shops_.find(building);
  return it == shops_.end() || it->second.lines.empty() ? nullptr : &it->second;
}

const Sales::Book* Sales::ofGuild(int building) const {
  const auto it = guilds_.find(building);
  return it == guilds_.end() || it->second.lines.empty() ? nullptr : &it->second;
}

size_t Sales::linesKept() const {
  size_t n = 0;
  for (auto* books : {&shops_, &guilds_})
    for (auto& [id, b] : *books) n += b.lines.size();
  return n;
}

float Sales::takings(const Book& b, int day) {
  float sum = 0;
  for (const Line& l : b.lines)
    if (l.day == day) sum += l.coin;
  return sum;
}

std::string Sales::placeName(const std::string& building) { return building.rfind("The ", 0) == 0 ? "the" + building.substr(3) : "the " + util::lower(building); }

std::string Sales::title(const Sim& sim, const Book& b) const {
  if (b.guild >= 0) return "What the " + sim.jobs.at(b.guild).guildName + " sold";
  const Building& at = sim.world.buildings[(size_t)b.building];
  if (at.kind == BK_home) return "Sales of the " + sim.householdName(b.building) + " household";
  return "Sales of " + placeName(at.name);
}

std::string Sales::text(const Sim& sim, const Book& b, const Line& l) const {
  std::string s = util::fmt(l.qty >= 9.95f ? "%.0f " : "%.1f ", l.qty) + util::lower(sim.econ.def(l.res).name);
  if (b.guild >= 0) return s + util::fmt(" in %d %s, %.1f coins", l.times, l.times == 1 ? "sale" : "sales", l.coin);
  static const char* const kTo[] = {"", "to the stallkeepers", "to the guests", "to households", "to the townsfolk", "to other towns"};
  s += " " + (l.to == Someone ? "to " + sim.families.person(l.buyer).name() : std::string(kTo[l.to]));
  return s + util::fmt(", %.1f coins", l.coin);
}
