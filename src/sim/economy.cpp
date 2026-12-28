#include "sim/economy.h"

#include <algorithm>
#include <cstdlib>

#include "core/util.h"
#include "core/xml.h"

bool Economy::load(const std::string& assetsDir, std::string& err) {
  std::string path = util::pathJoin(assetsDir, "economy/economy.xml");
  xml::Node root;
  if (!xml::parseFile(path, root, err)) return false;
  if (root.tag != "economy") {
    err = path + ": root element must be <economy>";
    return false;
  }
  res_.clear();
  foods_.clear();
  idx_.clear();
  for (auto* r : root.childrenOf("resource")) {
    ResourceDef d;
    d.id = r->attr("id");
    if (d.id.empty()) {
      err = path + ": <resource> without id";
      return false;
    }
    d.name = r->attr("name", d.id);
    d.category = r->attr("category", "goods");
    d.price = std::strtof(r->attr("price", "1").c_str(), nullptr);
    d.nutrition = std::strtof(r->attr("nutrition", "0").c_str(), nullptr);
    d.stockPerCapita = std::strtof(r->attr("stock-per-capita", "0").c_str(), nullptr);
    d.initialShare = std::strtof(r->attr("initial-share", "0").c_str(), nullptr);
    d.food = r->attr("category", "") == "food" || d.nutrition > 0;
    if (d.food && d.nutrition <= 0) d.nutrition = 1.0f;
    if (idx_.count(d.id)) {
      err = path + ": duplicate resource " + d.id;
      return false;
    }
    idx_[d.id] = (int)res_.size();
    res_.push_back(d);
  }
  if (res_.empty()) {
    err = path + ": no resources";
    return false;
  }
  for (int i = 0; i < (int)res_.size(); ++i)
    if (res_[i].food) foods_.push_back(i);
  std::sort(foods_.begin(), foods_.end(), [&](int a, int b) {
    return res_[a].price / res_[a].nutrition < res_[b].price / res_[b].nutrition;
  });
  if (foods_.empty()) {
    err = path + ": no food resources";
    return false;
  }
  if (auto* t = root.child("tuning")) {
    mealFoodUnits = std::strtof(t->attr("meal-food-units", "0.5").c_str(), nullptr);
    larderCap = std::strtof(t->attr("larder-cap", "6").c_str(), nullptr);
    buyTarget = std::strtof(t->attr("buy-target", "3").c_str(), nullptr);
    hungerPerMeal = std::strtof(t->attr("hunger-per-meal", "55").c_str(), nullptr);
    hungerHours = std::strtof(t->attr("hunger-hours", "16").c_str(), nullptr);
    thirstHours = std::strtof(t->attr("thirst-hours", "12").c_str(), nullptr);
    fatigueHours = std::strtof(t->attr("fatigue-hours", "16").c_str(), nullptr);
    sleepHours = std::strtof(t->attr("sleep-hours", "8").c_str(), nullptr);
    reliefReserve = std::strtof(t->attr("relief-reserve", "0.5").c_str(), nullptr);
  }
  return true;
}

int Economy::index(std::string_view id) const {
  auto it = idx_.find(std::string(id));
  return it == idx_.end() ? -1 : it->second;
}
