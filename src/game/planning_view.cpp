// Town planning at the town hall: what is being built, what is asked for, the town's bank, and the player's own orders.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"

void App::openPlanning() {
  planTown_ = sim_.player.settlement;
  if (planGuild_ >= sim_.jobs.count()) planGuild_ = -1;
  planMsg_.clear();
  setModal(Modal::Planning);
}

// One building that can be ordered: what it is, what it costs, and the buttons to pay for it. Returns whether one was pressed.
bool App::orderRow(float x, float y, float cw, int guild, const std::string& structure, const std::string& name, std::string* msg, int* level) {
  Planning& pl = sim_.planning;
  const int town = sim_.player.settlement;
  const int there = guild >= 0 ? sim_.structuresIn(town, structure) : 0;
  const Planning::Works* site = nullptr;
  for (auto& k : pl.works)
    if (k.town == town && k.stage == Planning::Building_ && k.guild == guild && (guild >= 0 ? k.structure == structure : k.client == Planning::Player)) site = &k;
  const double price = pl.priceOf(sim_, town, guild, structure);
  if (price <= 0) return false;
  std::string line = name;
  if (site) line += util::fmt("  -  %.0f%% built", 100.f * site->progress());
  else if (there > 0) line += util::fmt("  (%d here)", there);
  int size = 16;  // a long name is written smaller, short of the buttons
  while (size > 11 && ui::textW(line.c_str(), size) > cw - 262) --size;
  ui::label(line.c_str(), x + 4, y, size, site ? ui::th.accent2 : (there > 0 ? ui::th.good : ui::th.text));
  if (site && guild >= 0) return false;
  const double own = std::ceil(price * pl.rules.ownPart), coin = sim_.player.coin;
  bool pressed = false, loan = false;
  if (ui::button({x + cw - 252, y - 4, 112, 28}, util::fmt("Pay %.0f", price).c_str(), coin >= price)) pressed = true;
  if (ui::button({x + cw - 134, y - 4, 134, 28}, util::fmt("Loan, %.0f down", own).c_str(), coin >= own && !pl.playerLoan(town))) pressed = loan = true;
  if (pressed) *level = pl.playerAsks(sim_, town, guild, structure, loan, msg) == Planning::Reply::Yes ? 0 : 1;
  return pressed;
}

void App::drawPlanningPanel(ScreenSize screen) {
  Planning& pl = sim_.planning;
  if (planTown_ < 0 || planTown_ >= (int)pl.banks.size()) {
    modal_ = Modal::None;
    return;
  }
  const Settlement& town = sim_.world.settlements[(size_t)planTown_];
  ui::dim({0, 0, screen.w, screen.h}, 0.35f);
  const float w = std::min(980.f, screen.w - 40), h = std::min(690.f, screen.h - 40);
  const Rectangle p{(screen.w - w) * 0.5f, (screen.h - h) * 0.5f, w, h};
  ui::panelTitle(p, util::fmt("Town planning  -  %s", town.name.c_str()).c_str());
  const float x = p.x + 20, half = (w - 64) * 0.5f, x2 = x + half + 24, bottom = p.y + h - 96;
  float y = p.y + 52;

  // ---- left: the lots, and who waits for one
  ui::labelf(x, y, 17, ui::th.accent2, "Being built  (%d of %d lots the builders can see to)", pl.sitesIn(planTown_), Planning::mostSites(sim_, planTown_));
  y += 25;
  bool any = false;
  for (const Planning::Works& k : pl.works) {
    if (k.town != planTown_ || k.stage != Planning::Building_) continue;
    any = true;
    ui::bar({x, y, half, 22}, k.progress(), ui::th.accent2, k.name.c_str(), util::fmt("%.0f%%", 100.f * k.progress()).c_str());
    y += 25;
    std::string who = "for " + pl.clientName(sim_, k) + util::fmt(", since day %d", k.started + 1);
    if (k.hands > 0) who += util::fmt("  ·  %d at work", k.hands);
    else if (k.idle > 1) who += "  ·  waits for builders or materials";
    ui::label(who.c_str(), x + 4, y, 15, ui::th.dim);
    y += 23;
  }
  if (!any) ui::label("Nothing just now.", x + 4, y, 16, ui::th.dim), y += 24;
  y += 6;
  ui::label("Waiting for a lot", x, y, 17, ui::th.accent2);
  y += 24;
  any = false;
  for (const Planning::Works& k : pl.works) {
    if (k.town != planTown_ || k.stage != Planning::Asked || y + 20 > bottom - 150) continue;
    any = true;
    ui::labelf(x + 4, y, 15, ui::th.text, "%s, for %s", k.name.c_str(), pl.clientName(sim_, k).c_str());
    y += 20;
  }
  if (!any) ui::label("Nobody.", x + 4, y, 16, ui::th.dim), y += 22;
  // ---- the bank
  y = std::max(y + 8, bottom - 190);
  DrawLineEx({x, y}, {x + half, y}, 1.f, ui::th.border);
  y += 10;
  const Planning::Vault& v = pl.banks[(size_t)planTown_];
  ui::label("The bank", x, y, 17, ui::th.accent2);
  y += 24;
  ui::labelf(x + 4, y, 16, ui::th.text, "%.0f coins in the chest, %.0f lent out in %d %s", v.coin, v.lent, (int)v.loans.size(), v.loans.size() == 1 ? "loan" : "loans");
  y += 22;
  if (const Goldfields::House& gold = sim_.gold.houses[(size_t)planTown_]; v.bars >= 1.f || gold.mint >= 0) {
    ui::labelf(x + 4, y, 16, ui::th.accent, "%.0f gold bars in the vault, worth %.0f coins%s", std::floor(v.bars), std::floor(v.bars) * sim_.gold.rules.coins, gold.ore >= 1.f ? util::fmt("; %.0f ore at the mint", gold.ore).c_str() : "");
    y += 22;
  } else {
    ui::label("No gold yet in the vault, which stands in the store room of the town hall", x + 4, y, 16, ui::th.dim), y += 22;
  }
  int small = 0, behind = 0;
  float smallLeft = 0;
  for (const Debts::Debt& d : sim_.debts.debts)
    if (d.town == planTown_) ++small, behind += d.overdue > 0.f, smallLeft += d.left;
  ui::labelf(x + 4, y, 16, ui::th.text, "Villagers owe it %.0f more in %d small %s, %d behind", smallLeft, small, small == 1 ? "loan" : "loans", behind);
  y += 22;
  const Planning::Loan* owed = pl.playerLoan(planTown_);
  if (owed) {
    ui::labelf(x + 4, y + 4, 16, owed->missed ? ui::th.bad : ui::th.warn, "You owe %.0f, %.1f a day%s", owed->left, owed->daily, owed->missed ? util::fmt("  (%d missed)", owed->missed).c_str() : "");
    if (ui::button({x + half - 130, y, 130, 28}, "Pay it all back", sim_.player.coin >= owed->left)) pl.playerRepays(sim_, planTown_);
  } else {
    ui::labelf(x + 4, y + 4, 16, ui::th.dim, "Loans are paid back in %d days, with %.0f%% interest.", pl.rules.loanDays, 100.f * pl.rules.interest);
  }
  y += 34;
  const double saved = pl.playerSavings(sim_, planTown_);
  ui::labelf(x + 4, y + 4, 16, ui::th.text, "Your savings here: %.0f", saved);
  if (ui::button({x + half - 214, y, 104, 28}, "Put in 100", sim_.player.coin >= 100)) pl.playerSaves(sim_, planTown_, 100);
  if (ui::button({x + half - 104, y, 104, 28}, "Take out 100", saved >= 100 && v.coin >= 100)) pl.playerSaves(sim_, planTown_, -100);

  // ---- right: what the player can order
  y = p.y + 52;
  ui::labelf(x2, y, 17, ui::th.accent2, "Have something built   (you have ◈ %.0f)", sim_.player.coin);
  y += 28;
  orderRow(x2, y, half, -1, "", "A house to let", &planMsg_, &planLevel_);
  y += 26;
  ui::labelf(x2 + 4, y, 15, ui::th.dim, "Whoever lives or works in what you own pays you %.1f a day.", pl.rules.rent);
  y += 30;
  std::vector<int> guilds;  // those the council has lots for
  for (int j = 0; j < sim_.jobs.count(); ++j)
    if (!sim_.jobs.at(j).closed && !sim_.jobs.at(j).underworld) guilds.push_back(j);
  auto at = std::find(guilds.begin(), guilds.end(), planGuild_);
  if (at == guilds.end()) at = std::find(guilds.begin(), guilds.end(), sim_.player.job >= 0 ? sim_.player.job : guilds[0]);
  if (at == guilds.end()) at = guilds.begin();
  const std::ptrdiff_t n = (std::ptrdiff_t)guilds.size(), i = at - guilds.begin();
  planGuild_ = *at;
  if (ui::button({x2, y, 40, 28}, "<")) planGuild_ = guilds[(size_t)((i + n - 1) % n)];
  if (ui::button({x2 + half - 40, y, 40, 28}, ">")) planGuild_ = guilds[(size_t)((i + 1) % n)];
  const JobDef& jd = sim_.jobs.at(planGuild_);
  ui::labelIn(util::fmt("%s  (%d here)", jd.guildName.c_str(), town.jobCounts[(size_t)planGuild_]).c_str(), {x2 + 44, y, half - 88, 28}, 17, ui::th.accent, 1);
  y += 42;
  for (auto& sd : jd.structures) {
    if (y + 26 > bottom) break;
    if (pl.priceOf(sim_, planTown_, planGuild_, sd.id) <= 0) continue;
    orderRow(x2, y, half, planGuild_, sd.id, sd.name, &planMsg_, &planLevel_);
    y += 33;
  }
  std::vector<const Planning::Works*> mine;
  for (const Planning::Works& k : pl.works)
    if (k.client == Planning::Player && k.stage == Planning::Standing) mine.push_back(&k);
  if (!mine.empty() && y + 50 < bottom) {
    y += 8;
    std::string list;
    for (auto* k : mine) list += (list.empty() ? "" : ", ") + util::lower(k->name) + " in " + sim_.world.settlements[(size_t)k->town].name;
    ui::label("You own", x2, y, 17, ui::th.accent2);
    ui::wrapText(list.c_str(), {x2 + 4, y + 23, half - 8, bottom - y - 23}, 15, ui::th.text, 1.25f);
  }
  if (!planMsg_.empty()) {
    const Rectangle mr{x, p.y + h - 86, w - 40, 34};
    DrawRectangleRounded(mr, 0.3f, 6, {18, 22, 32, 220});
    ui::labelIn(planMsg_.c_str(), {mr.x + 10, mr.y, mr.width - 20, mr.height}, 16, planLevel_ ? ui::th.warn : ui::th.good, 0);
  }
  ui::label("The council gives out one lot a night. You get yours at once.", x, p.y + h - 37, 16, ui::th.dim);
  if (ui::button({p.x + w - 132, p.y + h - 44, 112, 32}, "Close  [E]")) closeModal();
}

// At the door of the town hall, with the plans on the table (--planning).
void App::startAtTownHall() {
  const Settlement& s = sim_.world.settlements[(size_t)std::max(0, sim_.player.settlement)];
  const int gov = sim_.jobs.index("government"), hall = gov >= 0 ? s.guildHall[(size_t)gov] : -1;
  if (hall < 0) return;
  const Building& b = sim_.world.buildings[(size_t)hall];
  sim_.player.pos = {b.doorX, b.doorY};
  sim_.player.yaw = b.rot + PI;
  arrive(sim_.world.groundAt(b.doorX, b.doorY));
  openPlanning();
}
