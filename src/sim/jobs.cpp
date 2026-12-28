#include "sim/jobs.h"

#include <algorithm>
#include <cstdlib>
#include <unordered_map>

#include "core/util.h"
#include "core/xml.h"
#include "sim/economy.h"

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

bool Jobs::load(const std::string& assetsDir, const Economy& econ, std::string& err) {
  std::string dir = util::pathJoin(assetsDir, "jobs");
  auto files = util::listDir(dir, ".xml");
  if (files.empty()) {
    err = "no job xml files in " + dir;
    return false;
  }
  std::vector<JobDef> out;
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
        for (auto& kv : sd->attrs) {
          if (util::startsWith(kv.first, "cost-") && kv.first != "cost-coin") {
            int ri = econ.index(kv.first.substr(5));
            if (ri >= 0) s.cost.push_back({ri, std::strtof(kv.second.c_str(), nullptr)});
          }
        }
        j.structures.push_back(s);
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
        auto parseItems = [&](const std::string& spec, std::vector<Recipe::Item>& dst) -> bool {
          for (auto& part : util::split(spec, ',')) {
            std::string p = util::trim(part);
            if (p.empty()) continue;
            auto kv = util::split(p, ':');
            std::string rid2 = util::trim(kv[0]);
            float qty = kv.size() > 1 ? std::strtof(kv[1].c_str(), nullptr) : 1.0f;
            int ri = econ.index(rid2);
            if (ri < 0) {
              err = path + ": recipe " + r.id + " references unknown resource '" + rid2 + "'";
              return false;
            }
            dst.push_back({ri, qty});
          }
          return true;
        };
        if (!parseItems(rd->attr("inputs"), r.inputs)) return false;
        if (!parseItems(rd->attr("outputs"), r.outputs)) return false;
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
    if (j.recipes.empty()) {
      err = path + ": job " + j.id + " needs at least one <recipe>";
      return false;
    }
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
  signature = sig;
  return true;
}
