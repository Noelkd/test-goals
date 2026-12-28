#pragma once
// Resource catalogue + economy tuning loaded from assets/economy/economy.xml.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct ResourceDef {
  std::string id, name, category;
  float price = 1;
  float nutrition = 0;      // food units per item unit (0 = not food)
  float stockPerCapita = 0; // non-food initial stock per resident
  float initialShare = 0;   // food: share of the initial food pool
  bool food = false;
};

class Economy {
 public:
  bool load(const std::string& assetsDir, std::string& err);
  int index(std::string_view id) const;  // -1 if unknown
  int count() const { return (int)res_.size(); }
  const ResourceDef& def(int i) const { return res_[(size_t)i]; }
  const std::vector<ResourceDef>& all() const { return res_; }
  const std::vector<int>& foods() const { return foods_; }  // foods sorted by price per food-unit ascending

  float mealFoodUnits = 0.5f;
  float larderCap = 6.0f;
  float buyTarget = 3.0f;
  float hungerPerMeal = 55.0f;
  float hungerHours = 16.0f;
  float thirstHours = 12.0f;
  float fatigueHours = 16.0f;
  float sleepHours = 8.0f;
  float reliefReserve = 0.5f;  // coins an agent keeps before buying food

  int foodUnitsPerDayIndex = -1;  // unused placeholder

 private:
  std::vector<ResourceDef> res_;
  std::vector<int> foods_;
  std::unordered_map<std::string, int> idx_;
};
