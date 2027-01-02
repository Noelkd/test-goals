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
  imports.clear();
  ship = ShipDef{};
  foods_.clear(), dishes_.clear();
  wants_.clear();
  gear_.clear();
  idx_.clear();
  for (auto* r : root.childrenOf("resource")) {
    ResourceDef d;
    const std::string kindOf = r->attr("kind-of");
    if (!kindOf.empty()) {  // like the first kind but for what is written here
      const int first = index(kindOf);
      if (first < 0 || res_[(size_t)first].base != first || !r->hasAttr("material")) {
        err = path + ": resource " + r->attr("id") + " has kind-of=\"" + kindOf + "\"; it needs a material, and to come after a resource that is no kind of another";
        return false;
      }
      d = res_[(size_t)first];
      if (d.food || d.category == "service" || d.shopOnly || d.burnHours > 0 || !d.plants.empty()) {
        err = path + ": resource " + kindOf + " cannot come in kinds";
        return false;
      }
      d.tripDays = d.tripFinds = 0, d.second = -1, d.kinds.clear(), d.scrap.clear();
    }
    d.id = r->attr("id");
    if (d.id.empty()) {
      err = path + ": <resource> without id";
      return false;
    }
    d.item = r->attr("name", kindOf.empty() ? d.id : d.item);
    d.material = r->attr("material");
    d.name = d.material.empty() ? d.item : d.material + " " + d.item;
    d.base = kindOf.empty() ? (int)res_.size() : d.base;
    d.family = kindOf.empty() ? d.id : kindOf;
    auto number = [&](const char* attr, float& to) {
      if (r->hasAttr(attr)) to = std::strtof(r->attr(attr).c_str(), nullptr);
    };
    d.category = r->attr("category", kindOf.empty() ? "goods" : d.category);
    number("price", d.price), number("weight", d.weight), number("nutrition", d.nutrition);
    if (!kindOf.empty()) d.stockPerCapita = 0;  // of its own
    number("stock-per-capita", d.stockPerCapita), number("initial-share", d.initialShare);
    d.food = r->attr("category", "") == "food" || d.nutrition > 0;
    if (d.food && d.nutrition <= 0) d.nutrition = 1.0f;
    d.raw = d.food && r->attr("raw", "false") == "true";
    d.assize = r->attr("assize", "false") == "true";
    number("keeps", d.keeps), number("cask", d.cask);
    if (d.keeps < 0 || (d.keeps > 0 && d.keeps < 2) || d.cask < 0 || d.cask > 1) {
      err = path + ": resource " + d.id + " needs keeps=\"2\" days or more, and a cask of at most one barrel";
      return false;
    }
    if (kindOf.empty()) {  // how long one lasts and who has a use for it is the same for all kinds
      number("life-days", d.lifeDays), number("want", d.want), number("tool-days", d.toolDays);
      number("larder", d.larder), number("mug", d.mug), number("strength", d.strength);
      number("trip-days", d.tripDays), number("trip-finds", d.tripFinds), number("burn-hours", d.burnHours), number("lamp-night", d.lampNight);
      d.bundle = std::clamp(std::atoi(r->attr("bundle", "1").c_str()), 1, 250);
      d.shopOnly = r->attr("sold") == "shop";
      d.washes = r->attr("washes", "false") == "true";
      d.needed = r->attr("needed") == "true", d.shared = r->attr("shared") == "true";
      if (d.needed && d.toolDays <= 0) {
        err = path + ": resource " + d.id + " is needed, and so has to have tool-days";
        return false;
      }
    }
    number("rags", d.rags);
    d.cooks = r->attr("cooks", "false") == "true";
    number("patch", d.patch), number("regrows", d.regrows);
    if (d.patch < 0 || (d.patch > 0) != (d.regrows >= 1.f)) {
      err = path + ": resource " + d.id + " needs both patch and regrows=\"1\" day or more";
      return false;
    }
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
    d.import = r->attr("import", d.import && !kindOf.empty() ? "true" : "false") == "true";
    d.untaxed = r->attr("untaxed", d.untaxed && !kindOf.empty() ? "true" : "false") == "true";
    if (d.untaxed && !d.import) {
      err = path + ": resource " + d.id + " is untaxed, and so has to be an import";
      return false;
    }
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
    res_[(size_t)d.base].kinds.push_back((int)res_.size() - 1);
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
  scraps.clear();
  for (auto* r : root.childrenOf("resource"))
    for (auto& part : util::split(r->attr("scrap"), ',')) {
      const auto kv = util::split(util::trim(part), ':');
      if (kv[0].empty()) continue;
      const int left = index(util::trim(kv[0]));
      const float qty = kv.size() == 2 ? std::strtof(kv[1].c_str(), nullptr) : 0.f;
      if (left < 0 || !(qty > 0.f) || res_[(size_t)left].service) {
        err = path + ": resource " + r->attr("id") + " has the scrap \"" + util::trim(part) + "\"; write it like scrap_iron:0.4";
        return false;
      }
      res_[(size_t)index(r->attr("id"))].scrap.push_back({left, qty});
      if (res_[(size_t)left].want <= 0 && std::find(scraps.begin(), scraps.end(), left) == scraps.end()) scraps.push_back(left);
    }
  repairs = index("repairs");
  for (auto* r : root.childrenOf("resource"))
    for (auto& part : util::split(r->attr("mends"), ',')) {
      if (util::trim(part).empty()) continue;
      const auto kv = util::split(part, ':');
      const int what = index(util::trim(kv[0]));
      const float back = kv.size() == 2 ? std::strtof(kv[1].c_str(), nullptr) : 0.f;
      if (index(r->attr("id")) != repairs || what < 0 || !(back > 0.f && back < 1.f) || res_[(size_t)what].service || (res_[(size_t)what].lifeDays <= 0 && res_[(size_t)what].toolDays <= 0)) {
        err = path + ": resource " + r->attr("id") + " cannot have mends=\"" + util::trim(part) + "\"; only repairs mend, and it is written like shoes:0.3, something that wears out and a part of its life below 1";
        return false;
      }
      for (int k : res_[(size_t)res_[(size_t)what].base].kinds) res_[(size_t)k].mend = back;
    }
  for (int i = 0; i < (int)res_.size(); ++i)
    if (res_[(size_t)i].tripDays > 0) gear_.push_back(i);
  for (int i = 0; i < (int)res_.size(); ++i)
    if (res_[i].food)
      foods_.push_back(i);
    else if (res_[i].lifeDays > 0 && res_[i].want > 0 && res_[i].base == i)
      wants_.push_back(i);
  std::sort(foods_.begin(), foods_.end(), [&](int a, int b) {
    if (res_[a].raw != res_[b].raw) return res_[b].raw;
    return res_[a].price / res_[a].nutrition < res_[b].price / res_[b].nutrition;
  });
  if (foods_.empty() || res_[(size_t)foods_[0]].raw) {
    err = path + ": no food resources that can be eaten as they are";
    return false;
  }
  for (int f : foods_)
    if (!res_[(size_t)f].raw) dishes_.push_back(f);
  for (int i = 0; i < (int)res_.size(); ++i)
    if (const ResourceDef& d = res_[(size_t)i]; !d.food && !d.service && !d.shopOnly && d.plants.empty() && d.larder >= 0.6f) dishes_.push_back(i);
  for (int f : foods_)
    if (res_[(size_t)f].raw) dishes_.push_back(f);
  haulage = index("haulage"), coinage = index("coinage"), linen = index("linen"), water = index("water");
  fuels.clear();
  for (const char* id : {"wood", "coal"})
    if (const int f = index(id); f >= 0) fuels.insert(fuels.end(), kindsOf(f).begin(), kindsOf(f).end());
  candles = index("candles");
  if (candles >= 0 && res_[(size_t)candles].burnHours <= 0) candles = -1;
  for (int i = (int)res_.size() - 1; i >= 0; --i)
    if (res_[(size_t)i].lampNight > 0) lampOil = i;
  maps = index("maps"), trinkets = index("trinkets");
  potions = index("potions"), elixirs = index("elixirs"), care = index("care");
  for (int i = 0; i < (int)res_.size(); ++i)
    if (res_[(size_t)i].import) imports.push_back(i);
  if (auto* s = root.child("ship")) {
    ship.every = std::atoi(s->attr("every", "7").c_str()), ship.first = std::atoi(s->attr("first", "2").c_str());
    ship.crew = std::atoi(s->attr("crew", "24").c_str());
    ship.dockPrice = std::strtof(s->attr("dock-price", "0.7").c_str(), nullptr);
    ship.runPrice = std::strtof(s->attr("run-price", "0.5").c_str(), nullptr);
    ship.profit = std::strtof(s->attr("profit", "0.05").c_str(), nullptr);
    ship.dues = std::strtof(s->attr("dues", "0.05").c_str(), nullptr);
    ship.repairs = std::strtof(s->attr("repairs", "0.02").c_str(), nullptr);
    if (ship.every < 3 || ship.crew < 1 || !(ship.dockPrice > 0.f && ship.dockPrice < 0.88f) || !(ship.runPrice > 0.f && ship.runPrice < 0.88f) || !(ship.profit >= 0.f && ship.profit + ship.dues + ship.repairs < 1.f)) {
      err = path + ": <ship> needs every=\"3\" or more, a crew, a dock-price and a run-price between 0 and 0.88, and shares that leave something to spend";
      return false;
    }
    for (auto& part : util::split(s->attr("stores"), ',')) {
      const auto kv = util::split(util::trim(part), ':');
      if (kv[0].empty()) continue;
      const int r = index(util::trim(kv[0]));
      const float qty = kv.size() > 1 ? std::strtof(kv[1].c_str(), nullptr) : 1.f;
      if (r < 0 || !(qty > 0.f) || res_[(size_t)r].service || res_[(size_t)r].import) {
        err = path + ": <ship> cannot take \"" + util::trim(part) + "\" as stores";
        return false;
      }
      ship.stores.push_back({r, qty});
    }
  }
  hay = index("hay"), hens = index("hens");
  grain = index("grain"), straw = index("straw"), bran = index("bran"), barrels = index("barrels");
  whey = index("whey"), ploughs = index("ploughs");
  livestock = index("livestock");
  carts = index("carts"), horses = index("horses"), farriery = index("farriery"), saddlery = index("saddlery"), livery = index("livery");
  boats = index("boats");
  armour = index("armour"), bows = index("bows");
  hides = index("hides"), skins = index("skins"), calfskins = index("calfskins");
  rags = index("rags"), castOffs = index("cast_offs");
  retail = index("retail"), seals = index("seals");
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

// Of all that is eaten as it is the shares add up to 1. Corn is what the bread is made of.
float Economy::dietShare(int food) const {
  float all = 0, bread = 0;
  int raw = 0;
  for (int f : foods_) {
    const ResourceDef& d = res_[(size_t)f];
    if (d.raw) ++raw;
    else all += d.initialShare, bread += d.assize ? d.initialShare : 0.f;
  }
  const ResourceDef& d = res_[(size_t)food];
  if (d.raw) return all > 0 ? bread / all / (float)raw : 0.f;
  return all > 0 ? d.initialShare / all : 1.f / (float)(foods_.size() - (size_t)raw);
}

// Nobody lays in more fresh food than can be eaten while it is fresh. The rest of a full granary is corn.
float Economy::storeDays(int food, float days) const {
  constexpr float kOfItsLife = 0.6f, kLeastCorn = 0.3f;
  auto fresh = [&](int f) { const float k = res_[(size_t)f].keeps; return dietShare(f) * (k > 0 ? std::min(days, kOfItsLife * k) : days); };
  float eaten = 0;
  int raw = 0;
  for (int f : foods_) {
    if (res_[(size_t)f].raw) ++raw;
    else eaten += fresh(f);
  }
  const float corn = raw ? std::max(days - eaten, days * kLeastCorn) : 0.f;
  return res_[(size_t)food].raw ? corn / (float)raw : fresh(food) * (eaten > 0 ? std::min(1.f, (days - corn) / eaten) : 1.f);
}

int Economy::index(std::string_view id) const {
  auto it = idx_.find(std::string(id));
  return it == idx_.end() ? -1 : it->second;
}
