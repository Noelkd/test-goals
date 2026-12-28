#include "sim/needs.h"

#include <cstdlib>

#include "core/util.h"

bool Maslow::load(const std::string& assetsDir, std::string& err) {
  std::string path = util::pathJoin(assetsDir, "needs/maslow.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  if (root.tag != "maslow") {
    err = path + ": root element must be <maslow>";
    return false;
  }
  levels.clear();
  flat.clear();
  for (auto* lv : root.childrenOf("level")) {
    NeedLevel l;
    l.id = lv->attr("id");
    l.name = lv->attr("name", l.id);
    l.colour = lv->attr("colour", "#cccccc");
    for (auto* nd : lv->childrenOf("need")) {
      NeedDef d;
      d.id = nd->attr("id");
      if (d.id.empty()) {
        err = path + ": <need> without id";
        return false;
      }
      d.name = nd->attr("name", d.id);
      d.note = nd->attr("note");
      d.colour = nd->attr("colour", l.colour);
      std::string type = nd->attr("type", "growth");
      d.deficit = type == "deficit";
      d.threshold = std::strtof(nd->attr("threshold", d.deficit ? "50" : "40").c_str(), nullptr);
      d.satisfied = std::strtof(nd->attr("satisfied", d.deficit ? "25" : "75").c_str(), nullptr);
      d.goal = nd->attr("goal");
      d.altGoal = nd->attr("alt-goal");
      for (auto* g : nd->childrenOf("goal")) {
        std::string job = g->attr("job");
        std::string goal = g->textTrim();
        if (goal.empty()) continue;
        if (job.empty()) d.goal = goal;
        else d.jobGoals.emplace_back(job, goal);
      }
      l.needs.push_back(d);
      flat.push_back(d);
    }
    if (l.needs.empty()) {
      err = path + ": level " + l.id + " has no needs";
      return false;
    }
    levels.push_back(std::move(l));
  }
  if (levels.empty()) {
    err = path + ": no levels";
    return false;
  }
  return true;
}

const NeedDef* Maslow::find(const std::string& id) const {
  for (auto& d : flat)
    if (d.id == id) return &d;
  return nullptr;
}

int Maslow::levelOf(const std::string& id) const {
  for (size_t i = 0; i < levels.size(); ++i)
    for (auto& d : levels[i].needs)
      if (d.id == id) return (int)i;
  return -1;
}
