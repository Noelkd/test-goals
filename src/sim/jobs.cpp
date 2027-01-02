#include "sim/jobs.h"

#include <algorithm>
#include <tuple>
#include <cctype>
#include <cstdlib>
#include <unordered_map>

#include "core/util.h"
#include "core/xml.h"
#include "sim/economy.h"
#include "sim/livestock.h"

const StructureDef* JobDef::structure(const std::string& sid) const {
  for (auto& s : structures)
    if (s.id == sid) return &s;
  return nullptr;
}
const Recipe* JobDef::recipe(const std::string& rid) const {
  for (auto& r : recipes)
    if (r.id == rid) return &r;
  return nullptr;
}
const StructureDef* JobDef::guildHall() const {
  for (auto& s : structures)
    if (s.guildHall) return &s;
  return nullptr;
}
const BoardPosting* JobDef::posting(const std::string& pid) const {
  for (auto& p : board)
    if (p.id == pid) return &p;
  return nullptr;
}

int Jobs::index(std::string_view id) const {
  for (size_t i = 0; i < jobs.size(); ++i)
    if (jobs[i].id == id) return (int)i;
  return -1;
}

const char* workAtText(uint8_t at) {
  static const char* n[AT_COUNT] = {"in the workshop", "at home", "by the water", "in the woods", "at the market",
                                    "in the streets", "at the tavern", "at the temple", "at the healer's", "at the guild hall",
                                    "at the town gate", "on the road", "out in the wilds", "from door to door", "in one of the big houses", "in the churchyard", "at the bedside of the sick", "before a crowd in the streets"};
  return at < AT_COUNT ? n[at] : "?";
}

static const char* const kAt[AT_COUNT] = {"workshop", "home", "water", "forest", "market", "street", "tavern", "temple", "healer", "hall",
                                          "gate", "road", "wilds", "doors", "household", "churchyard", "patients", "stage"};
const char* workAtId(uint8_t at) { return at < AT_COUNT ? kAt[at] : "?"; }

const std::string& Jobs::likeOf(const std::string& structureId) const {
  static const std::string none;
  const auto it = like_.find(structureId);
  return it == like_.end() ? none : it->second;
}

int Jobs::siteOf(const std::string& structureId) const {
  for (size_t i = 0; i < sites.size(); ++i)
    if (sites[i].id == structureId) return (int)i;
  const std::string& like = likeOf(structureId);
  for (size_t i = 0; i < sites.size() && !like.empty(); ++i)
    if (sites[i].id == like) return (int)i;
  return -1;
}

// Turns the building ids written with trades and tasks into Jobs::sites, once every guild is loaded.
bool Jobs::findSites(std::string& err) {
  sites.clear();
  like_.clear();
  for (auto& j : jobs)
    for (auto& st : j.structures)
      if (!st.like.empty()) like_[st.id] = st.like;
  auto find = [&](const std::string& id, int guild) {
    for (size_t i = 0; i < sites.size(); ++i)
      if (sites[i].id == id) return (int)i;
    static const std::pair<const char*, const char*> kPublic[] = {
        {"tavern", "at the tavern"}, {"temple", "at the temple"}, {"healer", "at the healer's"}, {"well", "at the well"}, {"dock", "on the dock"}};
    for (auto& [name, said] : kPublic)
      if (id == name) return sites.push_back({id, said}), (int)sites.size() - 1;
    for (int k = -1; k < (int)jobs.size(); ++k) {  // their own guild's first
      const int g = k < 0 ? guild : k;
      for (size_t s = 0; s < jobs[(size_t)g].structures.size(); ++s)
        if (jobs[(size_t)g].structures[s].id == id) return sites.push_back({id, jobs[(size_t)g].structures[s].said, g, (int)s}), (int)sites.size() - 1;
    }
    return -1;
  };
  auto read = [&](const std::string& spec, int guild, const std::string& who, std::vector<int>& out) {
    out.clear();
    for (auto& part : util::split(spec, ',')) {
      const std::string id = util::trim(part);
      if (id.empty()) continue;
      const int s = find(id, guild);
      if (s < 0) return err = who + " works at site=\"" + id + "\", which no guild has as a structure", false;
      out.push_back(s);
    }
    return true;
  };
  for (auto& o : occs) {
    // a workshop trade that names no building works in the first one its guild has
    if (o.siteSpec.empty() && o.at == AT_workshop && !jobs[(size_t)o.guild].structures.empty()) o.siteSpec = jobs[(size_t)o.guild].structures[0].id;
    if (!read(o.siteSpec, o.guild, "occupation " + o.id, o.sites)) return false;
    for (auto& t : o.tasks)
      if (!read(t.siteSpec, o.guild, "task '" + t.id + "' of " + o.id, t.place.sites)) return false;
  }
  return true;
}

static std::string lowered(std::string_view s) {
  std::string o(s);
  for (char& c : o) c = (char)std::tolower((unsigned char)c);
  return o;
}

int Jobs::begging() const {
  for (size_t i = 0; i < occs.size(); ++i)
    if (occs[i].begs) return (int)i;
  return -1;
}

int Jobs::occIndex(std::string_view id) const {
  const std::string want = lowered(id);
  for (size_t i = 0; i < occs.size(); ++i)
    if (occs[i].id == want || lowered(occs[i].name) == want) return (int)i;
  for (size_t i = 0; i < occs.size(); ++i)
    for (auto& a : occs[i].aka)
      if (lowered(a) == want) return (int)i;
  return -1;
}

bool Task::picksByPrice(const Economy& econ) const {
  if (step != LS_none || outputs.empty() || outputs[0].resold) return false;
  return !econ.def(outputs[0].res).plants.empty() || (ownInputs && !inputs.empty());
}

bool Occupation::uses(int res) const {
  auto in = [&](const std::vector<Recipe::Item>& items) {
    for (auto& i : items) {
      if (i.res == res) return true;
      for (auto& [other, qty] : i.instead)
        if (other == res) return true;
    }
    return false;
  };
  if (in(inputs)) return true;
  for (auto& b : makes)
    if (in(b.inputs)) return true;
  for (auto& t : tasks)
    if (in(t.inputs)) return true;
  return false;
}

namespace {
const char* const kMonths[12] = {"mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec", "jan", "feb"};

int nameIndex(const std::string& v, std::initializer_list<const char*> names) {
  int i = 0;
  for (const char* n : names) {
    if (v == n) return i;
    ++i;
  }
  return -1;
}

// What is both bought and sold only passes through a dealer's hands.
void markResold(std::vector<Recipe::Item>& in, std::vector<Recipe::Item>& out) {
  for (auto& i : in)
    for (auto& o : out)
      if (i.res == o.res) i.resold = o.resold = true;
}
}  // namespace

bool parseMonths(const std::string& spec, uint16_t& bits) {
  bits = 0;
  auto month = [](const std::string& n) {
    for (int m = 0; m < 12; ++m)
      if (util::trim(n) == kMonths[m]) return m;
    return -1;
  };
  for (auto& part : util::split(spec, ',')) {
    const auto ends = util::split(part, '-');
    const int a = month(ends.front()), b = month(ends.back());
    if (ends.size() > 2 || a < 0 || b < 0) return false;
    for (int m = a;; m = (m + 1) % 12) {
      bits |= (uint16_t)(1u << m);
      if (m == b) break;
    }
  }
  return bits != 0;
}

namespace {

// Reads one <task>. `items` parses a list of wares and reports its own errors.
template <class Items>
bool parseTask(const xml::Node& n, const std::string& path, const Occupation& o, Items& items, Task& t, std::string& err) {
  t.id = n.attr("id");
  const std::string what = "task '" + t.id + "' of " + o.id;
  auto fail = [&](const std::string& why) { return err = path + ": " + what + why, false; };
  if (t.id.empty()) return fail(" has no id");
  for (auto& other : o.tasks)
    if (other.id == t.id) return fail(" is there twice");
  t.name = n.attr("name", t.id);
  t.tool = n.attr("tool");
  if (n.hasAttr("months") && !parseMonths(n.attr("months"), t.months)) return fail(" has months=\"" + n.attr("months") + "\"; write them like nov-feb or mar,sep");
  if (n.hasAttr("on")) {
    const int on = nameIndex(n.attr("on"), {"fallow", "winter_corn", "spring_corn", "garden", "meadow", "sea", "river", "weir"});
    if (on < 0) return fail(" is on unknown land \"" + n.attr("on") + "\"");
    t.on = (uint8_t)on;
    if (t.on >= LU_sea) t.by = t.on == LU_sea ? WA_sea : WA_river;
  }
  if (n.hasAttr("step")) {
    const int step = nameIndex(n.attr("step"), {"", "plough", "sow", "weed", "reap", "thresh", "tar", "stack", "muck", "ditch", "mend"});
    if (step < 1) return fail(" has unknown step \"" + n.attr("step") + "\"");
    t.step = (uint8_t)step;
    if (t.step == LS_tar) t.by = WA_sea;
    else if (t.step != LS_thresh && !fillsTheDay(t.step) && t.on > LU_spring_corn) return fail(" needs a field of corn or fallow for its step");
  }
  if (n.hasAttr("by")) {
    const int by = nameIndex(n.attr("by"), {"", "sea", "river"});
    if (by < 1 || (t.by && t.by != by)) return fail(" cannot be by=\"" + n.attr("by") + "\"");
    t.by = (uint8_t)by;
  }
  t.often = std::atoi(n.attr("often", "1").c_str());
  if (t.often < 1) return fail(" needs often=\"1\" or more");
  t.days = std::strtof(n.attr("days", "0").c_str(), nullptr);
  t.yield = std::strtof(n.attr("yield", "0").c_str(), nullptr);
  t.seed = std::strtof(n.attr("seed", "0").c_str(), nullptr);
  if (t.seed < 0 || (t.seed > 0 && (t.step != LS_sow || t.seed >= t.yield))) return fail(" has seed=\"" + n.attr("seed") + "\"; only sowing takes seed, and less than the yield");
  t.rush = n.attr("rush") == "true";
  t.trip = n.attr("trip") == "true";
  t.siteSpec = n.attr("site");
  t.moves = n.hasAttr("site") || n.hasAttr("at");
  t.place.at = o.at;
  if (n.hasAttr("at")) {
    int at = 0;
    while (at < AT_COUNT && n.attr("at") != kAt[at]) ++at;
    if (at == AT_COUNT) return fail(" has unknown at=\"" + n.attr("at") + "\"");
    t.place.at = (uint8_t)at;
  }
  if (t.moves && (t.on != LU_none || t.step != LS_none)) return fail(" cannot be on the land or the water and at a place of work as well");
  if (t.step != LS_thresh && !fillsTheDay(t.step) && !(t.days > 0)) return fail(" needs days above 0 for its step");
  if (t.step == LS_sow && !(t.yield > 0)) return fail(" needs a yield above 0");
  if (n.hasAttr("hours")) {
    const auto h = util::split(n.attr("hours"), '-');
    if (h.size() == 2) t.fromHour = std::atoi(h[0].c_str()), t.toHour = std::atoi(h[1].c_str());
    if (t.fromHour < 0 || t.toHour > 24 || t.fromHour >= t.toHour) return fail(" has hours=\"" + n.attr("hours") + "\"; write them like 6-18");
  }
  // work on the corn brings in nothing yet; what a trade makes otherwise goes on unless the task says so
  t.ownOutputs = n.hasAttr("outputs") || t.step != LS_none;
  if (!items(what, n.attr("outputs"), t.outputs)) return false;
  t.ownInputs = n.hasAttr("inputs");
  if (!items(what, n.attr("inputs"), t.inputs)) return false;
  if (!items(what, n.attr("lays-up"), t.laysUp) || !items(what, n.attr("sows"), t.sows)) return false;
  for (auto* list : {&t.laysUp, &t.sows})
    for (auto& i : *list)
      if (!i.instead.empty() || t.step != LS_none) return fail(" lays up or sows one thing and no other, and has no step");
  if (t.ownInputs && !t.ownOutputs) return fail(" has inputs of its own, and so needs outputs of its own");
  markResold(t.inputs, t.outputs);
  if (t.step == LS_stack && t.outputs.size() != 1) return fail(" must have one output, the hay");
  if (t.step == LS_thresh && t.outputs.empty()) return fail(" must have outputs, the corn first");
  for (auto& id : util::split(n.attr("readies"), ','))
    if (!util::trim(id).empty()) t.readies.push_back(util::trim(id));
  t.lasts = std::strtof(n.attr("lasts", "0").c_str(), nullptr);
  t.without = std::strtof(n.attr("without", "1").c_str(), nullptr);
  if (t.readies.empty() ? t.lasts > 0 || t.without != 1.f : !(t.lasts >= 1.f) || !(t.without > 0.f && t.without < 1.f) || t.step != LS_none || t.inputs.empty() || !t.outputs.empty())
    return fail(" needs readies, lasts=\"1\" day or more, without between 0 and 1, inputs, outputs=\"\" and no step, all of them or none");
  return true;
}
}  // namespace

bool Jobs::load(const std::string& assetsDir, const Economy& econ, std::string& err) {
  std::string dir = util::pathJoin(assetsDir, "jobs");
  auto files = util::listDir(dir, ".xml");
  for (auto& f : util::listDir(util::pathJoin(dir, "underworld"), ".xml")) files.push_back(f);
  if (files.empty()) {
    err = "no job xml files in " + dir;
    return false;
  }
  std::vector<JobDef> out;
  std::unordered_map<std::string, std::vector<Occupation>> occsOf;  // by guild (job) id
  std::unordered_map<std::string, std::string> occSeen;             // occupation id -> file
  std::string sig;
  for (auto& path : files) {
    std::string raw;
    util::readTextFile(path, raw);
    sig += path + ":" + std::to_string(std::hash<std::string>{}(raw)) + ";";
    xml::Node root;
    if (!xml::parseFile(path, root, err)) return false;
    if (root.tag != "job") {
      err = path + ": root element must be <job>";
      return false;
    }
    JobDef j;
    j.id = root.attr("id");
    j.name = root.attr("name", j.id);
    j.colour = root.attr("colour", "#cccccc");
    j.description = root.attr("description");
    j.baseWage = std::strtof(root.attr("wage", "6").c_str(), nullptr);
    j.populationShare = std::strtof(root.attr("share", "0").c_str(), nullptr);
    j.civic = root.attr("civic", "false") == "true";
    j.appointed = root.attr("appointed", "false") == "true";
    j.roams = j.id == "explorer" || j.id == "adventurer";
    j.closed = root.attr("closed", "false") == "true";
    j.underworld = root.attr("underworld", "false") == "true";
    j.steady = root.attr("steady", "false") == "true";
    if (root.hasAttr("leave-months") && !parseMonths(root.attr("leave-months"), j.leaveMonths)) {
      err = path + ": leave-months=\"" + root.attr("leave-months") + "\" should look like oct-nov";
      return false;
    }
    j.agentProgram = root.attr("agent");
    if (occsOf.count(j.id)) {
      err = path + ": duplicate job id '" + j.id + "'";
      return false;
    }
    if (j.id.empty()) {
      err = path + ": <job> needs an id";
      return false;
    }
    if (auto* g = root.child("guild")) {
      j.guild.id = g->attr("id", j.id + "_guild");
      j.guild.name = g->attr("name", j.guild.id);
      j.guild.joinFee = std::strtof(g->attr("join-fee", "0").c_str(), nullptr);
      j.guildHallSprite = g->attr("hall-sprite", "guild_hall");
      j.commissionItem = g->attr("commission-item");
      j.commissionQty = std::strtof(g->attr("commission-qty", "2").c_str(), nullptr);
      j.commissionStanding = std::strtof(g->attr("commission-standing", "8").c_str(), nullptr);
      j.commissionCost = std::strtof(g->attr("commission-cost", "0").c_str(), nullptr);
      for (auto* r : g->childrenOf("ranks")) {
        for (auto* rd : r->childrenOf("rank")) {
          RankDef k;
          k.name = rd->attr("name", "Member");
          k.standing = std::strtof(rd->attr("standing", "0").c_str(), nullptr);
          k.fee = std::strtof(rd->attr("fee", "0").c_str(), nullptr);
          k.skill = std::strtof(rd->attr("skill", "0").c_str(), nullptr);
          k.requiresStructure = rd->attr("requires-structure");
          j.guild.ranks.push_back(k);
        }
      }
      if (j.guild.ranks.empty()) {
        err = path + ": guild needs at least one <rank>";
        return false;
      }
    } else {
      err = path + ": job needs a <guild> section";
      return false;
    }
    j.guildId = j.guild.id;
    j.guildName = j.guild.name;

    if (auto* ss = root.child("structures")) {
      for (auto* sd : ss->childrenOf("structure")) {
        StructureDef s;
        s.id = sd->attr("id");
        s.name = sd->attr("name", s.id);
        s.sprite = sd->attr("sprite", s.id);
        s.width = std::strtof(sd->attr("width", "10").c_str(), nullptr);
        s.depth = std::strtof(sd->attr("depth", "8").c_str(), nullptr);
        s.height = std::strtof(sd->attr("height", "8").c_str(), nullptr);
        s.capacity = (int)std::strtol(sd->attr("capacity", "3").c_str(), nullptr, 10);
        s.costCoin = std::strtof(sd->attr("cost-coin", "0").c_str(), nullptr);
        s.minRank = (int)std::strtol(sd->attr("min-rank", "0").c_str(), nullptr, 10);
        s.guildHall = sd->attr("guild-hall", "false") == "true" || s.id == "guild_hall";
        s.publicBuilding = sd->attr("public", "false") == "true";
        s.hands = std::atoi(sd->attr("hands", "0").c_str());
        s.lasts = std::max(0.f, std::strtof(sd->attr("lasts", "0").c_str(), nullptr));
        s.like = sd->attr("like");
        if (s.like.empty() && s.id.size() > 6 && s.id.compare(s.id.size() - 6, 6, "_great") == 0) s.like = s.id.substr(0, s.id.size() - 6);
        s.said = sd->attr("said", "at the " + lowered(s.name));
        if (sd->hasAttr("ground")) {
          const int g = nameIndex(sd->attr("ground"), {"street", "edge", "water", "woods", "hills"});
          if (g < 0) {
            err = path + ": structure " + s.id + " stands on unknown ground \"" + sd->attr("ground") + "\"";
            return false;
          }
          s.ground = (uint8_t)g;
        }
        for (auto& kv : sd->attrs) {
          if (util::startsWith(kv.first, "cost-") && kv.first != "cost-coin") {
            int ri = econ.index(kv.first.substr(5));
            if (ri >= 0) s.cost.push_back({ri, std::strtof(kv.second.c_str(), nullptr)});
          }
        }
        j.structures.push_back(s);
      }
    }
    auto parseItems = [&](const std::string& what, const std::string& spec, std::vector<Recipe::Item>& dst) -> bool {
      for (auto& part : util::split(spec, ',')) {
        if (util::trim(part).empty()) continue;
        bool first = true;
        for (auto& choice : util::split(part, '|')) {  // "fruit:3|berries:2.5": one or the other
          const std::string p = util::trim(choice);
          auto kv = util::split(p, ':');
          std::string rid2 = util::trim(kv[0]);
          float qty = kv.size() > 1 ? std::strtof(kv[1].c_str(), nullptr) : 1.0f;
          int ri = econ.index(rid2);
          if (ri < 0) {
            err = path + ": " + what + " references unknown resource '" + rid2 + "'";
            return false;
          }
          if (!(qty > 0.f)) {
            err = path + ": " + what + " needs a quantity above 0 for '" + rid2 + "'";
            return false;
          }
          if (first) dst.push_back({ri, qty, {}, false});
          else dst.back().instead.push_back({ri, qty});
          first = false;
        }
      }
      return true;
    };
    std::vector<Occupation>& occ = occsOf[j.id];
    double heads = 0;
    if (auto* os = root.child("occupations")) {
      for (auto* od : os->childrenOf("occupation")) {
        Occupation o;
        o.id = od->attr("id");
        o.name = od->attr("name", o.id);
        if (o.id.empty() || occSeen.count(o.id)) {
          err = path + ": " + (o.id.empty() ? std::string("<occupation> without id") : "occupation '" + o.id + "' is already defined in " + occSeen[o.id]);
          return false;
        }
        occSeen[o.id] = path;
        static const char* kShift[] = {"day", "early", "late", "night", "rota", "lamps", "tavern"};
        auto pick = [&](const char* attr, const char* def, const char* const* names, int n, uint8_t& dst) {
          const std::string v = od->attr(attr, def);
          for (int i = 0; i < n; ++i)
            if (v == names[i]) return dst = (uint8_t)i, true;
          err = path + ": occupation " + o.id + " has unknown " + attr + "=\"" + v + "\"";
          return false;
        };
        if (!pick("at", "workshop", kAt, AT_COUNT, o.at) || !pick("shift", "day", kShift, (int)std::size(kShift), o.shift)) return false;
        static const char* kPerforms[PF_COUNT] = {"", "lute", "pipe", "drum", "juggle", "story"};
        if (!pick("performs", "", kPerforms, PF_COUNT, o.performs)) return false;
        static const char* kTavern[] = {"", "keeper", "server"};
        if (!pick("tavern", "", kTavern, 3, o.tavern)) return false;
        if (od->hasAttr("herd")) {
          for (o.herd = 0; o.herd < SK_COUNT && od->attr("herd") != stock(o.herd).id;) ++o.herd;
          if (o.herd == SK_COUNT) {
            err = path + ": occupation " + o.id + " has unknown herd=\"" + od->attr("herd") + "\"; it is cattle, sheep, goats or horses";
            return false;
          }
        }
        static const char* kDairy[] = {"", "milks", "delivers"};
        if (!pick("dairy", "", kDairy, 3, o.dairy)) return false;
        o.shop = od->attr("shop") == "true";
        o.rustles = od->attr("rustles") == "true";
        static const char* kSteals[] = {"", "stalls", "homes", "cargo"};
        if (!pick("steals", "", kSteals, 4, o.steals)) return false;
        o.fences = od->attr("fences") == "true";
        if (od->attr("clips") == "true") o.clips = 1;  // how many coins that are, below
        for (auto& part : util::split(od->attr("kit"), ',')) {
          const std::string id = util::trim(part);
          if (id.empty()) continue;
          o.kit.push_back(econ.gearIndex(econ.index(id)));
          if (o.kit.back() < 0) {
            err = path + ": occupation " + o.id + " packs '" + id + "', which is not a resource with trip-days";
            return false;
          }
        }
        for (auto& part : util::split(od->attr("wears"), ',')) {
          if (util::trim(part).empty()) continue;
          const auto kv = util::split(part, ':');
          Occupation::Worn w;
          w.res = econ.index(util::trim(kv[0]));
          const auto& wants = econ.wants();
          const auto at = w.res < 0 ? wants.end() : std::find(wants.begin(), wants.end(), econ.base(w.res));
          w.days = kv.size() == 2 ? std::strtof(kv[1].c_str(), nullptr) : 0.f;
          if (at == wants.end() || !(w.days >= 1.f)) {
            err = path + ": occupation " + o.id + " wears '" + util::trim(part) + "'; write it like armour:180, a resource with a want and the days it lasts";
            return false;
          }
          w.want = (int)(at - wants.begin());
          o.wears.push_back(w);
        }
        o.siteSpec = od->attr("site");
        o.gear = od->attr("gear");
        if (od->hasAttr("later")) {
          o.later = 0;
          while (o.later < AT_COUNT && od->attr("later") != kAt[o.later]) ++o.later;
          if (o.later == AT_COUNT) {
            err = path + ": occupation " + o.id + " has unknown later=\"" + od->attr("later") + "\"";
            return false;
          }
        }
        const std::string tool = od->attr("tool");
        o.tool = tool.empty() ? -1 : econ.index(tool);
        if (!tool.empty() && (o.tool < 0 || econ.def(o.tool).toolDays <= 0)) {
          err = path + ": occupation " + o.id + " uses '" + tool + "', which is not a resource with tool-days";
          return false;
        }
        o.horse = od->attr("horse") == "true" || (econ.horses >= 0 && (tool == "horses" || tool == "carts"));  // no cart goes far without one
        if (!parseItems("occupation " + o.id, od->attr("inputs"), o.inputs)) return false;
        if (!parseItems("occupation " + o.id, od->attr("outputs"), o.outputs)) return false;
        std::vector<Recipe::Item> leaves;
        if (!parseItems("occupation " + o.id, od->attr("leaves"), leaves)) return false;
        if (!leaves.empty() && o.outputs.empty()) {
          err = path + ": occupation " + o.id + " leaves something and so needs outputs";
          return false;
        }
        for (auto& i : leaves) i.leaves = true, o.outputs.push_back(i);
        const bool butcher = econ.livestock >= 0 && std::any_of(o.inputs.begin(), o.inputs.end(), [&](const Recipe::Item& i) { return i.res == econ.livestock; });
        for (auto& i : o.outputs) i.given = butcher && (i.res == econ.hides || i.res == econ.skins || i.res == econ.calfskins);
        o.soakDays = std::atoi(od->attr("soak-days", "0").c_str());
        if (o.soakDays < 0 || o.soakDays > 60) {
          err = path + ": occupation " + o.id + " needs soak-days between 0 and 60";
          return false;
        }
        {  // soaks="cheese": that alone, and not the butter; without it all but the leavings
          std::vector<int> only;
          for (auto& part : util::split(od->attr("soaks"), ',')) {
            if (util::trim(part).empty()) continue;
            only.push_back(econ.index(util::trim(part)));
            if (o.soakDays == 0 || std::none_of(o.outputs.begin(), o.outputs.end(), [&](const Recipe::Item& i) { return i.res == only.back() && !i.leaves; })) {
              err = path + ": occupation " + o.id + " has soaks=\"" + util::trim(part) + "\", which needs soak-days and has to be one of its outputs";
              return false;
            }
          }
          for (auto& i : o.outputs) i.soaks = o.soakDays > 0 && !i.leaves && !i.given && (only.empty() || std::find(only.begin(), only.end(), i.res) != only.end());
        }
        o.water = std::strtof(od->attr("water", "0").c_str(), nullptr);
        if (!(o.water >= 0.f && o.water <= 12.f)) {
          err = path + ": occupation " + o.id + " needs water between 0 and 12 buckets a day";
          return false;
        }
        if (auto* sd = od->child("side")) {
          const std::string who = "side work of " + o.id;
          if (!parseItems(who, sd->attr("inputs"), o.sideIn) || !parseItems(who, sd->attr("outputs"), o.sideOut)) return false;
          const float share = std::strtof(sd->attr("share", "0").c_str(), nullptr);
          if (o.sideIn.empty() || o.sideOut.empty() || share <= 0.f || share >= 1.f) {
            err = path + ": " + who + " needs inputs, outputs and a share of the time between 0 and 1";
            return false;
          }
          auto average = [&](const std::vector<Recipe::Item>& from, std::vector<Recipe::Item>& to) {
            for (auto& i : from)
              if (std::none_of(to.begin(), to.end(), [&](const Recipe::Item& x) { return x.res == i.res; })) to.push_back(i), to.back().qty *= share, to.back().side = true;
          };
          for (auto& i : o.sideOut) i.soaks = o.soakDays > 0;
          average(o.sideIn, o.inputs), average(o.sideOut, o.outputs);
        }
        // "silver:0.3|wood:1" makes "jewellery:0.3|wood_jewellery:2"
        for (auto& out : o.outputs) {
          if (out.instead.empty()) continue;
          const auto in = std::find_if(o.inputs.begin(), o.inputs.end(), [&](const Recipe::Item& i) { return i.picks || i.instead.size() == out.instead.size(); });
          if (in == o.inputs.end() || in->instead.size() != out.instead.size() || out.side || o.soakDays > 0) {
            err = path + ": occupation " + o.id + " makes one thing or another, and so needs a material with as many choices, no side work and no soak-days";
            return false;
          }
          in->picks = out.picks = true;
          o.choices = 1 + (int)out.instead.size();
        }
        if (!parseItems("occupation " + o.id, od->attr("finds"), o.finds)) return false;
        for (auto* md : od->childrenOf("makes")) {
          Occupation::Bespoke b;
          b.res = econ.index(md->attr("item"));
          b.days = std::strtof(md->attr("days", "0").c_str(), nullptr);
          const std::string what = "what " + o.id + " makes to order ('" + md->attr("item") + "')";
          if (!parseItems(what, md->attr("inputs"), b.inputs)) return false;
          if (b.res < 0 || !(b.days > 0) || b.inputs.empty()) {
            err = path + ": " + what + " needs a known item, days above 0 and inputs";
            return false;
          }
          o.makes.push_back(std::move(b));
        }
        markResold(o.inputs, o.outputs);
        for (auto& i : o.outputs) {
          // what was smuggled in may be sold on under its honest name
          auto launders = [&](int k) {
            return std::any_of(o.inputs.begin(), o.inputs.end(), [&](const Recipe::Item& in) { return in.picks == i.picks && econ.def(in.choice(in.picks ? k : 0).first).untaxed; });
          };
          for (int k = 0; k < (i.picks ? o.choices : 1); ++k) {
            const ResourceDef& made = econ.def(i.choice(i.picks ? k : 0).first);
            if (!made.import || (!i.resold && launders(k))) continue;
            o.imports = true;
            if (i.resold) continue;
            err = path + ": occupation " + o.id + " makes " + made.id + ", which only comes by ship; put it into the inputs as well";
            return false;
          }
        }
        auto mean = [&](const std::vector<Recipe::Item>& from, std::vector<Recipe::Item>& to) {
          for (auto& i : from)
            for (int k = 0; k < (i.picks ? o.choices : 1); ++k) {
              Recipe::Item one = i;
              if (i.picks) std::tie(one.res, one.qty) = i.choice(k), one.qty /= (float)o.choices, one.instead.clear(), one.picks = false;
              to.push_back(std::move(one));
            }
        };
        mean(o.inputs, o.meanIn), mean(o.outputs, o.meanOut);
        o.assize = !o.outputs.empty() && econ.def(o.outputs[0].res).assize;
        o.hens = std::strtof(od->attr("hens", "0").c_str(), nullptr);
        o.onCall = std::atoi(od->attr("on-call", "0").c_str());
        if (o.onCall < 0 || o.onCall > 8) {
          err = path + ": occupation " + o.id + " needs on-call between 0 and 8 hours";
          return false;
        }
        o.oldClothes = od->attr("old-clothes", "false") == "true";
        if (o.oldClothes && (econ.castOffs < 0 || !o.uses(econ.castOffs))) {
          err = path + ": occupation " + o.id + " has old-clothes and so needs cast_offs among its inputs";
          return false;
        }
        o.digs = od->attr("digs", "false") == "true";
        o.fells = std::strtof(od->attr("fells", "0").c_str(), nullptr);
        if (o.fells < 0 || (o.fells > 0 && (o.at != AT_forest || o.outputs.empty()))) {
          err = path + ": occupation " + o.id + " has fells, and so needs at=\"forest\" and something that it makes";
          return false;
        }
        o.hunts = od->attr("hunts", "false") == "true";
        if (od->hasAttr("unearths")) {
          o.unearths = econ.index(od->attr("unearths"));
          if (o.unearths < 0 || std::none_of(o.outputs.begin(), o.outputs.end(), [&](const Recipe::Item& i) { return i.res == o.unearths; })) {
            err = path + ": occupation " + o.id + " unearths '" + od->attr("unearths") + "', which has to be one of its outputs";
            return false;
          }
        }
        o.onlyAtSite = od->attr("only-at-site", "false") == "true";
        o.begs = od->attr("begs", "false") == "true";
        o.collects = od->attr("collects", "false") == "true";
        o.loot = std::strtof(od->attr("loot", "0").c_str(), nullptr);
        o.share = std::max(0.f, std::strtof(od->attr("headcount", "1").c_str(), nullptr));
        // -ess, -maid, -wife and the like are women's trades; -man and those in holy orders men's
        auto ends = [&](const char* w) { const std::string e = w; return o.id.size() >= e.size() && o.id.compare(o.id.size() - e.size(), e.size(), e) == 0; };
        if (ends("woman") || ends("wife") || ends("nun") || ends("nurse") || ends("maid") || ends("ress") || root.attr("id") == "brothels") o.sex = 1;
        else if (ends("man") || ends("monk") || ends("friar") || ends("priest")) o.sex = 0;
        o.celibate = ends("nun") || ends("monk") || ends("friar") || ends("priest");
        o.perTown = std::max(0, std::atoi(od->attr("per-town", "0").c_str()));
        o.perCity = std::max(0, std::atoi(od->attr("per-city", "0").c_str()));
        for (auto& k : util::split(od->attr("aka"), ','))
          if (!util::trim(k).empty()) o.aka.push_back(util::trim(k));
        heads += o.share;
        for (auto* td : od->childrenOf("task")) {
          Task t;
          if (!parseTask(*td, path, o, parseItems, t, err)) return false;
          for (auto& i : t.outputs)
            for (auto& l : leaves) i.leaves |= i.res == l.res;
          o.tasks.push_back(std::move(t));
        }
        for (auto& t : o.tasks) {
          for (auto& i : t.laysUp) {
            auto it = std::find_if(o.keeps.begin(), o.keeps.end(), [&](const Occupation::Kept& k) { return k.res == i.res; });
            if (it == o.keeps.end()) it = o.keeps.insert(o.keeps.end(), {i.res});
            it->picked |= t.months;
          }
        }
        for (auto& k : o.keeps)
          for (auto& i : o.outputs)
            if (i.res == k.res) k.aDay += i.qty;
        for (auto& t : o.tasks)
          for (auto& i : t.sows) {
            const auto it = std::find_if(o.keeps.begin(), o.keeps.end(), [&](const Occupation::Kept& k) { return k.res == i.res; });
            if (it == o.keeps.end() || (it->seed > 0) || (it->picked & t.months)) {
              err = path + ": task '" + t.id + "' of " + o.id + " sows '" + econ.def(i.res).id + "', which one other task lays up later in the year, and which is sown in no other";
              return false;
            }
            it->seed = i.qty, it->sown = t.months;
          }
        for (auto& k : o.keeps)
          if (!(k.aDay > 0) || k.picked == 0x0FFF || econ.def(k.res).service) {
            err = path + ": occupation " + o.id + " lays up '" + econ.def(k.res).id + "', which has to be among its outputs (what is sold on a day of the year), and be harvested in some months only";
            return false;
          }
        if (!o.keeps.empty())  // what is laid up comes in by those tasks and by no others
          for (auto& t : o.tasks) {
            auto kept = [&](const Recipe::Item& i) { return std::any_of(o.keeps.begin(), o.keeps.end(), [&](const Occupation::Kept& k) { return k.res == i.res; }); };
            if (!t.ownOutputs) t.ownOutputs = true, t.outputs = o.outputs;
            t.outputs.erase(std::remove_if(t.outputs.begin(), t.outputs.end(), kept), t.outputs.end());
          }
        for (size_t k = 0; k < o.tasks.size(); ++k)
          for (auto& id : o.tasks[k].readies) {
            const auto it = std::find_if(o.tasks.begin(), o.tasks.end(), [&](const Task& t) { return t.id == id; });
            if (it == o.tasks.end() || !it->readies.empty()) {
              err = path + ": task '" + o.tasks[k].id + "' of " + o.id + " readies \"" + id + "\", which is no other work of theirs";
              return false;
            }
            it->needs.push_back((int)k);
          }
        o.steady = od->hasAttr("steady") ? od->attr("steady") == "true" : j.steady;
        o.leaveMonths = j.leaveMonths;
        if (od->hasAttr("leave-months") && !parseMonths(od->attr("leave-months"), o.leaveMonths)) {
          err = path + ": occupation " + o.id + " has leave-months=\"" + od->attr("leave-months") + "\"; write them like oct-nov";
          return false;
        }
        // whatever the month, the water and the weather, there has to be something to do that never runs out
        for (int m = 0; m < 12 && !o.tasks.empty(); ++m)
          for (int by : {WA_sea, WA_river})
            if (std::none_of(o.tasks.begin(), o.tasks.end(), [&](const Task& t) { return t.always() && t.readies.empty() && (t.by == WA_any || t.by == by) && (t.months >> m & 1); })) {
              err = path + ": occupation " + o.id + " has no task without a step in " + kMonths[m] + (o.at == AT_water ? (by == WA_sea ? " ashore in towns by the sea" : " on the bank in towns by a river") : "");
              return false;
            }
        auto sells = [&](int res) {
          if (res >= 0 && std::find(o.wares.begin(), o.wares.end(), res) == o.wares.end()) o.wares.push_back(res);
        };
        for (auto& i : o.outputs)
          for (int k = 0; k < (i.picks ? o.choices : 1); ++k) sells(i.choice(k).first);
        for (auto& t : o.tasks)
          for (auto& i : t.outputs) sells(i.res);
        for (auto& i : o.finds) sells(i.res);
        if (o.hens > 0) sells(econ.hens);
        if (o.herd != SK_none)  // of the beasts that die
          for (const bool grown : {true, false}) sells(Livestock::skinOf(econ, o.herd, grown).res);
        if (o.oldClothes) {
          sells(econ.rags);
          for (int r : econ.scraps) sells(r);
        }
        for (auto& id : util::split(od->attr("deals"), ',')) {
          const std::string item = util::trim(id);
          if (item.empty()) continue;
          const int res = econ.index(item);
          if (res < 0 || econ.def(res).service) {
            err = path + ": occupation " + o.id + " deals in '" + item + "', which is no kind of goods";
            return false;
          }
          o.deals.push_back(res);
        }
        for (size_t d = 0, n = o.deals.size(); d < n; ++d)  // and in the same of other materials
          for (int kind : econ.kindsOf(o.deals[d]))
            if (std::find(o.deals.begin(), o.deals.end(), kind) == o.deals.end()) o.deals.push_back(kind);
        // horses are led about, and not laid out
        auto lies = [&](int res) { return !econ.def(res).service && econ.def(res).id != "horses"; };
        o.table = o.at == AT_market && (std::any_of(o.wares.begin(), o.wares.end(), lies) || std::any_of(o.deals.begin(), o.deals.end(), lies));
        occ.push_back(std::move(o));
      }
    }
    if (auto* ps = root.child("production")) {
      for (auto* rd : ps->childrenOf("recipe")) {
        Recipe r;
        r.id = rd->attr("id");
        r.name = rd->attr("name", r.id);
        r.structure = rd->attr("structure");
        r.verb = rd->attr("verb", "works");
        r.perDay = std::strtof(rd->attr("per-day", "1").c_str(), nullptr);
        if (!parseItems("recipe " + r.id, rd->attr("inputs"), r.inputs)) return false;
        if (!parseItems("recipe " + r.id, rd->attr("outputs"), r.outputs)) return false;
        j.recipes.push_back(r);
      }
    }
    if (auto* bs = root.child("board")) {
      for (auto* pd : bs->childrenOf("posting")) {
        BoardPosting p;
        p.id = pd->attr("id");
        p.title = pd->attr("title", p.id);
        p.description = pd->attr("description");
        const std::string item = pd->attr("item");
        p.res = econ.index(item);
        p.qty = (int)std::strtol(pd->attr("qty", "1").c_str(), nullptr, 10);
        p.rewardCoin = std::strtof(pd->attr("reward-coin", "0").c_str(), nullptr);
        p.rewardStanding = std::strtof(pd->attr("reward-standing", "0").c_str(), nullptr);
        p.minRank = (int)std::strtol(pd->attr("min-rank", "0").c_str(), nullptr, 10);
        if (p.id.empty() || p.res < 0) {
          err = path + ": board posting needs an id and a known item";
          return false;
        }
        if (econ.def(p.res).food) {
          err = path + ": board posting " + p.id + " asks for food '" + item + "'; postings must ask for trade goods";
          return false;
        }
        if (p.qty <= 0) {
          err = path + ": board posting " + p.id + " needs qty >= 1";
          return false;
        }
        if (p.title.empty()) p.title = econ.def(p.res).name + " delivery";
        if (j.posting(p.id)) {
          err = path + ": duplicate board posting id '" + p.id + "'";
          return false;
        }
        j.board.push_back(std::move(p));
      }
    }
    if (j.structures.empty()) {
      err = path + ": job " + j.id + " needs at least one <structure>";
      return false;
    }
    if (!j.guildHall()) {
      err = path + ": job " + j.id + " needs a structure with guild-hall=\"true\"";
      return false;
    }
    // A guild written without <occupations> gets one occupation per recipe.
    if (occ.empty())
      for (auto& r : j.recipes) {
        Occupation o;
        o.id = j.id + "_" + r.id;
        o.name = j.name;
        o.inputs = r.inputs;
        o.outputs = r.outputs;
        for (auto& i : o.inputs) i.qty *= r.perDay;
        for (auto& i : o.outputs) i.qty *= r.perDay;
        for (auto& i : o.outputs) o.wares.push_back(i.res);
        o.meanIn = o.inputs, o.meanOut = o.outputs;
        o.share = 1;
        o.steady = j.steady, o.leaveMonths = j.leaveMonths;
        heads += 1;
        occ.push_back(std::move(o));
      }
    if (occ.empty()) {
      err = path + ": job " + j.id + " needs at least one <occupation> or <recipe>";
      return false;
    }
    if (heads <= 0) {
      err = path + ": occupations of " + j.id + " have no headcount";
      return false;
    }
    for (auto& o : occ) o.share = (float)(o.share / heads);
    for (auto& r : j.recipes)
      if (r.structure.empty()) r.structure = j.guildHall()->id;
    out.push_back(std::move(j));
  }
  // stable ordering by id so hot reload keeps job indices stable
  std::sort(out.begin(), out.end(), [](const JobDef& a, const JobDef& b) { return a.id < b.id; });
  double share = 0;
  for (auto& j : out) share += j.populationShare;
  if (share <= 0) {
    err = "job population shares sum to zero";
    return false;
  }
  for (auto& j : out) j.populationShare = (float)(j.populationShare / share);
  jobs = std::move(out);
  occs.clear();
  for (int g = 0; g < (int)jobs.size(); ++g) {
    JobDef& j = jobs[(size_t)g];
    j.occFirst = (int)occs.size();
    for (auto& o : occsOf[j.id]) {
      o.guild = g;
      o.share *= j.populationShare;
      occs.push_back(std::move(o));
    }
    j.occCount = (int)occs.size() - j.occFirst;
  }
  if (!findSites(err)) return false;
  for (auto& o : occs)
    if (o.digs && (o.sites.empty() || sites[(size_t)o.sites[0]].guild < 0 || jobs[(size_t)sites[(size_t)o.sites[0]].guild].structures[(size_t)sites[(size_t)o.sites[0]].structure].lasts <= 0)) {
      err = "occupation " + o.id + " digs, and so needs a site whose structure has lasts";
      return false;
    }
  for (auto& o : occs) {  // as much silver comes off the coins as a moneyer puts in
    if (o.clips <= 0) continue;
    o.clips = 0;
    for (auto& m : occs)
      if (econ.coinage >= 0 && !m.outputs.empty() && m.outputs[0].res == econ.coinage && o.outputs.size() == 1)
        for (auto& i : m.inputs)
          if (i.res == o.outputs[0].res) o.clips = m.outputs[0].qty / i.qty;
    if (o.clips <= 0) {
      err = "occupation " + o.id + " clips coins, and so makes the one thing that a moneyer strikes them from";
      return false;
    }
  }
  for (auto& o : occs) {
    JobDef& j = jobs[(size_t)o.guild];
    if (o.shop) continue;  // the shop is only a room in the hall
    j.worksInHall |= o.at == AT_hall;
    for (int k : o.sites) j.worksInHall |= sites[(size_t)k].guild == o.guild && j.structures[(size_t)sites[(size_t)k].structure].guildHall;
  }
  signature = sig;
  return true;
}
