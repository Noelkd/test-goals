#pragma once
// Maslow's hierarchy configured in assets/needs/maslow.xml. The engine evaluates each
// need's value from agent state; this config decides which level owns it, when it is
// "in deficit" and which GOAL goals are derived from it.
#include <string>
#include <utility>
#include <vector>

#include "core/xml.h"

struct NeedDef {
  std::string id, name, note, colour;
  bool deficit = true;   // deficit: 0 = fine .. 100 = urgent; growth: 0 = unmet .. 100 = fulfilled
  float threshold = 50;  // deficit: derive goals when value >= threshold; growth: when value <= threshold
  float satisfied = 25;  // deficit: drop goals when value <= satisfied; growth: drop when value >= satisfied
  std::string goal;      // default goal derived from this need
  std::string altGoal;   // derived instead of `goal` when a per-agent condition holds (e.g. eligible to advance)
  std::vector<std::pair<std::string, std::string>> jobGoals;  // (jobId, goal) overrides by job
};

struct NeedLevel {
  std::string id, name, colour;
  std::vector<NeedDef> needs;
};

struct Maslow {
  std::vector<NeedLevel> levels;
  std::vector<NeedDef> flat;  // in hierarchy order
  bool load(const std::string& assetsDir, std::string& err);
  const NeedDef* find(const std::string& id) const;
  int levelOf(const std::string& id) const;
};
