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
  wants_.clear();
  gear_.clear();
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
    d.lifeDays = std::strtof(r->attr("life-days", "0").c_str(), nullptr);
    d.want = std::strtof(r->attr("want", "0").c_str(), nullptr);
    d.toolDays = std::strtof(r->attr("tool-days", "0").c_str(), nullptr);
    d.larder = std::strtof(r->attr("larder", "0").c_str(), nullptr);
    d.mug = std::strtof(r->attr("mug", "0").c_str(), nullptr);
    d.strength = std::strtof(r->attr("strength", "0").c_str(), nullptr);
    d.tripDays = std::strtof(r->attr("trip-days", "0").c_str(), nullptr);
    d.tripFinds = std::strtof(r->attr("trip-finds", "0").c_str(), nullptr);
    d.shopOnly = r->attr("sold") == "shop";
    d.rags = std::strtof(r->attr("rags", "0").c_str(), nullptr);
    d.grows = r->attr("grows");
    for (auto& part : util::split(r->attr("plants"), ',')) {
      const auto kv = util::split(util::trim(part), ':');
      WildPlant w;
      if (kv[0].empty()) continue;
      w.name = util::trim(kv[0]);
      if (kv.size() != 2 || !parseMonths(kv[1], w.months)) {
        err = path + ": resource " + d.id + " has the plant \"" + util::trim(part) + "\"; write them like sloes:oct-dec";
        return false;
      }
      d.plants.push_back(w);
    }
    if (d.plants.empty() != d.grows.empty() || (!d.grows.empty() && d.grows != "wilds" && d.grows != "forest" && d.grows != "water")) {
      err = path + ": resource " + d.id + " needs both plants=\"...\" and grows=\"wilds\", \"forest\" or \"water\"";
      return false;
    }
    d.service = d.category == "service";
    if (!(d.price > 0.f)) {
      err = path + ": resource " + d.id + " needs a price above 0";
      return false;
    }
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
  for (auto* r : root.childrenOf("resource"))
    if (r->hasAttr("second")) {
      ResourceDef& d = res_[(size_t)index(r->attr("id"))];
      d.second = index(r->attr("second"));
      if (d.second < 0 || res_[(size_t)d.second].lifeDays <= 0) {
        err = path + ": resource " + d.id + " has second=\"" + r->attr("second") + "\", which is no resource with life-days";
        return false;
      }
    }
  for (int i = 0; i < (int)res_.size(); ++i)
    if (res_[(size_t)i].tripDays > 0) gear_.push_back(i);
  for (int i = 0; i < (int)res_.size(); ++i)
    if (res_[i].food)
      foods_.push_back(i);
    else if (res_[i].lifeDays > 0 && res_[i].want > 0)
      wants_.push_back(i);
  std::sort(foods_.begin(), foods_.end(), [&](int a, int b) {
    return res_[a].price / res_[a].nutrition < res_[b].price / res_[b].nutrition;
  });
  if (foods_.empty()) {
    err = path + ": no food resources";
    return false;
  }
  haulage = index("haulage");
  hay = index("hay"), hens = index("hens");
  livestock = index("livestock");
  hides = index("hides"), skins = index("skins"), calfskins = index("calfskins");
  rags = index("rags"), castOffs = index("cast_offs");
  retail = index("retail");
  if (auto* t = root.child("tuning")) {
    mealFoodUnits = std::strtof(t->attr("meal-food-units", "0.5").c_str(), nullptr);
    larderCap = std::strtof(t->attr("larder-cap", "6").c_str(), nullptr);
    buyTarget = std::strtof(t->attr("buy-target", "3").c_str(), nullptr);
    hungerPerMeal = std::strtof(t->attr("hunger-per-meal", "55").c_str(), nullptr);
    hungerHours = std::strtof(t->attr("hunger-hours", "16").c_str(), nullptr);
    thirstHours = std::strtof(t->attr("thirst-hours", "12").c_str(), nullptr);
    fatigueHours = std::strtof(t->attr("fatigue-hours", "16").c_str(), nullptr);
    sleepHours = std::strtof(t->attr("sleep-hours", "8").c_str(), nullptr);
    postPay = std::strtof(t->attr("post-pay", "1").c_str(), nullptr);
    reliefReserve = std::strtof(t->attr("relief-reserve", "0.5").c_str(), nullptr);
  }
  return true;
}

int Economy::index(std::string_view id) const {
  auto it = idx_.find(std::string(id));
  return it == idx_.end() ? -1 : it->second;
}
