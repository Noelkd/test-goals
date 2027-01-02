// Talking to the other folks and beasts: hails, tolls, threats, gossip and trade. The lines are in assets/myth/lines.xml.
#include <algorithm>
#include <cmath>

#include "core/util.h"
#include "core/xml.h"
#include "myth/realm.h"

// GUESS: reach, tolls and prices are first guesses, to be tuned by playing.
namespace myth {

namespace {
constexpr float kReach = 3.6f;
constexpr int32_t kPassage = 24 * 60;  // minutes that a toll buys

std::string oneLine(const std::string& s) {
  std::string o;
  for (char c : s) {
    const bool space = std::isspace((unsigned char)c) != 0;
    if (space && (o.empty() || o.back() == ' ')) continue;
    o += space ? ' ' : c;
  }
  return util::trim(o);
}

// What a vampire gives for it, if it has as much.
int bloodMoney(const Sim& sim, const Being& b) {
  if (b.agent < 0 || sim.agents[(size_t)b.agent].person != b.person) return 0;
  return std::clamp((int)sim.agents[(size_t)b.agent].coin, 0, 25);
}
int tollOf(const Band& b, const Player& p) { return std::max(b.race == RC_orc ? 15 : 8, (int)(p.coin * 0.2)); }
}  // namespace

bool Realm::loadLines(const std::string& assetsDir, std::string* err) {
  const std::string path = util::pathJoin(assetsDir, "myth/lines.xml");
  xml::Node root;
  std::string e;
  if (!xml::parseFile(path, root, e)) {
    if (err) *err = e;
    return false;
  }
  lines_.clear();
  for (auto* sec : root.childrenOf("lines"))
    for (auto* l : sec->childrenOf("line")) lines_[sec->attr("race") + "/" + sec->attr("topic")].push_back(oneLine(l->text));
  // whoever can be spoken to has something to say
  for (int r = 0; r < RC_COUNT; ++r)
    for (const char* topic : {"greet", "who", "farewell"})
      if (r != RC_werewolf && !lines_.count(std::string(breed((uint8_t)r).name) + "/" + topic)) {
        if (err) *err = path + ": no lines for " + breed((uint8_t)r).name + "/" + topic;
        return false;
      }
  return true;
}

std::string Realm::line(const std::string& race, const std::string& topic, uint64_t salt) const {
  auto it = lines_.find(race + "/" + topic);
  return it == lines_.end() || it->second.empty() ? "..." : it->second[hash64(salt) % it->second.size()];
}

int Realm::inFront(const Sim& sim) const {
  const Player& pl = sim.player;
  if (pl.cave >= 0 || sim.world.insideOf(pl.pos.x, pl.pos.y) >= 0) return -1;
  int best = -1;
  float bs = 1e9f;
  for (size_t i = 0; i < beings_.size(); ++i) {
    const Being& b = beings_[i];
    if (!b.near || !b.alive() || !b.present || b.race == RC_werewolf || b.deed == DD_sleep || b.target != combat::kNobody) continue;
    const Vec2 to = b.f.pos - pl.pos;
    const float d = std::sqrt(to.x * to.x + to.y * to.y), reach = kReach + breed(b.race).girth;
    if (d > (bands_[(size_t)b.band].halt >= 0.f ? reach + 5.f : reach)) continue;  // they are waiting for an answer
    const float along = d > 0.01f ? (to.x * std::cos(pl.yaw) + to.y * std::sin(pl.yaw)) / d : 1.f;
    if (along < 0.5f) continue;
    const float score = d + 3.f * (1.f - along);
    if (score < bs) bs = score, best = (int)i;
  }
  return best;
}

void Realm::topics(const Sim& sim, Parley& p) const {
  const Being& b = beings_[(size_t)p.who];
  const Band& band = bands_[(size_t)b.band];
  const Breed& k = breed(b.race);
  p.trading = false;
  p.choices.clear();
  auto add = [&](Say act, const std::string& text, bool enabled = true) { p.choices.push_back({act, text, -1, enabled}); };
  const bool foe = hostile(sim, b);
  if (b.race == RC_vampire) {
    add(Say::Who, "Who walks the streets at this hour?");
    if (foe) {
      const int pays = bloodMoney(sim, b);
      add(Say::Blood, pays > 0 ? util::fmt("Offer your wrist  (it pays %d coin%s)", pays, pays == 1 ? "" : "s") : std::string("Offer your wrist  (it has no coin on it)"), sim.player.health > 45.f);
    }
    add(Say::Accuse, "\"I know what you are.\"");
    add(Say::Farewell, foe ? "Back away slowly" : "Good night");
    return;
  }
  if (k.folk != FK_none && foe) {
    const int toll = tollOf(band, sim.player);
    add(Say::Toll, util::fmt("Pay them off  (%d coins)", toll), sim.player.coin >= toll);
    add(Say::Threaten, "Threaten them");
    add(Say::Plea, "Why this war?");
    add(Say::Fight, "\"You will have to take it.\"");
    return;
  }
  add(Say::Who, b.race == RC_treant ? "Who are you, old one?" : (b.race == RC_unicorn ? "Speak softly to it" : "Who are you?"));
  if (k.folk != FK_none || b.race == RC_treant) add(Say::News, "What news?");
  if (k.folk != FK_none) {
    const bool open = sim.diplomacy.mayTrade(k.folk, FK_human);
    add(Say::Trade, open ? "Show me what you have to sell" : "No trade while there is war", open);
    if (b.chief && sim.diplomacy.grudge(k.folk, FK_human) > 5.f) add(Say::Gift, "A gift, for good will  (20 coins)", sim.player.coin >= 20);
  }
  add(Say::Farewell, "Farewell");
}

void Realm::wareList(const Sim& sim, Parley& p) const {
  const Band& band = bands_[(size_t)beings_[(size_t)p.who].band];
  p.trading = true;
  p.choices.clear();
  std::vector<std::pair<float, int>> have;
  for (size_t r = 0; r < band.goods.size(); ++r)
    if (band.goods[r] >= 1.f) have.push_back({-sim.econ.def((int)r).price, (int)r});
  std::sort(have.begin(), have.end());
  for (size_t i = 0; i < have.size() && i < 6; ++i) {
    const int r = have[i].second, price = std::max(1, (int)std::ceil(sim.priceOf(sim.player.settlement, r) * 0.85f));
    p.choices.push_back({Say::Buy, util::fmt("Buy %s  (%d coins, %d left)", sim.econ.def(r).name.c_str(), price, (int)band.goods[(size_t)r]), r, sim.player.coin >= price});
  }
  p.choices.push_back({Say::SellMeal, "Sell a meal from your satchel  (3 coins)", -1, sim.player.meals > 0 && band.coin >= 3.f});
  p.choices.push_back({Say::Back, "That is all", -1, true});
}

bool Realm::startParley(Sim& sim, int who, Parley& p) {
  if (who < 0 || who >= (int)beings_.size() || !beings_[(size_t)who].alive()) return false;
  Being& b = beings_[(size_t)who];
  const Band& band = bands_[(size_t)b.band];
  p = {};
  p.open = true;
  p.who = who;
  const char* race = breed(b.race).name;
  p.log.push_back({false, line(race, hostile(sim, b) && b.race != RC_vampire ? "demand" : "greet", b.seed + (uint64_t)sim.day())});
  b.f.yaw = std::atan2(sim.player.pos.y - b.f.pos.y, sim.player.pos.x - b.f.pos.x);
  topics(sim, p);
  // news of one camp may be had in another; a visitor's own is on the map from now on
  bands_[(size_t)b.band].known = band.known || band.race == RC_dwarf;
  return true;
}

void Realm::endParley(Parley& p) { p = {}; }

void Realm::choose(Sim& sim, Parley& p, size_t choice) {
  if (!p.open || choice >= p.choices.size() || !p.choices[choice].enabled) return;
  const Parley::Choice c = p.choices[choice];
  Being& b = beings_[(size_t)p.who];
  Band& band = bands_[(size_t)b.band];
  const Breed& k = breed(b.race);
  Player& pl = sim.player;
  const uint64_t salt = b.seed + (uint64_t)sim.day() * 31u + (uint64_t)++p.turn * 7u;
  p.log.push_back({true, c.text.substr(0, c.text.find("  ("))});
  auto say = [&](const std::string& t) { p.log.push_back({false, t}); };
  switch (c.act) {
    case Say::Who: {
      std::string t = line(k.name, "who", salt);
      auto fill = [&](const char* key, const std::string& v) {
        for (size_t i; (i = t.find(key)) != std::string::npos;) t.replace(i, std::string(key).size(), v);
      };
      fill("{name}", b.name), fill("{home}", band.name);
      say(t);
      break;
    }
    case Say::News: {
      // how things stand between their people and the others, and where a camp of somebody else is
      std::string t;
      if (k.folk != FK_none)
        for (uint8_t f = 0; f < FK_COUNT; ++f)
          if (f != k.folk && sim.diplomacy.atWar(k.folk, f)) t += util::fmt("We are at war with the %s. ", folkName(f));
      if (t.empty() && k.folk != FK_none) t = "We are at war with nobody. It will not last. ";
      int far = -1;
      float bd = 9000.f;
      for (size_t i = 0; i < bands_.size(); ++i) {
        const Band& o = bands_[i];
        if (o.known || (int)i == b.band || o.race == RC_werewolf || o.race == RC_vampire || dist(o.home, b.f.pos) >= bd) continue;
        bd = dist(o.home, b.f.pos), far = (int)i;
      }
      if (far >= 0) {
        bands_[(size_t)far].known = true;
        t += util::fmt("There are %s at %s. I will show you on your map.", breed(bands_[(size_t)far].race).plural, bands_[(size_t)far].name.c_str());
      }
      say(t.empty() ? "Nothing that you do not know already." : t);
      break;
    }
    case Say::Plea: say(line(k.name, "war", salt)); break;
    case Say::Toll: {
      const int toll = tollOf(band, pl);
      pl.coin -= toll, band.coin += (float)toll;
      band.passage = sim.minute() + kPassage;
      band.halt = -1;
      say(line(k.name, "paid", salt));
      break;
    }
    case Say::Threaten: {
      int n = 0;
      for (int i = band.first; i < band.first + band.count; ++i) n += beings_[(size_t)i].near && beings_[(size_t)i].alive() && dist(beings_[(size_t)i].f.pos, b.f.pos) < 40.f;
      const bool sword = pl.weapon == combat::WP_sword;
      const float odds = (b.race == RC_goblin ? 0.55f : 0.25f) + (sword ? 0.15f : 0.f) + pl.skill * 0.003f + (pl.health - 70.f) * 0.004f - 0.06f * (float)(n - 1);
      if (rng_.chance(std::clamp(odds, 0.05f, 0.9f))) {
        band.passage = sim.minute() + kPassage / 4;
        band.halt = -1;
        say(line(k.name, "cowed", salt));
        break;
      }
      anger(sim, b);
      return endParley(p);
    }
    case Say::Fight:
    case Say::Accuse:
      anger(sim, b);
      return endParley(p);
    case Say::Blood:
      pl.health -= 30.f;
      if (const int pays = bloodMoney(sim, b); pays > 0) pl.coin += pays, sim.agents[(size_t)b.agent].coin -= (float)pays;  // out of the purse they have by day
      band.passage = sim.minute() + kPassage;
      band.halt = -1;
      b.f.health = 100.f;
      say(line(k.name, "blood", salt));
      break;
    case Say::Gift:
      pl.coin -= 20, band.coin += 20.f;
      sim.diplomacy.soothe(k.folk, FK_human, 8.f);
      say(line(k.name, "gift", salt));
      break;
    case Say::Trade: say(line(k.name, "trade", salt)); return wareList(sim, p);
    case Say::Buy: {
      const int price = std::max(1, (int)std::ceil(sim.priceOf(pl.settlement, c.res) * 0.85f));
      if (pl.coin < price || band.goods[(size_t)c.res] < 1.f) return wareList(sim, p);
      pl.coin -= price, band.coin += (float)price, band.goods[(size_t)c.res] -= 1.f;
      if ((int)pl.goods.size() < sim.econ.count()) pl.goods.resize((size_t)sim.econ.count(), 0);
      ++pl.goods[(size_t)c.res];
      sim.diplomacy.soothe(k.folk, FK_human, 0.5f);
      say("Done.");
      return wareList(sim, p);
    }
    case Say::SellMeal:
      --pl.meals, pl.coin += 3, band.coin -= 3.f, band.food += 0.6f;
      say(line(k.name, "food", salt));
      return wareList(sim, p);
    case Say::Back: break;
    case Say::Farewell:
      if (b.race == RC_vampire) band.passage = sim.minute() + 60;  // amused, for now
      return endParley(p);
  }
  topics(sim, p);
}

}  // namespace myth
