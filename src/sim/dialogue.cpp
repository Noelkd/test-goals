#include "sim/dialogue.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "core/rng.h"
#include "core/util.h"
#include "core/xml.h"
#include "sim/crowd.h"
#include "sim/sim.h"

// ============================================================ the lines (assets/dialogue/*.xml)

namespace {

// Every section the game speaks from, and the placeholders it fills there besides the common ones.
const std::map<std::string, std::vector<std::string>>& knownSections() {
  static const std::map<std::string, std::vector<std::string>> k = {
      {"greeting", {}},
      {"work", {"makes", "price", "tool", "lacks", "was"}},
      {"needs", {"owes", "was", "foe", "over"}},
      {"town", {"days"}},
      {"family", {"age", "spouse", "spouse_trade"}},
      {"family_children", {"children"}},
      {"family_ours", {"age"}},
      {"propose_yes", {}},
      {"propose_no", {}},
      {"propose_soon", {}},
      {"propose_age", {}},
      {"propose_rank", {"house"}},
      {"propose_poor", {}},
      {"supper", {}},
      {"family_parents", {"parents"}},
      {"family_pets", {"pet", "pet_kind"}},
      {"rumour_wedding", {"groom", "bride"}},
      {"rumour_birth", {"mother", "father", "child"}},
      {"rumour_death", {"dead", "years", "cause"}},
      {"ruler", {"lord", "house", "tax"}},
      {"prayed_over", {"other"}},
      {"rumour_shortage", {"ware", "price"}},
      {"rumour_bargain", {"ware", "price", "other_town", "other_price"}},
      {"rumour_neighbour", {"other", "other_trade", "other_place"}},
      {"rumour_food", {"days"}},
      {"rumour_order", {}},
      {"rumour_ruler", {"news"}},
      {"rumour_beasts", {"tiding"}},
      {"rumour_works", {"building", "client"}},
      {"rumour_built", {"building", "client"}},
      {"rumour_fallen", {"other", "other_was"}},
      {"rumour_grudge", {"other", "foe", "over"}},
      {"rumour_none", {}},
      {"refused", {}},
      {"trade_open", {}},
      {"trade_bought", {"ware", "price"}},
      {"trade_sold", {"ware", "price"}},
      {"errand_ware", {"ware", "reward"}},
      {"errand_meal", {"reward"}},
      {"errand_message", {"other", "other_trade", "other_place", "reward"}},
      {"errand_none", {}},
      {"errand_accepted", {}},
      {"errand_declined", {}},
      {"errand_done", {"reward"}},
      {"errand_abandoned", {}},
      {"message_received", {"giver", "reward"}},
      {"petition", {}},
      {"petition_tax", {"tax"}},
      {"petition_alms", {}},
      {"petition_watch", {}},
      {"petition_feast", {}},
      {"petition_refused", {}},
      {"petition_poor", {}},
      {"petition_again", {}},
      {"petition_gift", {}},
      {"petition_noble", {"house"}},
      {"petition_not_noble", {"house"}},
      {"farewell", {}},
  };
  return k;
}
const std::vector<std::string> kCommonVars = {"name", "trade", "a_trade", "guild", "town", "rank", "place", "doing"};

bool knownTag(const std::string& t) {
  static const std::set<std::string> plain = {
      "content", "city", "port", "town", "morning", "day", "evening", "night", "winter", "indoors", "outdoors",
      "stranger", "known", "friend", "guildmate", "underworld", "on_shift", "off_shift", "tool", "worn_tool", "in_rags", "second_hand", "mends_clothes", "papermaker", "makes", "master", "no_materials", "unsold", "fetching", "foraging", "guarding", "rustling", "camping", "to_the_mountains", "scouting_gold", "gold_camp", "gold_cart", "at_the_mint", "gold_near", "thin_seam", "worked_out", "hunting", "robbed", "bespoke", "outfitter", "debt", "overdue", "collecting", "collector", "signing", "apprenticed", "gathering", "helping_build", "beggar", "fallen", "grudge", "grudge_you", "grudge_theft", "saw_you_steal", "over_theft", "stealing",
      "food:low", "food:high", "order:low", "order:high",
      "noble", "ruler", "retainer", "no_lord", "tax:low", "tax:high", "loyal", "restless", "captive", "lord_captive", "war", "player_rules",
      "other:hunger", "other:health", "other:tool",
      "married", "widowed", "single", "vowed", "parent", "young", "old", "rough_sea", "calm_sea", "no_boat", "poor_gear", "one_child", "mother", "father", "orphan", "our_marriage", "our_child",
      "at:workshop", "at:home", "at:water", "at:forest", "at:market", "at:street", "at:tavern", "at:temple", "at:healer", "at:hall",
      "at:gate", "at:road", "at:wilds", "at:doors", "at:household", "at:churchyard", "at:patients", "at:stage", "hall_day",
      "sober", "merry", "drunk", "drinking", "waiting", "keeper", "bartender", "alcoholic", "cold_home", "draughty_home", "mourning"};
  if (plain.count(t)) return true;
  static const std::set<std::string> steps = {"task:plough", "task:sow", "task:weed", "task:reap", "task:thresh", "task:tar", "task:stack", "task:other"};
  if (steps.count(t)) return true;
  return util::startsWith(t, "need:") && needIdFromName(t.substr(5)) >= 0;
}

// Calls fn for the name inside each {placeholder}; false if a brace is left open.
template <class Fn>
bool eachPlaceholder(const std::string& s, Fn fn) {
  for (size_t i = s.find('{'); i != std::string::npos; i = s.find('{', i + 1)) {
    const size_t e = s.find('}', i);
    if (e == std::string::npos) return false;
    fn(s.substr(i + 1, e - i - 1));
  }
  return true;
}

std::string withArticle(const std::string& noun) {
  const bool vowel = !noun.empty() && std::string("aeiou").find(noun[0]) != std::string::npos;
  return (vowel ? "an " : "a ") + noun;
}

std::string oneLine(const std::string& s) {  // text in the XML may be broken over several lines
  std::string o;
  for (char c : s) {
    const bool space = std::isspace((unsigned char)c) != 0;
    if (space && (o.empty() || o.back() == ' ')) continue;
    o += space ? ' ' : c;
  }
  return util::trim(o);
}

}  // namespace

bool Dialogue::load(const std::string& assetsDir, const Jobs& jobs, std::string& err, std::vector<std::string>* warnings) {
  sections_.clear();
  for (const std::string& path : util::listDir(util::pathJoin(assetsDir, "dialogue"), ".xml")) {
    xml::Node root;
    if (!xml::parseFile(path, root, err)) return false;
    auto fail = [&](int line, const std::string& what) {
      err = util::fmt("%s:%d: %s", path.c_str(), line, what.c_str());
      return false;
    };
    if (root.tag != "dialogue") return fail(root.line, "root element must be <dialogue>");
    for (auto* sec : root.childrenOf("section")) {
      const std::string id = sec->attr("id");
      auto known = knownSections().find(id);
      if (known == knownSections().end()) return fail(sec->line, "unknown section '" + id + "'");
      for (auto* ln : sec->childrenOf("line")) {
        DialogueLine l;
        l.text = oneLine(ln->text);
        if (l.text.empty()) return fail(ln->line, "empty line");
        l.priority = std::atoi(ln->attr("priority", "0").c_str());
        for (std::string t : util::split(ln->attr("if"), ' ')) {
          t = util::trim(t);
          if (t.empty()) continue;
          const bool wanted = t[0] != '!';
          if (!wanted) t.erase(0, 1);
          if (!knownTag(t)) return fail(ln->line, "unknown condition '" + t + "'");
          l.when.emplace_back(t, wanted);
        }
        for (std::string j : util::split(ln->attr("job"), ',')) {
          j = util::trim(j);
          if (j.empty()) continue;
          if (jobs.index(j) < 0 && warnings) warnings->push_back(util::fmt("%s:%d: unknown guild '%s'", path.c_str(), ln->line, j.c_str()));
          l.jobs.push_back(j);
        }
        std::string bad;
        const bool closed = eachPlaceholder(l.text, [&](const std::string& v) {
          const auto& own = known->second;
          if (std::find(kCommonVars.begin(), kCommonVars.end(), v) == kCommonVars.end() && std::find(own.begin(), own.end(), v) == own.end())
            bad = "{" + v + "} means nothing in section '" + id + "'";
          // not everybody makes something or owns a tool, so those lines have to ask first
          const std::string need = id != "work" ? "" : (v == "tool" ? "tool" : (v == "makes" || v == "price" ? "makes" : (v == "lacks" ? "no_materials" : "")));
          if (id == "family" && (v == "spouse" || v == "spouse_trade") &&
              std::none_of(l.when.begin(), l.when.end(), [](const auto& w) { return w.second && (w.first == "married" || (w.first == "widowed")); }))
            bad = "{" + v + "} needs if=\"married\" or if=\"widowed\"";
          if (!need.empty() && std::find(l.when.begin(), l.when.end(), std::make_pair(need, true)) == l.when.end())
            bad = "{" + v + "} needs if=\"" + need + "\"";
        });
        if (!closed) bad = "a { without a }";
        if (!bad.empty()) return fail(ln->line, bad);
        sections_[id].push_back(std::move(l));
      }
    }
  }
  for (auto& [id, vars] : knownSections()) {
    const auto& lines = section(id);
    if (std::none_of(lines.begin(), lines.end(), [](const DialogueLine& l) { return l.when.empty() && l.jobs.empty(); })) {
      err = "assets/dialogue: section '" + id + "' needs a line without conditions";
      return false;
    }
  }
  return true;
}

const std::vector<DialogueLine>& Dialogue::section(const std::string& id) const {
  static const std::vector<DialogueLine> none;
  auto it = sections_.find(id);
  return it == sections_.end() ? none : it->second;
}

std::string Dialogue::pick(const std::string& id, const TalkTags& tags, const std::string& job, uint64_t seed, std::set<std::string>* used) const {
  std::vector<const DialogueLine*> fits;
  auto collect = [&](bool fresh) {
    int top = -1000000;
    for (auto& l : section(id)) {
      if (!l.jobs.empty() && std::find(l.jobs.begin(), l.jobs.end(), job) == l.jobs.end()) continue;
      if (std::any_of(l.when.begin(), l.when.end(), [&](const auto& w) { return (tags.count(w.first) > 0) != w.second; })) continue;
      if (fresh && used && used->count(l.text)) continue;
      if (l.priority > top) top = l.priority, fits.clear();
      if (l.priority == top) fits.push_back(&l);
    }
  };
  collect(true);
  if (fits.empty()) collect(false);
  if (fits.empty()) return {};
  // the more a line asks for, the better it suits this villager
  uint64_t total = 0;
  auto weight = [](const DialogueLine& l) { return (uint64_t)(1 + 3 * (l.when.size() + (l.jobs.empty() ? 0 : 2))); };
  for (auto* l : fits) total += weight(*l);
  uint64_t r = hash64(seed) % total;
  const DialogueLine* chosen = fits.back();
  for (auto* l : fits) {
    if (r < weight(*l)) {
      chosen = l;
      break;
    }
    r -= weight(*l);
  }
  if (used) used->insert(chosen->text);
  return chosen->text;
}

std::string Dialogue::fill(const std::string& text, const TalkVars& vars) {
  std::string out;
  size_t at = 0;
  for (size_t i = text.find('{'); i != std::string::npos; i = text.find('{', at)) {
    const size_t e = text.find('}', i);
    if (e == std::string::npos) break;
    out += text.substr(at, i - at);
    auto it = vars.find(text.substr(i + 1, e - i - 1));
    if (it != vars.end()) {
      std::string v = it->second;
      // a name that opens a sentence gets a capital
      if (!v.empty() && (out.empty() || (out.size() >= 2 && out.back() == ' ' && std::string(".!?").find(out[out.size() - 2]) != std::string::npos)))
        v[0] = (char)std::toupper((unsigned char)v[0]);
      out += v;
    }
    at = e + 1;
  }
  return out + text.substr(at);
}

// ============================================================ who can be talked to

namespace {
// First guesses, meant to be tuned by playing.
constexpr float kTalkReach = 3.2f;         // metres
constexpr float kDirectDiscount = 0.9f;    // a villager's own wares cost less than at the stall, and they pay as much for materials
constexpr float kFoodMoney = 5.f;          // coins a villager keeps back when paying for something
constexpr int kErrandDays = 3;             // how long a villager waits for a favour
constexpr float kErrandStanding = 2.f;     // guild standing for helping a member of one's own guild
constexpr int kRumoursPerTalk = 3;
constexpr int kFriendFavours = 2;          // favours before a villager calls the player a friend
constexpr float kHungry = 45.f;
constexpr float kPrayersPaid = 5.f;       // as many prayers as anybody has said for themselves go into making peace
constexpr int kPrayersTake = 4;           // and the days that takes off a grudge
constexpr float kGift = 25.f;              // coins offered to a lord at a time
constexpr int kFreshNews = 4;              // days that the doings of the lord are talked about

std::string coins(float c) { return util::fmt("%.1f", c); }
}  // namespace

const Body* Sim::villagerInFront(const Crowd& crowd) const {
  const Player& pl = player;
  const int in = world.insideOf(pl.pos.x, pl.pos.y);
  const float fx = std::cos(pl.yaw), fy = std::sin(pl.yaw);
  const Body* best = nullptr;
  float bs = 1e30f;
  for (auto& b : crowd.bodies()) {
    if (b.lying || b.building != in || b.floor != pl.floor || !agents[(size_t)b.agent].alive || agents[(size_t)b.agent].inCombat) continue;
    const float d = dist(pl.pos, b.pos);
    if (d > kTalkReach) continue;
    const float along = d > 0.01f ? ((b.pos.x - pl.pos.x) * fx + (b.pos.y - pl.pos.y) * fy) / d : 1.f;
    if (along < 0.55f) continue;
    const float score = d + 3.f * (1.f - along);  // the one looked at rather than the one brushed past
    if (score < bs) bs = score, best = &b;
  }
  return best;
}

const Acquaintance& Sim::acquaintance(uint32_t agent) const {
  static const Acquaintance stranger;
  auto it = player.known.find(agent);
  return it == player.known.end() ? stranger : it->second;
}

// ============================================================ what a villager knows

TalkTags Sim::talkTags(const Agent& a, bool indoors) const {
  TalkTags t;
  const JobDef& jd = jobs.at(a.job);
  const Occupation& oc = jobs.occ(a.occ);
  const Settlement& s = world.settlements[a.settlement];
  t.insert(s.isCity ? "city" : (s.isPort ? "port" : "town"));
  const int h = hour();
  t.insert(isNight() ? "night" : (h < 11 ? "morning" : (h < 17 ? "day" : "evening")));
  if (season() == 3) t.insert("winter");
  t.insert(indoors ? "indoors" : "outdoors");
  const Acquaintance& ac = acquaintance(a.id);
  t.insert(ac.talks > 0 ? "known" : "stranger");
  if (ac.favours >= kFriendFavours) t.insert("friend");
  if (player.job == a.job) t.insert("guildmate");
  if (jd.underworld) t.insert("underworld");
  t.insert(inShift(a, h) ? "on_shift" : "off_shift");
  t.insert(std::string("at:") + workAtId(a.workAt));
  if (a.hallDay) t.insert("hall_day");
  if (const Task* task = taskOf(a)) {
    static const char* kStep[] = {"other", "plough", "sow", "weed", "reap", "thresh", "tar", "stack"};
    t.insert(std::string("task:") + kStep[task->step <= LS_stack ? (int)task->step : 0]);
  }
  if (a.boat >= 0) t.insert(roughSea(day()) ? "rough_sea" : "calm_sea");
  if (a.boat >= 0 && a.boat < (int)fishery.boats.size() && !fishery.boats[(size_t)a.boat].have) t.insert("no_boat");
  if (const Task* today = taskOf(a); today && tackle(a, *today) < 1.f) t.insert("poor_gear");
  if (oc.tool >= 0) t.insert("tool");
  if (oc.tool >= 0 && a.toolWear >= 0.85f) t.insert("worn_tool");
  if (clothes.inRags(*this, a)) t.insert("in_rags");
  if (a.secondHand) t.insert("second_hand");
  if (oc.oldClothes) t.insert("mends_clothes");
  if (oc.id == "papermaker") t.insert("papermaker");
  if (!oc.outputs.empty()) t.insert("makes");
  if (a.fetching && debts.roundOf((int)a.id)) t.insert("collecting");
  else if (expeditions.out(a)) t.insert(expeditions.of(a)->stage >= Expeditions::Party::Setting && expeditions.of(a)->stage < Expeditions::Party::Returning ? "camping" : "to_the_mountains");
  else if (const Goldfields::Company* c = gold.of(a)) t.insert(c->kind == Goldfields::Company::Scouts ? "scouting_gold" : c->camped() ? "gold_camp" : "gold_cart");
  else if (gold.mintingOf(a)) t.insert("at_the_mint");
  else if (gold.raidOf(a)) t.insert("rustling");
  else if (rustlers.guardOf(a)) t.insert("guarding");
  else if (rustlers.raidOf(a)) t.insert("rustling");
  else if (thefts.jobOf(a)) t.insert("stealing");
  else if (apprentices.away(a)) t.insert("apprenticed");
  else if (elders.meetingOf(a)) t.insert("gathering");
  else if (elders.helping(a)) t.insert("helping_build");
  else if (contracts.visitOf(a.person)) t.insert("signing");
  else if (a.fetching) t.insert(foraging.of(a) ? "foraging" : "fetching");
  if (std::any_of(gold.claims.begin(), gold.claims.end(), [&](const Goldfields::Claim& c) { return c.town == a.settlement && c.known == Goldfields::Claim::Gold; })) t.insert("gold_near");
  if (oc.digs)
    if (const float g = mines.grade(*this, a); g < 1.f) t.insert(g > 0.f ? "thin_seam" : "worked_out");
  if (oc.hunts && !hunting.text(a).empty()) t.insert("hunting");
  if (oc.collects) t.insert("collector");
  if (oc.shop) t.insert("outfitter");
  if (a.bespoke > 0.f && !a.fetching && !taskOf(a)) t.insert("bespoke");
  if (rustlers.robbed((int)a.id)) t.insert("robbed");
  if (oc.begs) t.insert("beggar");
  t.insert(a.drunk >= 40.f ? "drunk" : (a.drunk >= 20.f ? "merry" : "sober"));
  if (a.drink >= 0) t.insert("drinking");
  if (a.alcoholic) t.insert("alcoholic");
  if (coldAtHome(a)) t.insert("cold_home");
  if (season() == 3 && !hearths.sound(a.homeB)) t.insert("draughty_home");
  if (comforts.mourns(a.person)) t.insert("mourning");
  if (a.asks >= 0) t.insert("waiting");
  if (const Taverns::House* h = taverns.houseOf(a)) t.insert(h->keeper == (int)a.id ? "keeper" : "bartender");
  if (const Debts::Debt* d = debts.of(a.person)) t.insert(d->overdue > 0 ? "overdue" : "debt");
  if (debts.fellOn(a.person)) t.insert("fallen");
  if (const Grudges::Grudge* g = grudges.of(a.person)) {
    t.insert("grudge");
    if (g->over == Grudges::Theft && g->against != player.person) t.insert("grudge_theft");
  }
  if (grudges.bears(a.person, player.person)) {
    t.insert("grudge_you");
    if (grudges.all().at((uint64_t)a.person << 32 | player.person).over == Grudges::Theft) t.insert("saw_you_steal");
  }
  if (!lacks(a).empty()) t.insert("no_materials");
  if (!oc.outputs.empty() && !salaried(oc) && !econ.def(oc.outputs[0].res).service && daysIn(a, oc.outputs[0]) > 6.f) t.insert("unsold");
  if (a.rank >= 2) t.insert("master");
  const Person& self = families.person(a.person);
  t.insert(families.spouseOf(self.id) ? "married" : (self.spouse ? "widowed" : "single"));
  if (self.celibate) t.insert("vowed");
  if (families.spouseOf(self.id) == player.person) t.insert("our_marriage");
  if (self.father == player.person) t.insert("our_child");
  const float age = families.age(self.id);
  if (age < 25.f) t.insert("young");
  if (age >= 60.f) t.insert("old");
  const auto kids = families.childrenOf(self.id);
  if (!kids.empty()) t.insert("parent");
  if (kids.size() == 1) t.insert("one_child");
  if (families.person(self.mother).alive()) t.insert("mother");
  if (families.person(self.father).alive()) t.insert("father");
  if (!t.count("mother") && !t.count("father")) t.insert("orphan");
  const float days = foodDays(a.settlement);
  if (days < 15.f) t.insert("food:low");
  if (days > 35.f) t.insert("food:high");
  if (s.safety < 40.f) t.insert("order:low");
  if (s.safety > 75.f) t.insert("order:high");
  if (a.settlement < nobility.seats.size()) {
    const Nobility::Seat& seat = nobility.seats[a.settlement];
    if (nobility.isNoble(a)) t.insert("noble");
    else if (nobility.houseOf(*this, a) >= 0) t.insert("retainer");
    if (seat.ruler == (int)a.id) t.insert("ruler");
    if (seat.playerRules) t.insert("player_rules");
    else if (seat.ruler < 0) t.insert("no_lord");
    if (feuds.prisoner(a)) t.insert("captive");
    if (seat.captive) t.insert("lord_captive");
    if (feuds.warOf(a.settlement)) t.insert("war");
    if (seat.tax <= 0.02f * nobility.rules.taxLevel) t.insert("tax:low");
    if (seat.tax >= 0.045f * nobility.rules.taxLevel) t.insert("tax:high");
    if (seat.loyalty >= 66.f) t.insert("loyal");
    if (seat.loyalty < 42.f) t.insert("restless");
  }
  // the worst need of the lowest level of the hierarchy that is not met, as in sim/think.inl
  std::string need;
  for (auto& level : maslow.levels) {
    float worst = -1.f;
    for (auto& n : level.needs) {
      const int id = needIdFromName(n.id);
      if (id < 0) continue;
      const float v = needValue(a, (uint8_t)id), lack = n.deficit ? v - n.threshold : n.threshold - v;
      if (lack >= 0.f && lack > worst) worst = lack, need = n.id;
    }
    if (!need.empty()) break;
  }
  t.insert(need.empty() ? "content" : "need:" + need);
  return t;
}

TalkVars Sim::talkVars(const Agent& a) const {
  const JobDef& jd = jobs.at(a.job);
  const Occupation& oc = jobs.occ(a.occ);
  const std::string trade = util::lower(tradeOf(a));
  TalkVars v = {{"name", a.name}, {"trade", trade}, {"a_trade", withArticle(trade)}, {"guild", jd.guildName},
                {"town", world.settlements[a.settlement].name}, {"rank", util::lower(jd.guild.ranks[a.rank].name)},
                {"place", workPlaceText(a)}, {"doing", workText(a)}, {"days", util::fmt("%.0f", foodDays(a.settlement))}};
  if (a.settlement < nobility.seats.size()) {
    const Nobility::Seat& seat = nobility.seats[a.settlement];
    v["name"] = nobility.styled(*this, a);
    v["lord"] = seat.ruler >= 0 ? nobility.styled(*this, agents[(size_t)seat.ruler]) : (seat.playerRules ? "you" : "nobody");
    v["house"] = nobility.houses[(size_t)seat.house].name;
    v["tax"] = Nobility::perHundred(seat.tax);
  }
  if (const Debts::Debt* d = debts.of(a.person)) v["owes"] = util::fmt("%.0f", std::ceil(d->left));
  if (const Debts::Fallen* f = debts.fellOn(a.person)) v["was"] = withArticle(util::lower(jobs.occ(f->trade).name));
  if (const Grudges::Grudge* g = grudges.of(a.person)) v["foe"] = g->against == player.person ? std::string("you") : families.person(g->against).name(), v["over"] = Grudges::overText(g->over);
  if (oc.tool >= 0) v["tool"] = util::lower(econ.def(oc.tool).item);
  if (const std::string l = lacks(a); !l.empty()) v["lacks"] = l;
  if (!oc.outputs.empty()) {
    const int makes = oc.outputs[0].choice(oc.outputs[0].picks ? madeOf(a) : 0).first;
    v["makes"] = util::lower(econ.def(makes).name);
    v["price"] = coins(priceOf(a.settlement, makes));
  }
  return v;
}

std::string Sim::talkLine(Conversation& c, const std::string& section, const TalkVars& extra, const TalkTags& also) const {
  const Agent& a = agents[c.agent];
  TalkTags tags = talkTags(a, c.indoors);
  tags.insert(also.begin(), also.end());
  TalkVars vars = talkVars(a);
  for (auto& [k, v] : extra) vars[k] = v;
  uint64_t seed = hash2((int)a.id, day() * 64 + c.turn, world.params.seed);
  for (char ch : section) seed = seed * 131u + (uint64_t)ch;
  return Dialogue::fill(dialogue.pick(section, tags, jobs.at(a.job).id, seed, &c.used), vars);
}

// What they say about their own: husband or wife, children, parents.
std::string Sim::familyTalk(Conversation& c) const {
  const Person& p = families.person(agents[c.agent].person);
  auto list = [&](const std::vector<PersonId>& ids, bool ages) {
    std::string s;
    for (size_t i = 0; i < ids.size(); ++i) {
      if (i) s += i + 1 == ids.size() ? " and " : ", ";
      const int years = (int)families.age(ids[i]);
      s += families.person(ids[i]).first;
      if (ages) s += years < 1 ? ", who is not a year old" : util::fmt(", who is %d", years);
      if (ages && i + 2 < ids.size()) s += ";";
    }
    return s;
  };
  TalkVars v = {{"age", util::fmt("%d", (int)families.age(p.id))}};
  if (const Person& s = families.person(p.spouse); s.id) {
    v["spouse"] = s.first;
    v["spouse_trade"] = s.trade >= 0 ? withArticle(util::lower(jobs.occ(s.trade).name)) : "still without a trade";
  }
  std::string out = p.spouse == player.person ? talkLine(c, "family_ours", {{"age", v["age"]}}) : talkLine(c, "family", v);
  const auto kids = families.childrenOf(p.id);
  if (!kids.empty()) out += " " + talkLine(c, "family_children", {{"children", list(kids, kids.size() <= 3)}});
  std::vector<PersonId> parents;
  for (PersonId q : {p.mother, p.father})
    if (families.person(q).alive()) parents.push_back(q);
  if (parents.empty() ? families.age(p.id) < 45.f : kids.size() < 3) out += " " + talkLine(c, "family_parents", {{"parents", list(parents, false)}});
  if (const auto theirs = pets.of(p.id); !theirs.empty()) out += " " + talkLine(c, "family_pets", {{"pet", theirs[0]->name}, {"pet_kind", petKindName(theirs[0]->kind)}});
  return out;
}

// Everything a rumour says is true at the moment it is told.
std::string Sim::rumour(Conversation& c) const {
  const Agent& a = agents[c.agent];
  const Settlement& s = world.settlements[a.settlement];
  struct Fact {
    std::string section;
    TalkVars vars;
    TalkTags tags;
  };
  std::vector<Fact> facts;
  int dear = -1, bargain = -1, where = -1;
  float dearMul = 1.25f, gain = 1.3f;
  for (int r = 0; r < econ.count(); ++r) {
    if (econ.def(r).service) continue;
    const float mul = s.priceMul[(size_t)r];
    if (mul > dearMul) dearMul = mul, dear = r;
    for (auto& o : world.settlements) {
      if (o.id == s.id || o.marketStock[(size_t)r] < 5.f || priceOf(s.id, r) < 2.f) continue;
      const float ratio = priceOf(s.id, r) / std::max(0.01f, priceOf(o.id, r));
      if (ratio > gain) gain = ratio, bargain = r, where = o.id;
    }
  }
  if (dear >= 0) facts.push_back({"rumour_shortage", {{"ware", util::lower(econ.def(dear).name)}, {"price", coins(priceOf(s.id, dear))}}, {}});
  if (bargain >= 0)
    facts.push_back({"rumour_bargain", {{"ware", util::lower(econ.def(bargain).name)}, {"price", coins(priceOf(s.id, bargain))},
                                        {"other_town", world.settlements[(size_t)where].name}, {"other_price", coins(priceOf(where, bargain))}}, {}});
  const size_t n = agents.size(), start = (size_t)(hash2((int)a.id, day(), 515u) % n);
  int told = 0;
  for (size_t i = 0; i < n && told < 2; ++i) {
    const Agent& o = agents[(start + i) % n];
    if (!o.alive || o.id == a.id || o.settlement != a.settlement || !acquainted(a, o)) continue;
    const char* why = o.health < 50.f ? "other:health" : (o.hunger >= 70.f ? "other:hunger" : (jobs.occ(o.occ).tool >= 0 && o.toolWear >= 1.f ? "other:tool" : nullptr));
    if (!why) continue;
    const Occupation& oo = jobs.occ(o.occ);
    facts.push_back({"rumour_neighbour", {{"other", o.name}, {"other_trade", util::lower(oo.name)}, {"other_place", workPlaceText(o)}}, {why}});
    ++told;
  }
  int weddings = 0, births = 0, deaths = 0;  // family news of the last days, the latest first
  for (size_t i = families.recentNews().size(); i-- > 0;) {
    const FamilyNews& news = families.recentNews()[i];
    const Person &w = families.person(news.who), &o = families.person(news.other);
    if (news.town != s.id || news.who == a.person || news.other == a.person || news.day < day() - 4) continue;
    if (news.kind == FamilyNews::Wedding && !weddings++)
      facts.push_back({"rumour_wedding", {{"groom", w.name()}, {"bride", o.first + " " + o.maiden}}, {}});
    if (news.kind == FamilyNews::Birth && w.alive() && !births++)
      facts.push_back({"rumour_birth", {{"mother", o.name()}, {"father", families.person(w.father).first}, {"child", w.first}}, {}});
    if (news.kind == FamilyNews::Death && families.age(news.who) >= families.rules.grown && !deaths++)
      facts.push_back({"rumour_death", {{"dead", w.name()}, {"years", util::fmt("%d", (int)families.age(news.who))}, {"cause", deathCauseText(w.cause)}}, {}});
  }
  for (size_t i = nobility.news.size(); i-- > 0;) {  // the latest doings of the lord of the town
    const Nobility::News& w = nobility.news[i];
    if (minute_ - w.minute > kFreshNews * kMinutesPerDay) break;
    if (w.seat != a.settlement) continue;
    facts.push_back({"rumour_ruler", {{"news", w.text}}, {}});
    break;
  }
  int lots = 0;
  for (size_t i = planning.works.size(); i-- > 0 && lots < 2;) {  // what is going up in town, the latest first
    const Planning::Works& k = planning.works[i];
    if (k.town != s.id || k.stage == Planning::Asked || (k.stage == Planning::Standing && day() - k.finished > kFreshNews)) continue;
    facts.push_back({k.stage == Planning::Standing ? "rumour_built" : "rumour_works", {{"building", withArticle(util::lower(k.name))}, {"client", planning.clientName(*this, k)}}, {}});
    ++lots;
  }
  for (size_t i = debts.fallen.size(); i-- > 0;) {  // the last to lose house and trade
    const Debts::Fallen& f = debts.fallen[i];
    const Person& p = families.person(f.who);
    if (p.town != s.id || f.who == a.person || day() - f.day > kFreshNews) continue;
    facts.push_back({"rumour_fallen", {{"other", p.name()}, {"other_was", util::lower(jobs.occ(f.trade).name)}}, {}});
    break;
  }
  const Grudges::Grudge* latest = nullptr;  // who in town is not talking to whom
  for (auto& [id, g] : grudges.all())
    if (g.who != a.person && g.against != a.person && g.against != player.person && families.person(g.who).town == s.id && day() - g.since <= kFreshNews && (!latest || hash2((int)g.who, (int)a.id, 81u) < hash2((int)latest->who, (int)a.id, 81u))) latest = &g;
  if (latest) facts.push_back({"rumour_grudge", {{"other", families.person(latest->who).name()}, {"foe", families.person(latest->against).name()}, {"over", Grudges::overText(latest->over)}}, latest->over == Grudges::Theft ? TalkTags{"over_theft"} : TalkTags{}});
  facts.push_back({"rumour_food", {}, {}});
  facts.push_back({"rumour_order", {}, {}});
  // the last few things told of beasts and other folks go round before anything else
  const size_t T = tidings.size();
  for (size_t i = 0; i < std::min<size_t>(2, T); ++i)
    facts.insert(facts.begin() + (std::ptrdiff_t)(hash2((int)a.id, (int)i, (uint64_t)day()) % (facts.size() + 1)),
                 {"rumour_beasts", {{"tiding", tidings[T - 1 - (hash2((int)a.id, day(), 77u) + i) % std::min<size_t>(6, T)]}}, {}});
  if (c.rumours >= std::min(kRumoursPerTalk, (int)facts.size())) return talkLine(c, "rumour_none");
  const Fact& f = facts[(hash2((int)a.id, day(), 919u) + (uint64_t)c.rumours) % facts.size()];
  ++c.rumours;
  return talkLine(c, f.section, f.vars, f.tags);
}

// ============================================================ errands

// What this villager would ask for today: something they lack themselves, or word to be carried to a friend.
Errand Sim::errandFrom(const Agent& a) const {
  Errand e;
  if (acquaintance(a.id).lastErrandDay == day() || player.settlement != a.settlement) return e;
  const Settlement& s = world.settlements[a.settlement];
  const Occupation& oc = jobs.occ(a.occ);
  e.giver = e.target = a.id;
  e.due = minute_ + kErrandDays * kMinutesPerDay;
  auto affordable = [&](float reward) {
    e.reward = std::round(reward);
    return a.coin >= e.reward;
  };
  if (a.hunger >= kHungry) {
    float cheapest = 1e30f;
    for (int f : econ.foods())
      if (!econ.def(f).raw && s.marketStock[(size_t)f] >= 1.f) cheapest = std::min(cheapest, priceOf(s.id, f));
    e.kind = Errand::Meal;
    if (cheapest < 1e29f && affordable(cheapest + 3.f)) return e;
  }
  auto fetch = [&](int res) {
    e.kind = Errand::Ware;
    e.res = res;
    const float price = priceOf(s.id, res);
    return !econ.def(res).service && s.marketStock[(size_t)res] >= 1.f && affordable(price * 1.15f + 3.f);
  };
  if (oc.tool >= 0 && oc.tool != econ.horses && a.toolWear >= 0.85f && fetch(kindFor(a, oc.tool, a.coin))) return e;
  const size_t W = std::min(econ.wants().size(), a.wear.size());
  for (size_t i = 0; i < W; ++i) {
    const size_t k = (i + (size_t)hash2((int)a.id, day(), 33u)) % W;
    if (a.wear[k] == 0 && fetch(kindFor(a, econ.wants()[k]))) return e;
  }
  e.kind = Errand::Message;
  e.res = -1;
  const size_t n = agents.size(), start = (size_t)(hash2((int)a.id, day(), 71u) % n);
  if (hash2((int)a.id, day(), 72u) % 10u < 7u)  // some have nothing to say to anybody today
    for (size_t i = 0; i < n; ++i) {
      const Agent& o = agents[(start + i) % n];
      if (!o.alive || o.id == a.id || o.settlement != a.settlement || o.homeB == a.homeB || o.travelPhase != 0 || !acquainted(a, o)) continue;
      e.target = o.id;
      if (affordable(3.f + std::min(6.f, dist({a.x, a.y}, {o.x, o.y}) / 60.f))) return e;
      break;
    }
  return Errand{};
}

bool Sim::errandReady(uint32_t agent) const {
  const Errand& e = player.errand;
  if (e.kind == Errand::None || e.target != agent) return false;
  if (e.kind == Errand::Ware) return e.res >= 0 && (size_t)e.res < player.goods.size() && player.goods[(size_t)e.res] > 0;
  return e.kind == Errand::Message || player.meals > 0;
}

std::string Sim::errandText() const {
  const Errand& e = player.errand;
  if (e.kind == Errand::None || e.target >= agents.size()) return {};
  const Agent& to = agents[e.target];
  if (e.kind == Errand::Message) return util::fmt("Carry word from %s to %s", agents[e.giver].name.c_str(), to.name.c_str());
  return util::fmt("Bring %s to %s", e.kind == Errand::Meal ? "a meal" : ("1 " + util::lower(econ.def(e.res).name)).c_str(), to.name.c_str());
}

// The coins set aside go back to whoever offered them.
void Sim::dropErrand() {
  if (player.errand.kind != Errand::None && player.errand.giver < agents.size()) agents[player.errand.giver].coin += player.errand.reward;
  player.errand = Errand{};
}

bool Sim::errandLapsed(std::string* msg) {
  const Errand& e = player.errand;
  if (e.kind == Errand::None) return false;
  const bool gone = !agents[e.target].alive;
  if (!gone && minute_ <= e.due) return false;
  if (msg) *msg = gone ? agents[e.target].name + " has died. There is nobody left to do the favour for."
                       : agents[e.giver].name + " has stopped waiting for your favour.";
  dropErrand();
  return true;
}

// ============================================================ the conversation

bool Sim::startTalk(const Body& who, Conversation& c) {
  c = Conversation{};
  if (who.agent < 0 || (size_t)who.agent >= agents.size()) return false;
  const uint32_t agent = (uint32_t)who.agent;
  Agent& a = agents[agent];
  if (!a.alive || who.lying || who.floor != player.floor || dist(player.pos, who.pos) > kTalkReach + 0.5f) return false;
  errandLapsed(nullptr);
  c.open = true;
  c.agent = agent;
  c.indoors = who.building >= 0;
  // Stop and turn to the player: Sim::act holds the agent until chatUntil, and Crowd its body.
  a.chatUntil = minute_ + 2;
  a.chatWith = 0;
  a.chatYaw = a.yaw = std::atan2(player.pos.y - who.pos.y, player.pos.x - who.pos.x);
  c.log.push_back({false, talkLine(c, "greeting")});
  Acquaintance& ac = player.known[agent];
  if (ac.lastTalkDay != day()) a.belonging = std::min(100.f, a.belonging + 3.5f);  // as a chat with a neighbour
  ac.lastTalkDay = day();
  ++ac.talks;
  talkOptions(c);
  return true;
}

void Sim::endTalk(Conversation& c) {
  if (c.open && c.agent < agents.size()) agents[c.agent].chatUntil = std::min(agents[c.agent].chatUntil, minute_ + 1);
  c.open = false;
}

void Sim::talkOptions(Conversation& c) const {
  const Agent& a = agents[c.agent];
  const Occupation& oc = jobs.occ(a.occ);
  const Settlement& s = world.settlements[a.settlement];
  const bool here = player.settlement == a.settlement;  // wares are kept in the town they live in
  std::vector<TalkOption> trade;
  if (here) {
    auto each = [&](const std::vector<Recipe::Item>& items, auto&& with) {
      for (auto& i : items)
        for (int k = 0; k < (i.picks ? oc.choices : 1); ++k) with(i.choice(k).first);
    };
    each(oc.outputs, [&](int res) {
      if (econ.def(res).service) return;
      const float price = priceOf(s.id, res) * kDirectDiscount;
      const bool stock = stored(a, res) >= 1.f || s.marketStock[(size_t)res] >= 1.f;
      trade.push_back({TalkAct::Buy, util::fmt("Buy 1 %s for %s coins%s", util::lower(econ.def(res).name).c_str(), coins(price).c_str(), stock ? "" : " (none left)"),
                       res, stock && player.coin >= price});
    });
    each(oc.inputs, [&](int res) {
      if (econ.def(res).service || econ.def(res).food) return;
      const float price = priceOf(s.id, res) * kDirectDiscount;
      const int have = (size_t)res < player.goods.size() ? player.goods[(size_t)res] : 0;
      trade.push_back({TalkAct::Sell, util::fmt("Sell 1 %s for %s coins (you have %d)", util::lower(econ.def(res).name).c_str(), coins(price).c_str(), have),
                       res, have > 0 && a.coin >= price + kFoodMoney});
    });
  }
  if (here)
    for (size_t i = 0; i < player.taken.size() && trade.size() < 8; ++i) {  // more when those are sold
      const belongings::Taken& t = player.taken[i];
      if (!thefts.canFence(*this, a, t)) continue;
      const float pay = thefts.fencePays(*this, a, s.id, t.ware);
      trade.push_back({TalkAct::Fence, util::fmt("Sell the stolen %s for %s coins", util::lower(t.name).c_str(), coins(pay).c_str()), t.ware.res, pay > 0.f, (int)i});
    }
  c.options.clear();
  auto add = [&](TalkAct act, const std::string& text) { c.options.push_back({act, text, -1, true}); };
  if (c.page == Conversation::Page::Trade) {
    c.options = trade;
    add(TalkAct::Back, "Let us talk of something else");
    return;
  }
  if (c.page == Conversation::Page::Offer) {
    add(TalkAct::Accept, util::fmt("I will do it for %.0f coins", c.offer.reward));
    add(TalkAct::Decline, "Not today");
    return;
  }
  if (c.page == Conversation::Page::Petition) {
    const Nobility::Seat& seat = nobility.seats[a.settlement];
    add(TalkAct::AskTax, "The taxes are too heavy");
    c.options.back().enabled = seat.tax > nobility.rules.taxMin + 1e-4f;
    add(TalkAct::AskAlms, "The poor need help");
    add(TalkAct::AskWatch, "The streets are not safe");
    add(TalkAct::AskFeast, "People would love a feast");
    if (player.nobleOf < 0) {
      add(TalkAct::AskNobility, util::fmt("I would join your house (%.0f coins)", Nobility::kNobleGift));
      c.options.back().enabled = player.coin >= Nobility::kNobleGift;
    }
    add(TalkAct::Gift, util::fmt("Accept %.0f coins for your house", kGift));
    c.options.back().enabled = player.coin >= kGift;
    add(TalkAct::Back, "That is all I came to ask");
    return;
  }
  const Errand& e = player.errand;
  if (errandReady(a.id))
    add(TalkAct::Deliver, e.kind == Errand::Message ? "I have word from " + agents[e.giver].name
                                                    : "I have brought the " + (e.kind == Errand::Meal ? std::string("meal") : util::lower(econ.def(e.res).name)) + " you asked for");
  add(TalkAct::Work, "What do you do?");
  add(TalkAct::Needs, "How are you faring?");
  // what one asks after that takes its place in the list, which has no room to grow
  if (c.askedFamily && families.spouseOf(a.person) == player.person) {
    add(TalkAct::Supper, "Let us eat together");
    c.options.back().enabled = here && a.larder >= 1.f && player.hunger >= 12.f;
  } else if (c.askedFamily && playerMayCourt(a)) {
    add(TalkAct::Propose, "Will you marry me?");
  } else {
    add(TalkAct::Family, "Tell me about your family");
  }
  add(TalkAct::Town, "Tell me about " + s.name);
  if (nobility.seatOf((int)a.id) >= 0 && !feuds.prisoner(a)) add(TalkAct::Petition, "I have something to ask of you");
  else if (const Grudges::Grudge* g = prayersFor(a)) {
    const float price = prayerPrice(a.settlement);
    add(TalkAct::Prayers, util::fmt("Pray with %s, who bears me a grudge (%.0f coins)", families.person(g->who).name().c_str(), price));
    c.options.back().enabled = here && player.coin >= price && g->soothed != day();
  } else if (a.settlement < nobility.seats.size()) add(TalkAct::Ruler, "Who rules here?");
  add(TalkAct::Rumour, "Heard any rumours?");
  if (!trade.empty()) add(TalkAct::Trade, "Let us trade");
  if (e.kind == Errand::None) add(TalkAct::AskErrand, "Do you need a hand with anything?");
  else if (e.giver == a.id) add(TalkAct::Abandon, "I cannot do that favour after all");
  add(TalkAct::Farewell, "Farewell");
}

const Grudges::Grudge* Sim::prayersFor(const Agent& a) const {
  const int prayers = econ.index("prayers");
  const auto& out = jobs.occ(a.occ).outputs;
  if (prayers < 0 || std::none_of(out.begin(), out.end(), [&](const Recipe::Item& o) { return o.res == prayers; })) return nullptr;
  const Grudges::Grudge* g = grudges.against(*this, player.person, a.settlement);
  return g && g->who != a.person ? g : nullptr;
}

float Sim::prayerPrice(int town) const { return std::ceil(kPrayersPaid * priceOf(town, econ.index("prayers"))); }

void Sim::talkChoose(Conversation& c, size_t option) {
  if (!c.open || option >= c.options.size() || !c.options[option].enabled) return;
  const TalkOption o = c.options[option];
  Agent& a = agents[c.agent];
  Settlement& s = world.settlements[a.settlement];
  ++c.turn;
  c.log.push_back({true, o.text});
  auto say = [&](const std::string& t) { c.log.push_back({false, t}); };
  const std::string ware = o.res >= 0 ? util::lower(econ.def(o.res).name) : "";
  if ((o.act == TalkAct::Trade || o.act == TalkAct::AskErrand || o.act == TalkAct::Propose) &&
      grudges.refuses(a.person, player.person, o.act == TalkAct::Trade ? Grudges::Goods : o.act == TalkAct::Propose ? Grudges::Marriage : Grudges::Talking)) {
    say(talkLine(c, "refused"));
    talkOptions(c);
    return;
  }
  switch (o.act) {
    case TalkAct::Work: say(talkLine(c, "work")); break;
    case TalkAct::Needs: say(talkLine(c, "needs")); break;
    case TalkAct::Family:
      c.askedFamily = true;
      say(familyTalk(c));
      break;
    case TalkAct::Propose:
      switch (playerPropose(a.id)) {
        case Courted::Yes: say(talkLine(c, "propose_yes")); break;
        case Courted::No: say(talkLine(c, "propose_no")); break;
        case Courted::TooSoon: say(talkLine(c, "propose_soon")); break;
        case Courted::TooOld: say(talkLine(c, "propose_age")); break;
        case Courted::TooHigh: say(talkLine(c, "propose_rank", {{"house", nobility.houses[(size_t)families.person(a.person).house].name}})); break;
        case Courted::NoMoney: say(talkLine(c, "propose_poor")); break;
      }
      c.askedFamily = families.spouseOf(a.person) == player.person;
      break;
    case TalkAct::Supper:
      a.larder -= 1.f;
      a.belonging = std::min(100.f, a.belonging + 6.f);
      player.hunger = std::max(0.f, player.hunger - econ.hungerPerMeal);
      say(talkLine(c, "supper"));
      break;
    case TalkAct::Town: say(talkLine(c, "town")); break;
    case TalkAct::Rumour: say(rumour(c)); break;
    case TalkAct::Ruler: say(talkLine(c, "ruler")); break;
    case TalkAct::Prayers: {
      const Grudges::Grudge* g = prayersFor(a);
      const float price = prayerPrice(a.settlement);
      if (!g || player.coin < price) break;
      const std::string other = families.person(g->who).name();
      if (!grudges.soothe(g->who, player.person, day(), kPrayersTake)) break;
      player.coin -= price, a.coin += price, a.earned += price;
      sales.sold(*this, a, econ.index("prayers"), kPrayersPaid, price, Sales::Someone, player.person);
      say(talkLine(c, "prayed_over", {{"other", other}}));
      break;
    }
    case TalkAct::Petition:
      c.page = Conversation::Page::Petition;
      say(talkLine(c, "petition"));
      break;
    case TalkAct::AskTax: case TalkAct::AskAlms: case TalkAct::AskWatch: case TalkAct::AskFeast: {
      struct Ask { TalkAct act; Nobility::Plea plea; const char* granted; };
      static const Ask kAsks[] = {{TalkAct::AskTax, Nobility::Plea::LowerTax, "petition_tax"}, {TalkAct::AskAlms, Nobility::Plea::Alms, "petition_alms"},
                                  {TalkAct::AskWatch, Nobility::Plea::Watch, "petition_watch"}, {TalkAct::AskFeast, Nobility::Plea::Feast, "petition_feast"}};
      for (const Ask& k : kAsks) {
        if (k.act != o.act) continue;
        const Nobility::Answer said = nobility.plead(*this, a.settlement, k.plea);
        say(talkLine(c, said == Nobility::Answer::Yes ? k.granted : (said == Nobility::Answer::NotAgain ? "petition_again" : (said == Nobility::Answer::NoMoney ? "petition_poor" : "petition_refused"))));
      }
      break;
    }
    case TalkAct::AskNobility:
      say(talkLine(c, nobility.plead(*this, a.settlement, Nobility::Plea::Nobility) == Nobility::Answer::Yes ? "petition_noble" : "petition_not_noble"));
      break;
    case TalkAct::Gift:
      if (nobility.give(*this, a.settlement, kGift)) say(talkLine(c, "petition_gift"));
      break;
    case TalkAct::Trade:
      c.page = Conversation::Page::Trade;
      say(talkLine(c, "trade_open"));
      break;
    case TalkAct::Buy: {
      const float price = priceOf(s.id, o.res) * kDirectDiscount;
      const bool own = stored(a, o.res) >= 1.f;  // from their own store, or their stall at the market
      if ((!own && s.marketStock[(size_t)o.res] < 1.f) || player.coin < price) break;
      if (own) stow(a, o.res, -1.f);
      else s.marketStock[(size_t)o.res] -= 1.f;
      s.demandToday[(size_t)o.res] += 1.f;
      player.coin -= price;
      a.coin += price, a.earned += price;
      sales.sold(*this, a, o.res, 1.f, price, Sales::Someone, player.person);
      if (econ.def(o.res).food) player.meals += 1;
      else player.goods[(size_t)o.res] += 1;
      say(talkLine(c, "trade_bought", {{"ware", ware}, {"price", coins(price)}}));
      break;
    }
    case TalkAct::Sell: {
      const float price = priceOf(s.id, o.res) * kDirectDiscount;
      if (player.goods[(size_t)o.res] < 1 || a.coin < price + kFoodMoney) break;
      player.goods[(size_t)o.res] -= 1;
      if (salaried(jobs.occ(a.occ))) s.marketStock[(size_t)o.res] += 1.f;
      else stow(a, o.res, 1.f);
      s.supplyToday[(size_t)o.res] += 1.f;
      player.coin += price;
      a.coin -= price, a.earned -= price;
      say(talkLine(c, "trade_sold", {{"ware", ware}, {"price", coins(price)}}));
      break;
    }
    case TalkAct::Fence:
      if (const float pay = thefts.sellToFence(*this, (int)a.id, (size_t)o.taken); pay >= 0.f) say(talkLine(c, "trade_sold", {{"ware", ware}, {"price", coins(pay)}}));
      break;
    case TalkAct::AskErrand: {
      c.offer = errandFrom(a);
      if (c.offer.kind == Errand::None) {
        say(talkLine(c, "errand_none"));
        break;
      }
      c.page = Conversation::Page::Offer;
      const Agent& to = agents[c.offer.target];
      const Occupation& oo = jobs.occ(to.occ);
      TalkVars v = {{"reward", util::fmt("%.0f", c.offer.reward)}, {"other", to.name}, {"other_trade", util::lower(oo.name)}, {"other_place", workPlaceText(to)}};
      if (c.offer.res >= 0) v["ware"] = util::lower(econ.def(c.offer.res).name);
      say(talkLine(c, c.offer.kind == Errand::Meal ? "errand_meal" : (c.offer.kind == Errand::Ware ? "errand_ware" : "errand_message"), v));
      break;
    }
    case TalkAct::Accept:
      c.page = Conversation::Page::Topics;
      if (player.errand.kind != Errand::None || a.coin < c.offer.reward) break;
      a.coin -= c.offer.reward;
      player.errand = c.offer;
      player.known[a.id].lastErrandDay = day();
      say(talkLine(c, "errand_accepted"));
      break;
    case TalkAct::Decline:
      c.page = Conversation::Page::Topics;
      say(talkLine(c, "errand_declined"));
      break;
    case TalkAct::Deliver: {
      if (!errandReady(a.id)) break;
      const Errand e = player.errand;
      if (e.kind == Errand::Meal) {
        player.meals -= 1;
        a.hunger = std::max(0.f, a.hunger - econ.hungerPerMeal);
      } else if (e.kind == Errand::Ware) {
        player.goods[(size_t)e.res] -= 1;
        if (econ.sameItem(jobs.occ(a.occ).tool, e.res)) a.toolWear = 0.f, a.toolAsked = false;
        for (size_t k = 0; k < econ.wants().size() && k < a.wear.size(); ++k)
          if (econ.wants()[k] == econ.base(e.res)) clothes.renew(*this, a, k, false), giveKind(a, k, e.res);
      }
      player.coin += e.reward;
      player.known[e.giver].favours += 1;
      agents[e.giver].belonging = std::min(100.f, agents[e.giver].belonging + 8.f);
      if (player.job >= 0 && player.job == agents[e.giver].job) player.standing += kErrandStanding;
      player.errand = Errand{};
      const TalkVars v = {{"reward", util::fmt("%.0f", e.reward)}, {"giver", agents[e.giver].name}};
      say(talkLine(c, e.kind == Errand::Message ? "message_received" : "errand_done", v));
      break;
    }
    case TalkAct::Abandon:
      dropErrand();
      say(talkLine(c, "errand_abandoned"));
      break;
    case TalkAct::Back: c.page = Conversation::Page::Topics; break;
    case TalkAct::Farewell:
      say(talkLine(c, "farewell"));
      endTalk(c);
      return;
  }
  talkOptions(c);
}
