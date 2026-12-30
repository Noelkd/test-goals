#pragma once
// A habit: rules that some people follow on top of the program of their trade. Alcoholics have the only one there is,
// assets/agents/drunk.xml, which also says how many they are. What they drink and pay for goes through sim/taverns.h.
#include <cstdint>
#include <memory>
#include <string>

#include "core/xml.h"
#include "sim/family.h"
#include "sim/goal.h"

struct Habit {
  float share = 0;     // of all grown people
  float men = 1;       // times as likely as women
  float from = 18;     // years
  float purse = 0;     // coins not drunk away
  int flask = 6;       // mugs
  goal::Program extra;

  bool load(const xml::Node& root, const std::string& file, std::string& err);
  // Always the same answer for the same person, and with a larger share nobody loses the habit.
  bool has(const Person& p, float age, uint64_t seed) const;
  // The program of a trade with these rules added.
  std::shared_ptr<const goal::Program> on(const goal::Program& trade) const;
};
