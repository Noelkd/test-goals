// Headless world generator + long-run simulation runner.
// Usage: test_goals_sim [--seed N] [--size N] [--days N] [--out DIR] [--assets DIR] [--params FILE]
//                       [--threads N] [--jobs] [--market] [--quiet] [--strict] [--params-out FILE]
#include <array>
#include <numeric>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <filesystem>

#include "audio/recordings.h"
#include "core/util.h"
#include "myth/realm.h"
#include "sim/sim.h"

static void usage() {
  std::printf(
      "test_goals_sim - headless world generator and agent simulation\n"
      "  --seed N         world seed\n"
      "  --size N         cells per side (default 1088)\n"
      "  --days N         sim days to run after generation (default 0)\n"
      "  --out DIR        write map.ppm / params.xml there\n"
      "  --assets DIR     assets directory (default: auto-detect)\n"
      "  --params FILE    load WorldParams from xml\n"
      "  --params-out F   write the effective WorldParams\n"
      "  --threads N      worker threads (default: hardware concurrency)\n"
      "  --gpu            let the graphics card do the villagers' thinking (OpenCL); same results, see docs/GPU.md\n"
      "  --jobs           print the loaded job/guild/structure table and exit\n"
      "  --day-by-day     print one row per simulated day\n"
      "  --no-myth        leave the goblins, orcs, dwarves and beasts out\n"
      "  --no-grudges     no talk ever goes badly\n"
      "  --without LIST   leave out some of what answers dear goods: reuse, build, stone, tools\n"
      "  --market         after the run, print prices, stocks, demand and workers per trade\n"
      "  --farms          every ten days, print what the farmers do and how their corn stands\n"
      "  --work TRADE     every ten days, print what the people of a trade do (fisher), and price and stock of what they make\n"
      "  --places         print where the people of every trade work, town by town, and which ranks no town lets them reach\n"
      "  --sounds DIR     write every sound of the game and a few scenes on the island there as WAV files, and exit\n"
      "  --strict         exit 2 unless the run is healthy (steady population, food >= 5 days, food surplus)\n"
      "  --quiet          only print the final summary\n");
}

// The farmers' day: how many do what, and how far the corn is.
static void printFarms(const Sim& sim) {
  static const char* kMonth[] = {"March", "April", "May", "June", "July", "August", "September", "October", "November", "December", "January", "February"};
  const int farmer = sim.jobs.occIndex("farmer");
  if (farmer < 0) return;
  const Occupation& oc = sim.jobs.occ(farmer);
  std::vector<int> doing(oc.tasks.size(), 0);
  int people = 0;
  for (auto& a : sim.agents)
    if (a.alive && a.occ == farmer) {
      ++people;
      if (sim.taskOf(a)) ++doing[(size_t)a.task];
    }
  double barn = 0, seed = 0, price = 0, stack = 0, hens = 0, young = 0;
  for (auto& f : sim.farmland.farms) barn += f.barn, stack += f.stack, hens += f.hens, young += f.chicks + f.pullets, seed += f.seed;
  for (auto& s : sim.world.settlements) price += s.priceMul[(size_t)oc.outputs[0].res] / (double)sim.world.settlements.size();
  std::printf("     %-9s %d farmers on %d farms, %.0f in the barns and %.0f kept for seed, %.0f hay in the stacks, %.0f hens and %.0f young, grain x%.2f:", kMonth[sim.month()], people, (int)sim.farmland.farms.size(), barn, seed, stack, hens, young, price);
  for (size_t k = 0; k < doing.size(); ++k)
    if (doing[k]) std::printf(" %s=%d", oc.tasks[k].id.c_str(), doing[k]);
  size_t oxen = 0, ploughs = 0, teams = 0;
  double heap = 0, dunged = 0, ditches = 0;
  const double n = (double)std::max<size_t>(1, sim.farmland.farms.size());
  for (auto& f : sim.farmland.farms) oxen += f.oxen.size(), ploughs += f.ploughs.size(), teams += f.teams(), heap += f.dung, ditches += f.ditches / n, dunged += sim.farmland.fieldOf(f, LU_fallow).dunged / n;
  const Farmland::Tally& t = sim.farmland.tally;
  std::printf("\n               %zu oxen and %zu ploughs make %zu teams; %.0f days ploughed with them and %.0f by hoe; %d oxen bought, %d swapped for young ones, %d died; %d ploughs worn out, %d bought;"
              " %.0f loads of dung fell, %.0f carted, %.0f on the heaps; fallow dunged %.2f, ditches clear %.2f; %.0f days of service mended\n",
              oxen, ploughs, teams, t.ploughed, t.hoed, t.oxenBought, t.oxenSwapped, t.oxenDied, t.ploughsWorn, t.ploughsBought, t.dung, t.carted, heap, dunged, ditches, t.mended);
}

// What the people of one trade do today, with a price and the day's supply of what they make.
static void printWork(const Sim& sim, int occ) {
  static const char* kMonth[] = {"Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec", "Jan", "Feb"};
  const Occupation& oc = sim.jobs.occ(occ);
  std::vector<int> doing(oc.tasks.size() + 1, 0);
  int people = 0;
  for (auto& a : sim.agents)
    if (a.alive && a.occ == occ) ++people, ++doing[sim.taskOf(a) ? (size_t)a.task : oc.tasks.size()];
  std::printf("     %s %d, %d of %s", kMonth[sim.month()], sim.dayOfYear() % 10 + 1, people, oc.id.c_str());
  for (auto& o : oc.outputs) {
    double price = 0, stock = 0, supply = 0;
    for (auto& s : sim.world.settlements)
      price += s.priceMul[(size_t)o.res] / (double)sim.world.settlements.size(), stock += s.marketStock[(size_t)o.res], supply += s.supplyAvg[(size_t)o.res];
    std::printf(", %s x%.2f, %.0f in store, %.0f a day", sim.econ.def(o.res).id.c_str(), price, stock, supply);
  }
  if (oc.sails()) {
    int out = 0, laid = 0, at = 0;
    for (auto& b : sim.fishery.boats) at += !b.crew.empty(), out += b.sails, laid += b.laidUp;
    std::printf(", %d boats (%d sail, %d to be tarred)%s", at, out, laid, sim.roughSea(sim.day()) ? " ROUGH" : "");
  }
  std::printf(":");
  for (size_t k = 0; k < doing.size(); ++k)
    if (doing[k]) std::printf(" %s=%d", k < oc.tasks.size() ? oc.tasks[k].id.c_str() : "(none)", doing[k]);
  std::printf("\n");
}

static void printPlaces(const Sim& sim) {
  std::map<std::string, std::map<std::string, int>> of;  // trade -> place -> people
  int inHall = 0, onDuty = 0;
  for (auto& a : sim.agents) {
    if (!a.alive) continue;
    of[sim.jobs.at(a.job).id + " / " + sim.jobs.occ(a.occ).name][sim.workPlaceText(a)]++;
    onDuty += a.hallDay;
    inHall += !a.hallDay && a.workB >= 0 && sim.world.buildings[(size_t)a.workB].kind == BK_guildhall && !sim.jobs.at(a.job).worksInHall;
  }
  std::printf("\nWhere people work:\n");
  for (auto& [trade, places] : of) {
    std::printf("  %-36s", trade.c_str());
    for (auto& [place, n] : places) std::printf("  %s %d", place.c_str(), n);
    std::printf("\n");
  }
  std::printf("On duty in the guild halls: %d. Doing everyday work there: %d.\n\nWorkplaces:\n", onDuty, inHall);
  for (auto& s : sim.world.settlements) {
    std::map<std::string, int> n;
    for (auto& b : sim.world.buildings)
      if (b.settlement == s.id && b.kind == BK_workplace) n[b.name]++;
    std::printf("  %s:", s.name.c_str());
    for (auto& [name, k] : n) std::printf(" %s x%d,", name.c_str(), k);
    std::printf("\n");
  }
  std::printf("\nHighest rank a member can reach, by town (of the guild's highest):\n");
  for (int j = 0; j < sim.jobs.count(); ++j) {
    const auto& ranks = sim.jobs.at(j).guild.ranks;
    std::printf("  %-14s", sim.jobs.at(j).id.c_str());
    for (auto& s : sim.world.settlements) {
      if (s.jobCounts[(size_t)j] == 0) { std::printf("  -"); continue; }
      size_t r = 1;
      while (r < ranks.size() && (ranks[r].requiresStructure.empty() || sim.structuresFor(s.id, ranks[r].requiresStructure) > 0)) ++r;
      std::printf("  %d", (int)r - 1);
    }
    std::printf("  of %d\n", (int)ranks.size() - 1);
  }
}

int main(int argc, char** argv) {
  uint32_t seed = 20260214;
  bool seedSet = false;
  int size = 0, days = 0, threads = 0;
  std::string outDir, soundDir, workOf, assets, paramsFile, paramsOut;
  std::string without;
  bool printJobs = false, market = false, strict = false, farms = false, quiet = false, dayByDay = false, noMyth = false, noGrudges = false, places = false, onCard = false;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--seed") { seed = (uint32_t)std::strtoul(next().c_str(), nullptr, 10); seedSet = true; }
    else if (a == "--size") size = std::atoi(next().c_str());
    else if (a == "--days") days = std::atoi(next().c_str());
    else if (a == "--threads") threads = std::atoi(next().c_str());
    else if (a == "--gpu") onCard = true;
    else if (a == "--out") outDir = next();
    else if (a == "--assets") assets = next();
    else if (a == "--sounds") soundDir = next();
    else if (a == "--params") paramsFile = next();
    else if (a == "--params-out") paramsOut = next();
    else if (a == "--jobs") printJobs = true;
    else if (a == "--market") market = true;
    else if (a == "--work") workOf = next();
    else if (a == "--farms") farms = true;
    else if (a == "--places") places = true;
    else if (a == "--strict") strict = true;
    else if (a == "--quiet") quiet = true;
    else if (a == "--day-by-day") dayByDay = true;
    else if (a == "--no-myth") noMyth = true;
    else if (a == "--without") without += next() + ",";
    else if (a == "--no-grudges") noGrudges = true;
    else if (a == "--help" || a == "-h") { usage(); return 0; }
    else { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); return 1; }
  }
  if (assets.empty()) assets = util::findAssetsDir();
  if (assets.empty()) {
    std::fprintf(stderr, "cannot find assets/ (use --assets DIR)\n");
    return 1;
  }
  Sim sim(threads);
  if (noGrudges) sim.grudges.rules.falling = 0;
  auto left = [&](const char* what) { return ("," + without).find("," + std::string(what) + ",") != std::string::npos; };
  if (left("reuse")) sim.remedies.rules.reuse = false;
  if (left("build")) sim.remedies.rules.build = false;
  if (left("stone")) sim.remedies.rules.dwarfStone = 0;
  if (left("tools")) sim.remedies.rules.toolPart = 0;
  std::string err;
  if (!sim.loadAssets(assets, err)) {
    std::fprintf(stderr, "failed to load assets: %s\n", err.c_str());
    return 1;
  }
  if (onCard && !sim.thinkOnCard(true, &err)) std::fprintf(stderr, "no graphics card (%s): thinking on the CPU\n", err.c_str());
  if (sim.onCard()) std::printf("The villagers think on the graphics card\n");
  const int workOcc = workOf.empty() ? -1 : sim.jobs.occIndex(workOf);
  if (!workOf.empty() && workOcc < 0) {
    std::fprintf(stderr, "no trade called '%s'\n", workOf.c_str());
    return 1;
  }
  if (printJobs) {
    std::printf("Economy: %d resources (%d foods)\nJobs: %d in %d guilds\n", sim.econ.count(), (int)sim.econ.foods().size(), sim.jobs.occCount(),
                sim.jobs.count());
    for (int j = 0; j < sim.jobs.count(); ++j) {
      const JobDef& jd = sim.jobs.at(j);
      std::printf("\n[%d] %s (%s) share=%.1f%% wage=%.1f civic=%d guild=\"%s\" ranks=%d\n", j, jd.name.c_str(), jd.id.c_str(),
                  jd.populationShare * 100.f, jd.baseWage, (int)jd.civic, jd.guildName.c_str(), (int)jd.guild.ranks.size());
      for (int o = jd.occFirst; o < jd.occFirst + jd.occCount; ++o) {
        const Occupation& oc = sim.jobs.occ(o);
        std::string io;
        for (auto& i : oc.inputs) {
          io += (io.empty() ? "" : " + ") + sim.econ.def(i.res).name;
          for (auto& x : i.instead) io += " or " + sim.econ.def(x.first).name;
        }
        if (!oc.outputs.empty()) io += " ->";
        for (auto& i : oc.outputs) {
          io += " " + sim.econ.def(i.res).name;
          for (auto& x : i.instead) io += " or " + sim.econ.def(x.first).name;
        }
        std::printf("    job %-22s %-20s tool=%-10s %s\n", oc.name.c_str(), workAtText(oc.at), oc.tool >= 0 ? sim.econ.def(oc.tool).id.c_str() : "-", io.c_str());
      }
      for (auto& r : jd.structures)
        std::printf("    structure %-14s cap=%d  %s%s\n", r.id.c_str(), r.capacity, r.guildHall ? "[guild hall]" : "", r.publicBuilding ? "[public]" : "");
      for (size_t k = 0; k < jd.guild.ranks.size(); ++k) {
        auto& rk = jd.guild.ranks[k];
        std::printf("    rank %zu %-18s standing=%3.0f fee=%2.0f skill=%2.0f %s\n", k, rk.name.c_str(), rk.standing, rk.fee, rk.skill,
                    rk.requiresStructure.empty() ? "" : ("needs " + rk.requiresStructure).c_str());
      }
    }
    std::printf("\nMaslow:\n");
    for (auto& lv : sim.maslow.levels) {
      std::printf("  %s\n", lv.name.c_str());
      for (auto& nd : lv.needs)
        std::printf("    %-10s %-7s thr=%3.0f sat=%3.0f goal=%s%s%s\n", nd.id.c_str(), nd.deficit ? "deficit" : "growth", nd.threshold, nd.satisfied,
                    nd.goal.c_str(), nd.altGoal.empty() ? "" : (" alt=" + nd.altGoal).c_str(), nd.jobGoals.empty() ? "" : " (+job goals)");
    }
    return 0;
  }

  WorldParams p;
  if (!paramsFile.empty() && !p.load(paramsFile)) {
    std::fprintf(stderr, "cannot load params from %s\n", paramsFile.c_str());
    return 1;
  }
  if (seedSet) p.seed = seed;
  if (size > 0) p.size = size;

  std::atomic<int> progress{-1};
  double t0 = util::nowSeconds();
  WorldGenHooks hooks;
  if (!quiet) {
    hooks.status = [&](const std::string& msg) {
      int pc = progress.load();
      std::printf("  [%3d%%] %s\n", pc < 0 ? 0 : pc, msg.c_str());
      std::fflush(stdout);
    };
  }
  if (!sim.createWorld(p, &err, &progress, &hooks)) {
    std::fprintf(stderr, "world generation failed: %s\n", err.c_str());
    return 1;
  }
  double genSec = util::nowSeconds() - t0;
  if (!quiet) {
    for (auto& s : sim.world.settlements) {
      std::printf("  %-22s %s%s pop=%d radius=%.0fm buildings=%d jobs:", s.name.c_str(), s.isCity ? "CITY " : "town ", s.isPort ? "(port) " : "",
                  s.population, s.radius, 0);
      for (int j = 0; j < sim.jobs.count(); ++j)
        if (s.jobCounts[(size_t)j] > 0) std::printf(" %s=%d", sim.jobs.at(j).id.c_str(), s.jobCounts[(size_t)j]);
      std::printf("\n");
    }
  }
  if (!paramsOut.empty()) p.save(paramsOut);
  if (!outDir.empty()) {
    std::error_code ec;
    std::filesystem::create_directories(outDir, ec);
    std::vector<uint8_t> rgb, small;
    paintMap(sim.world, rgb);
    writePpm(util::pathJoin(outDir, "map.ppm"), rgb, sim.world.S, sim.world.S);
    downscaleRgb(rgb, sim.world.S, sim.world.S, small, 544, 544);
    writePpm(util::pathJoin(outDir, "map_small.ppm"), small, 544, 544);
    p.save(util::pathJoin(outDir, "params.xml"));
    std::printf("Wrote %s/map.ppm (%dx%d)\n", outDir.c_str(), sim.world.S, sim.world.S);
  }
  if (!soundDir.empty()) {
    const bool ok = audio::writeRecordings(sim, soundDir);
    if (!ok) std::fprintf(stderr, "cannot write to %s\n", soundDir.c_str());
    return ok ? 0 : 1;
  }
  int alive0 = sim.aliveCount();
  std::printf("Generated world seed=%u size=%d in %.0f ms (%.2f s): %d agents, %d buildings, %d settlements, food stock %.0f days\n",
              p.seed, sim.world.S, sim.worldStats.genMs, genSec, alive0, (int)sim.world.buildings.size(),
              (int)sim.world.settlements.size(), (double)sim.worldStats.foodDays);
  {
    double fu = 0; long pop = 0;
    for (auto& s : sim.world.settlements) {
      pop += s.population;
      for (int f : sim.econ.foods()) fu += (double)s.marketStock[(size_t)f] * sim.econ.def(f).nutrition;
    }
    std::printf("Initial food: %.0f food-units for %ld people = %.1f days\n", fu, pop, pop ? fu / (double)pop : 0.0);
  }

  if (places) printPlaces(sim);
  myth::Realm realm;
  if (!noMyth) realm.reset(sim);
  if (days > 0) {
    std::vector<std::pair<float, float>> food;  // made and eaten each day
    double ts = util::nowSeconds();
    std::printf("\n day |   pop | foodDays | foodProd | foodCons | hunger | health | destitute | relief | promo | avgCoin | order | kids | born | died | wed | came | left |  sales | orders | idle | poor |   till | treasury\n");
    for (int d = 0; d < days; ++d) {
      for (int i = 0; i < 1440; ++i) {
        sim.tick();
        if (!noMyth) realm.live(sim);
      }
      const DayStats& s = sim.lastStats();
      food.push_back({s.foodProduced, s.foodConsumed});
      double till = 0, treasury = 0;
      for (auto& t : sim.world.settlements) till += t.marketCoin, treasury += t.treasury;
      if (dayByDay || (d + 1) % 5 == 0 || d == days - 1)
        std::printf("%4d | %5d | %8.1f | %8.0f | %8.0f | %6.1f | %6.1f | %9d | %6d | %5d | %7.1f | %5.1f | %4d | %4d | %4d | %3d | %4d | %4d | %6.0f | %6d | %4d | %4d | %6.0f | %8.0f\n", s.day, s.population, s.foodDays,
                    s.foodProduced, s.foodConsumed, s.avgHunger, s.avgHealth, s.destitute, s.relief, s.promotions, s.avgCoin, s.order,
                    s.children, s.births, s.deaths, s.weddings, s.arrivals, s.departures, s.makerSales, s.orders, s.idleMakers, s.poorMakers, till, treasury);
      if (workOcc >= 0 && (d % 10 == 0 || d == days - 1)) printWork(sim, workOcc);
      if (farms && (d % 10 == 0 || d == days - 1)) printFarms(sim);
    }
    double simSec = util::nowSeconds() - ts;
    const DayStats& s = sim.lastStats();
    std::printf("\nSimulated %d days in %.2f s wall (%.3f ms/tick, %d threads, %.0f sim-days/minute)\n", days, simSec, sim.avgMsPerTick(), sim.pool.size(),
                days / (simSec / 60.0));
    std::printf("Final: population=%d (started %d), foodDays=%.1f, foodProd=%.0f/day, foodCons=%.0f/day, avgHunger=%.1f, destitute=%d, relief=%d, promotions=%d, avgCoin=%.1f\n",
                s.population, alive0, s.foodDays, s.foodProduced, s.foodConsumed, s.avgHunger, s.destitute, s.relief, s.promotions, s.avgCoin);
    for (auto& st : sim.world.settlements) {
      double fu = 0;
      for (int f : sim.econ.foods()) fu += (double)st.marketStock[(size_t)f] * sim.econ.def(f).nutrition;
      std::printf("   %-22s pop=%5d foodDays=%6.1f treasury=%9.0f wages paid=%3.0f%% safety=%.0f\n", st.name.c_str(), st.population, fu / std::max(1, st.population), st.treasury, 100.f * st.payPart, st.safety);
    }
    if (!sim.nobility.seats.empty()) {
      std::printf("\n%-14s %-28s %5s %8s %9s %9s  greed mercy valour\n", "house", "ruler", "tax", "loyalty", "coffer", "taxed/d");
      for (size_t i = 0; i < sim.nobility.seats.size(); ++i) {
        const Nobility::Seat& t = sim.nobility.seats[i];
        const Nobility::Character c = t.ruler >= 0 ? sim.nobility.character(sim, (uint32_t)t.ruler) : Nobility::Character{};
        std::printf("%-14s %-28s %4.1f%% %8.0f %9.0f %9.0f  %5.2f %5.2f %5.2f\n", sim.nobility.houses[(size_t)t.house].name.c_str(),
                    t.ruler >= 0 ? sim.nobility.styled(sim, sim.agents[(size_t)t.ruler]).c_str() : "(free)", t.tax * 100.f, t.loyalty, t.coffer, t.taxed, c.greed, c.mercy, c.valour);
      }
      const std::string* last = nullptr;
      for (auto& w : sim.nobility.news) {
        if (!last || *last != w.text) std::printf("  day %3d  %s\n", w.minute / Sim::kMinutesPerDay, w.text.c_str());
        last = &w.text;  // what concerns two towns is told in both
      }
      std::printf("Feuds: %d killed, %d at war, %d prisoners, land:", sim.feuds.slain, (int)sim.feuds.wars.size() * 2, (int)sim.feuds.prisoners.size());
      for (size_t i = 0; i < sim.nobility.seats.size(); ++i) std::printf(" %d", sim.feuds.landHeld((int)i));
      std::printf("\n");
    }
    {
      const Planning& pl = sim.planning;
      const Remedies& rm = sim.remedies;
      std::printf("\nAgainst dear goods: %d workshops filled, %d turned over, %d new ones, %d requests came to nothing; %d people found, %d given a tool; dwarves sold %.0f stone on %d visits\n", rm.tally.filled, rm.tally.reused, rm.tally.built, rm.tally.refused, rm.tally.found,
                  rm.tally.tools, realm.tally().stoneSold, realm.tally().stoneLoads);
      for (auto& t : sim.world.settlements) {
        int spare = 0;
        const int empty = rm.standEmpty(sim, t.id, &spare);
        std::printf("  %-18s %d workshops stand mostly empty, %d of them to spare\n", t.name.c_str(), empty, spare);
      }
      for (auto& x : rm.shops)
        std::printf("  %-18s %-14s for %-14s %s, day %d to %d, %d hands\n", sim.world.settlements[(size_t)x.town].name.c_str(), sim.jobs.occ(x.occ).id.c_str(), sim.econ.def(x.res).id.c_str(), x.filled ? "filled" : x.reused ? "reused" : "new   ", x.since, x.opened, x.hands);
      std::printf("\nBuildings: %d finished, %d loans of %.0f coins in all, %d taken over by the bank\n", pl.raised, pl.loansMade, pl.lentInAll, pl.seized);
      std::printf("  %.1f days from the lot to the finished building; lots stood still on %d nights; went into them:", (double)pl.tally.days / std::max(1, pl.tally.done), pl.tally.idle);
      for (size_t r = 0; r < pl.tally.bought.size(); ++r)
        if (pl.tally.bought[r] > 0 || pl.tally.lacking[r] > 0) std::printf(" %s %.0f (short on %d nights),", sim.econ.def((int)r).id.c_str(), pl.tally.bought[r], pl.tally.lacking[r]);
      std::printf("\n");
      for (size_t t = 0; t < pl.banks.size(); ++t) {
        double purse = 0, kept = 0;
        int builders = 0;
        for (int j = 0; j < sim.jobs.count(); ++j) kept += pl.purses[t * (size_t)sim.jobs.count() + (size_t)j];
        for (auto& a : sim.agents) builders += a.alive && a.settlement == t && sim.isBuilder(a);
        for (auto& k : pl.works) purse += k.town == (int)t ? k.purse : 0.0;
        std::printf("  %-20s bank %6.0f, saved %6.0f, lent %6.0f in %zu loans; guilds hold %6.0f; %d lots with %d builders, %.0f put aside\n", sim.world.settlements[t].name.c_str(),
                    pl.banks[t].coin, pl.banks[t].saved, pl.banks[t].lent, pl.banks[t].loans.size(), kept, pl.sitesIn((int)t), builders, purse);
      }
      if (places)
        for (auto& k : pl.works)
          std::printf("    %-18s %-26s for %-32s %-8s asked %3d started %3d finished %3d  %3.0f%% price %.0f\n", sim.world.settlements[(size_t)k.town].name.c_str(), k.name.c_str(),
                      pl.clientName(sim, k).c_str(), k.stage == Planning::Asked ? "waiting" : (k.stage == Planning::Building_ ? "building" : "stands"), k.asked, k.started, k.finished, 100.f * k.progress(), k.price);
    }
    {
      const Debts& b = sim.debts;
      const Debts::Tally& t = b.tally;
      double owed = 0;
      int late = 0, collectors = 0;
      for (auto& x : b.debts) owed += x.left, late += x.overdue > 0;
      for (auto& a : sim.agents) collectors += a.alive && Debts::collects(sim, a);
      std::printf("Small loans: %d of %.0f coins in all, %d paid back, %.0f coins never seen again; now %d, %.0f coins, %d of them behind\n", t.lent, t.lentCoin, t.repaid, t.lost, (int)b.debts.size(), owed, late);
      std::printf("  %d payments missed; %d collectors made %d visits, %d in vain, and got %.0f coins, and belongings worth %.0f on %d of them\n", t.missed, collectors, t.visits, t.notFound, t.collected,
                  t.goodsWorth, t.seizures);
      std::printf("  %d loans called in; %d lost home and trade, %d of them have found work again; beggars were given %.0f coins\n", t.called, t.fallen, t.risen, t.alms);
    }
    {
      const Contracts& c = sim.contracts;
      const Contracts::Tally& t = c.tally;
      std::printf("Contracts: %d in all; %.1f sheets of parchment and %.1f of vellum used, %.0f coins in fees; %d papers lost, %d copied, %d agreements without any proof left; %d times nothing to write on; %d collectors turned away at the door without a warrant\n", (int)c.all().size(),
                  t.parchment, t.vellum, t.fees, t.lost, t.copies, t.unproven, t.noSheet, sim.debts.tally.unwarranted);
      for (uint8_t k = 0; k < Contracts::KIND_COUNT; ++k) {
        int waiting = 0;
        for (auto& v : c.visits) waiting += v.kind == k;
        std::printf("  %-14s %5d written, %d of them without the parties, %d dropped, %d waiting now; days from asking to signing, on average and by town: %.1f |", c.rules.kinds[k].name.c_str(), t.written[k], t.absent[k], t.dropped[k], waiting,
                    t.waited[k] / std::max(1, t.written[k] - t.absent[k]));
        for (auto& s : sim.world.settlements) std::printf(" %.1f", c.waitDays(s.id, k));
        std::printf("\n");
      }
      const Leases::Tally& r = sim.leases.tally;
      double owed = 0;
      int behind = 0;
      for (auto& l : sim.leases.leases) owed += l.owed, behind += l.owed > l.rent * sim.nobility.rules.leases.behind;
      std::printf("  %d homes let; %.0f of %.0f coins of rent paid, %.0f of them in tax, %.0f owed now, %d homes far behind, %.0f never seen; %d leases made, %d renewed, %d passed on in the family, %d ended, %d households put out; %d titles, %.0f coins in tithes\n", (int)sim.leases.leases.size(), r.paid, r.due, r.tax, owed, behind, r.lost,
                  r.made, r.renewed, r.passed, r.ended, r.putOut, r.titles, r.tithes);
      int notaries = 0;
      for (auto& a : sim.agents) notaries += a.alive && std::find(c.rules.notaries.begin(), c.rules.notaries.end(), a.occ) != c.rules.notaries.end();
      std::printf("  %d papers with the seal of a notary; %d notaries\n", t.sealed, notaries);
      const Elders::Tally& e = sim.elders.tally;
      const Apprentices::Tally& p = sim.apprentices.tally;
      int elders = 0, homes = 0, sites = 0, lacking = 0;
      float full = 0;
      for (auto& v : sim.elders.councils) elders += (int)v.elders.size();
      for (auto& v : sim.world.villages) full = std::max(full, sim.elders.fullness(sim, v.id)), lacking += !sim.apprentices.missing(sim, v.town, v.id).empty();
      for (auto& k : sim.planning.works) homes += k.family && k.stage == Planning::Standing, sites += k.family && k.stage == Planning::Building_;
      std::printf("Villages: %d elders in %d villages, %d chosen; %d gatherings with %d people, %d with too few; %d homes given, %d built by neighbours in %.0f days of work, %d going up, %d times no family could; %.0f coins in the chests; the fullest home to %.0f%%\n", elders, (int)sim.world.villages.size(), e.chosen,
                  e.gatherings, e.comers, e.tooFew, e.homes, homes, e.help, sites, e.noFamily, sim.elders.held(), full * 100.f);

      std::printf("Apprentices: %d chosen, %d set off, %d came home with a trade, %d did not, %d away now; %d times no master, %d times nobody to send; %d villages still lack a trade; %.0f coins to the masters, %.0f for meals, %.1f km walked\n", p.chosen, p.sent, p.home, p.failed, (int)sim.apprentices.all.size(), p.noMaster, p.noYouth,
                  lacking, p.fees, p.board, p.walked / 1000.0);
      const Sales::Tally& w = sim.sales.tally;
      std::printf("Books of sales: %ld sales on %ld lines, %d of them still kept, for %.0f coins; %.0f new sheets, %d times none to be had\n", w.sales, w.lines, (int)sim.sales.linesKept(), w.coin, w.sheets, w.noSheet);
    }
    {
      {
        const Candles::Tally &c = sim.candles.all, &l = sim.candles.last;
        long empty = 0, places = 0;
        int stands = 0, homes = 0;
        for (size_t b = 0; b < sim.candles.houses.size(); ++b) {
          int left = 0;
          for (auto& s : sim.candles.houses[b].sticks) ++places, empty += s.left <= 0.f, left += s.left > 0.f;
          const Building& h = sim.world.buildings[b];
          if (h.kind == BK_home || h.kind == BK_farmhouse) ++homes, stands += left == 0;
        }
        std::printf("Candles: %ld burnt and %ld put in, last day %ld and %ld; of %ld holders %ld are empty, %d of %d homes have none at all; rooms with people in them were dark %.1f%% of the time, last day %.1f%%; halls bought %ld bundles for %.0f coins\n", c.burnt, c.placed,
                    l.burnt, l.placed, places, empty, stands, homes, 100.0 * (double)c.dark / std::max(1L, c.dark + c.lit), 100.0 * (double)l.dark / std::max(1L, l.dark + l.lit), c.bought, c.spent);
      }
      {
        const Hearths::Tally &w = sim.hearths.winter, &r = sim.hearths.rest;
        const auto& k = sim.used;
        int ill = 0, cold = 0;
        for (auto& a : sim.agents)
          if (a.alive) ill += a.health < 70.f, cold += sim.coldAtHome(a);
        std::printf("Warmth, light and healing: homes without a fire %.1f%% of the time in winter and %.1f%% otherwise; %d people with a cold home now, %d ill; %ld visits to the healer, %ld of them with a dose, %ld doses and %ld elixirs taken at home; lanterns were filled with oil %ld times, and %ld times there was none\n",
                    100.0 * (double)w.out / std::max(1L, w.homes), 100.0 * (double)r.out / std::max(1L, r.homes), cold, ill, k.visits, k.doses, k.atHome, k.elixirs, k.filled, k.dry);
      }
      {
        const Comforts::Tally& c = sim.comforts.tally;
        const auto& g = sim.grudges.tally;
        const Nobility::FeastTally& n = sim.nobility.feastTally;
        const Farmland::Tally& w = sim.farmland.tally;
        const Expeditions::Tally& x = sim.expeditions.tally;
        double calm = 1;
        for (size_t t = 0; t < sim.world.settlements.size(); ++t) calm = std::min(calm, (double)sim.comforts.calm((int)t));
        const Hearths::Tally &cold = sim.hearths.winter, &warm = sim.hearths.rest;
        std::printf("Comforts: clothes of %ld people are washed for them, and %ld would like that again; %d mourned; prayers took %d days off grudges; the town with the least of them is at %.0f%% calm; %.1f%% of homes need a mason\n", c.washed, c.unwashed, c.mourners, g.prayed, 100 * calm,
                    100.0 * (double)(cold.draughty + warm.draughty) / (double)std::max(1L, cold.homes + warm.homes));
        std::printf("Used up for it: %ld bandages at the healer's; %d feasts for %.0f coins with %.0f food, the tables %.0f%% full; %ld lines of sales found no paper; %.0f food gathered for camp fires, %.0f eaten there\n", sim.used.bandages, n.feasts, n.coin, n.food,
                    100 * n.full / std::max(1, n.feasts), sim.sales.tally.unwritten, x.greens, x.eaten);
        std::printf("Beasts: %d sires were fetched from elsewhere; the oxen ate %.0f hay out of the stack or the market, and went without on %.0f days\n", sim.livestock.siresFetched, w.oxHay, w.oxHungry);
      }
      const Dairy& y = sim.dairy;
      const Dairy::Tally &t = y.all, &l = y.yesterday;
      int men = 0, homes = 0, maids = 0, wanted = 0;
      double maidIncome = 0, manIncome = 0;
      for (auto& r : y.rounds) men += r.milkman >= 0, homes += (int)r.regulars.size();
      for (size_t i = 0; i < sim.world.settlements.size(); ++i) wanted += y.maidsWanted(sim, (int)i);
      for (auto& a : sim.agents)
        if (a.alive && sim.jobs.occ(a.occ).dairy == DW_milks) ++maids, maidIncome += a.income;
        else if (a.alive && sim.jobs.occ(a.occ).dairy == DW_delivers) manIncome += a.income;
      std::printf("Milk: %.0f milked and %.0f spilt, last day %.0f and %.0f; %d dairymaids (%d wanted) who earn %.1f a day, and paid %.0f coins to the keepers\n", t.milked, t.spilt, l.milked, l.spilt, maids,
                  wanted, maidIncome / std::max(1, maids), t.fees);
      std::printf("  %d milkmen who earn %.1f a day, with %d houses on their rounds; %.0f delivered for %.0f coins, last day %.0f in %d visits; last day %d knocks, %d nobody in, %d bought, %d new and %d lost\n", men,
                  manIncome / std::max(1, men), homes, t.delivered, t.takings, l.delivered, l.visits, l.knocks, l.nobodyIn, l.sales, l.won, l.lost);
    }
    {
      const Clothes::Tally& t = sim.clothes.tally;
      int ragged = 0, second = 0, waiting = 0, all = 0;
      for (auto& a : sim.agents)
        if (a.alive) ++all, ragged += sim.clothes.inRags(sim, a), second += a.secondHand, waiting += !a.bundle.empty();
      std::printf("Clothes: %d of %d people in rags, %d in second-hand clothes; %d bundles of old ones sold for %.0f coins (%d waiting): %.0f to be mended, %.0f rags, %.0f scrap; %.0f torn up unmended, %.0f thrown away\n", ragged, all, second,
                  t.bundles, t.paid, waiting, t.mendable, t.rags, t.scrap, t.torn, t.thrown);
    }
    {
      const Heirlooms::Tally& t = sim.heirlooms.tally;
      size_t lie = 0, kept = 0;
      int noTool = 0, stopped = 0, hopes = 0;
      for (auto& d : sim.heirlooms.dealers) lie += d.size();
      for (auto& [id, things] : sim.heirlooms.kept) kept += things.size();
      for (auto& a : sim.agents)
        if (const int tool = a.alive ? sim.jobs.occ(a.occ).tool : -1; tool >= 0 && a.toolWear >= 1.f) ++noTool, stopped += sim.econ.def(tool).needed;
      for (auto& a : sim.agents) hopes += a.alive ? (int)a.hopes.size() : 0;
      std::printf("Belongings: %d estates: %d things went to the family, %d put by for the young (%zu now), %d sold; the young had %d of those, %d shares of what was at home and %d things from over the sea, and hope for %d more\n", t.estates,
                  t.inherited, t.putBy, kept, t.sold, t.given, t.shared, t.landed, hopes);
      std::printf("  used things: %d tools given up, %d things bought for %.0f coins (the dealers paid %.0f), %d taken apart, %zu lie there now; %d people without a tool, %d of them cannot work; %d big tools on the slate\n", t.tools, t.bought, t.taken,
                  t.paid, t.apart, lie, noTool, stopped, t.onSlate);
      const Apprentices::Tally& ap = sim.apprentices.tally;
      std::printf("  first tools for apprentices: %d, for %.0f coins of the masters and %.0f of the towns; %d had none\n", ap.tools, ap.byMaster, ap.byTown, ap.without);
    }
    {
      const Grudges& g = sim.grudges;
      std::map<PersonId, int> who, against;
      for (auto& [id, x] : g.all()) ++who[x.who], ++against[x.against];
      int most = 0;
      for (auto& [id, n] : against) most = std::max(most, n);
      std::printf("Grudges: %d of %ld talks went badly (%d over a counter) and left %d grudges, %d have faded; now %d people bear %d, against %d (%d against one of them)\n", g.tally.quarrels, g.tally.talks, g.tally.business, g.tally.grudges, g.tally.faded,
                  (int)who.size(), (int)g.all().size(), (int)against.size(), most);
      std::printf("  refused:");
      for (int k = 0; k < Grudges::ASK_COUNT; ++k) std::printf(" %s %d,", Grudges::askName((uint8_t)k), g.tally.refused[k]);
      std::printf(" and %d times nobody else had the materials\n", g.tally.without);
    }
    {
      const Outfitters& o = sim.outfitters;
      const Outfitters::Tally& t = o.tally;
      std::printf("Adventurers' shop: till %.0f, keeper %s earns %.1f a day; %d visits, %d sold there and %d sent to other towns for %.0f coins; %d orders to makers, %d things made, %d orders given up, makers were paid %.0f; %d trips\n",
                  o.shop.till, o.shop.keeper >= 0 ? sim.agents[(size_t)o.shop.keeper].name.c_str() : "(nobody)", o.shop.keeper >= 0 ? sim.agents[(size_t)o.shop.keeper].income : 0.f, t.visits, t.sold, t.shipped,
                  t.takings, t.ordered, t.made, t.givenUp, t.paid, t.trips);
      const Expeditions::Tally& e = sim.expeditions.tally;
      std::printf("Expeditions: %zu climbing places; %d parties of %.1f people, %d nights in a tent, %d climbs, %.0f m of rock, %.0f things found; %d came home, %d did not come as far, %zu parties are out now\n",
                  sim.world.climbs.size(), e.parties, (double)e.people / std::max(1, e.parties), e.nights, e.climbs, e.metres, e.finds, e.home, e.lost, sim.expeditions.parties.size());
      {
        const Hoards& h = sim.hoards;
        double had[3] = {}, left[3] = {};
        int some[3] = {};
        for (auto& x : h.hoards) had[x.kind] += x.had, left[x.kind] += x.left, some[x.kind] += x.left > 0;
        std::printf("Old treasure: %.0f found and %.0f buried with the dead, %d places emptied; left: %.0f of %.0f in %d graves in the wilds, %.0f of %.0f behind %d rock faces, %.0f in the churchyards\n", h.tally.found, h.tally.buried, h.tally.emptied,
                    left[0], had[0], some[0], left[1], had[1], some[1], left[2]);
      }
      const Goldfields::Tally& y = sim.gold.tally;
      size_t rich = 0;
      double ground = 0, vault = 0;
      int mints = 0;
      for (auto& l : sim.world.lodes) rich += l.gold > 0, ground += l.gold;
      for (auto& b : sim.planning.banks) vault += b.bars;
      for (auto& h : sim.gold.houses) mints += h.mint >= 0;
      std::printf("Gold: %zu outcrops, %zu with gold (%.0f ore); %d parties of scouts found %d and were wrong about %d (%d hired for it); %d caravans of %.1f people, %d nights in camp, %d carts sent for ore; %.0f dug, %.0f brought home, %.0f stolen, of which a smelter made %.1f gold and for which bandits got %.0f coins; "
                  "%d raids, %d beaten off, %d not, %d dead; %d mints, %.0f bars smelted, %.0f in the vaults, %.0f struck into %.0f coins, %.0f sold to goldsmiths; %.0f paid in wages\n",
                  sim.world.lodes.size(), rich, ground, y.parties, y.found, y.barren, y.recruits, y.caravans, (double)y.people / std::max(1, y.caravans), y.nights, y.pickups, y.dug, y.home, y.stolen, y.loot, y.fenced, y.raids, y.beaten, y.robbed, y.killed, mints, y.bars,
                  vault, y.struck, y.coin, y.sold, y.paid);
      int kitPicks = 0, kitTents = 0, kitCarts = 0;
      for (auto& h : sim.gold.houses) kitPicks += h.kit.picks, kitTents += h.kit.tents, kitCarts += h.kit.carts;
      std::printf("  for it the towns bought %d picks, %d tents and %d carts for %.0f coins (%d, %d and %d in store); %d carters brought their own, %d times something was not to be had\n", y.picks, y.tents, y.carts, y.kit, kitPicks, kitTents, kitCarts, y.ownCarts, y.waited);
      {
        int boats = 0, without = 0, bare = 0, crews = 0;
        for (auto& b : sim.fishery.boats) {
          if (b.crew.empty()) continue;
          ++crews, boats += b.have, without += !b.have;
          if (const Task* t = sim.taskOf(sim.agents[(size_t)b.crew[0]]); t && t->on == LU_sea) bare += sim.tackle(sim.agents[(size_t)b.crew[0]], *t) < 1.f;
        }
        const Fishery::Tally& ft = sim.fishery.tally;
        std::printf("Boats: %d crews, %d with a boat, %d without, %d at sea with poor gear; %d broken up, %d bought for %.0f coins, %d of them straight from the shipwright; %.0f put by\n", crews, boats, without, bare, ft.broken, ft.bought, ft.paid, ft.fromMaker, sim.fishery.held());
        const Woodland& wl = sim.woodland;
        std::array<int, Woodland::kStages + 1> stage{};
        int cutters = 0, idle = 0;
        for (auto& [cell, c] : wl.cells())
          for (int k = 0; k < Woodland::stems(cell % sim.world.S, cell / sim.world.S); ++k) ++stage[(size_t)wl.stage(cell, k)];
        for (auto& a : sim.agents)
          if (a.alive && sim.jobs.occ(a.occ).fells > 0) ++cutters, idle += wl.grade(sim, a) <= 0;
        std::printf("Woods: %d trees felled, %d grown back, %d times a place moved on; %d stumps and %d young trees in %zu cells; %d of %d woodcutters with nothing to fell\n", wl.tally.felled, wl.tally.grown, wl.tally.moved, stage[0],
                    std::accumulate(stage.begin() + 1, stage.end() - 1, 0), wl.cells().size(), idle, cutters);
      }
      const Hunting& hu = sim.hunting;
      const std::vector<int> game = hu.alive();
      std::printf("Game: %zu dens; alive deer %d, hares %d, foxes %d, boar %d, wolves %d, bears %d; shot %d deer, %d hares, %d foxes (%d of them poached) for %.0f meat; %d came back\n", hu.dens.size(), game[0], game[1], game[2], game[3], game[4],
                  game[5], hu.tally.shot[0], hu.tally.shot[1], hu.tally.shot[2], hu.tally.poached, hu.tally.meat, hu.tally.born);
      const Mines& pit = sim.mines;
      std::printf("Pits: %.0f days of digging, %d worked out, %d new;", pit.tally.dug, pit.tally.spent, pit.tally.opened);
      for (auto& p : pit.pits) std::printf(" %s %d: %.0f of %.0f;", sim.jobs.sites[(size_t)p.site].id.c_str(), p.town, p.left, p.had);
      std::printf("\n");
      for (size_t g = 0; g < o.shop.shelves.size(); ++g) {
        const Outfitters::Shelf& s = o.shop.shelves[g];
        int have = 0, want = 0;
        for (auto& a : sim.agents) {
          const auto& kit = sim.jobs.occ(a.occ).kit;
          if (a.alive && std::find(kit.begin(), kit.end(), (int)g) != kit.end()) ++want, have += Outfitters::carries(a, (int)g);
        }
        std::printf("  %-16s %4.0f on the shelf (likes %d), %.2f asked for a day, %d sold, %d times not there, %d orders given up; %d of %d who go out have one\n", sim.econ.def(sim.econ.gear()[g]).name.c_str(), s.have, o.target(sim, (int)g), s.asked, s.sold, s.missed, s.unmade, have, want);
      }
      {
        const Stables& st = sim.stables;
        int sale = 0, owned = 0, groomed = 0, old = 0, needs = 0, dealers = 0;
        double shoes = 0, care = 0;
        for (const Horse& h : st.all) sale += h.sale, owned += h.owner >= 0 && !h.sale, groomed += h.groomed, care += h.care, shoes += h.sale ? 0 : h.shoes, old += sim.day() - h.beast.born > Stables::kOld;
        for (auto& a : sim.agents) needs += a.alive && sim.jobs.occ(a.occ).horse, dealers += a.alive && Stables::deals(sim, a);
        std::printf("Horses: %d owned by the %d who need one, %d for sale by %d dealers, %d in the herds; %d stood with a groom last night, care %.2f, %d old, %d without shoes, %d without hay\n", owned, needs, sale, dealers,
                    sim.livestock.heads()[SK_horses], groomed, care / std::max<size_t>(1, st.all.size()), old, st.tally.unshod, st.tally.unfed);
        std::printf("  since the start: %d came from the farms, %d sold, %d handed on, %d turned out to grass, %d died; %.0f coins for stabling, %.0f for hay at home, %.0f for shoes\n", st.tally.bred, st.tally.sold, st.tally.returned, st.tally.turnedOut, st.tally.died, st.tally.livery, st.tally.hay, st.tally.shoeing);
      }
      {
        const Arms::Tally& t = sim.arms.tally;
        int serve = 0, bows = 0;
        size_t racked = 0;
        for (auto& rack : sim.arms.racks) racked += rack.size();
        for (auto& a : sim.agents)
          if (a.alive) serve += !sim.jobs.occ(a.occ).wears.empty(), bows += sim.jobs.occ(a.occ).id == "archer" && a.toolWear < 1.f;
        std::printf("Arms: %d serve in armour, %d of them without last night, %d archers with a sound bow; %d suits worn out, %d bought for %.0f coins of their own and %.0f of the town or house, %d handed on, %zu in the armouries\n", serve, t.without, bows, t.wornOut, t.bought,
                    t.own, t.town, t.issued, racked);
      }
      const Rustlers::Tally& r = sim.rustlers.tally;
      int rustlers = 0;
      double income = 0;
      for (auto& a : sim.agents)
        if (a.alive && sim.jobs.occ(a.occ).rustles) ++rustlers, income += a.income;
      std::printf("Rustlers: %d who earn %.1f a day; %d raids, %d beasts stolen for %.0f coins; caught by the watch %d times, %d beasts saved; %d gangs frightened off, %d fights, %d won by the guards and %d lost, %d killed\n", rustlers,
                  income / std::max(1, rustlers), r.raids, r.stolen, r.sold, r.caught, r.saved, r.frightened, r.fights, r.beaten, r.guardsBeaten, r.killed);
      std::printf("  %d requests by farmers, %d nights of guard for %.0f coins; %d open now; %d took up the sword for it\n", r.requests, r.nights, r.wages, (int)sim.rustlers.requests.size(), r.recruits);
      const Thefts::Tally& f = sim.thefts.tally;
      std::printf("Thieves: %d tries, %d given up, %d things taken worth %.0f; %d thefts seen by %d people, the watch called %d times, %d caught; %d witnesses attacked, %d thieves beaten, %d killed\n", f.tries, f.gaveUp, f.thefts, f.worth, f.seen, f.witnesses,
                  f.calls, f.caught, f.attacks, f.beaten, f.killed);
      std::printf("  %d things sold to fences, %d hawked for want of one; %d taken off the carts from the ship\n", f.fenced, f.hawked, f.cargo);
      std::printf("  %d purses for %.0f coins: %d in town or out of a chest, %d on the way, %d by a lie\n", f.purses, f.coin, f.robbed, f.waylaid, f.swindled);
      for (const char* id : {"burglar", "thief", "pickpocket", "cutpurse", "rogue", "bandit", "highwayman", "brigand", "outlaw", "pirate", "corsair", "wrecker", "swindler", "forger", "fence", "smuggler", "moonraker", "black_marketeer", "coin_clipper"}) {
        int n = 0, poor = 0;
        double in = 0;
        for (auto& a : sim.agents)
          if (a.alive && a.occ == sim.jobs.occIndex(id)) ++n, poor += a.coin < 2.f, in += a.income;
        std::printf("  %d x %s, %.1f a day, %d broke;", n, id, in / std::max(1, n), poor);
      }
      std::printf("\n");
    }
    {
      const Harbour& h = sim.harbour;
      const Harbour::Tally& t = h.tally;
      int dealers = 0, broke = 0, minters = 0, growers = 0;
      double income = 0, slate = 0, struck = 0;
      const int grower = sim.jobs.occIndex("pepper_grower");
      for (auto& a : sim.agents) {
        if (!a.alive) continue;
        const Occupation& oc = sim.jobs.occ(a.occ);
        if (oc.imports) ++dealers, broke += a.coin < 2.f, income += a.income, slate += a.slate;
        if (sim.mints(oc)) ++minters, struck += a.income;
        growers += a.occ == grower;
      }
      std::printf("Spice ship: %d visits, took %.0f coins, spent %.0f in the port and kept %.0f; %d dealers who earn %.1f a day, %d of them broke, %.0f coins on the slate\n", t.visits, t.takings, t.spent, t.kept, dealers,
                  income / std::max(1, dealers), broke, slate);
      std::printf("  %.0f coins of it for what was run ashore untaxed\n", t.untaxed);
      std::printf("Mint: %d moneyers who earn %.1f a day struck %.0f coins, and %.0f were clipped off; %.0f coins on the island, %.0f at the start. %d pepper growers\n", minters, struck / std::max(1, minters), t.minted, t.clipped, sim.coinOnIsland(), h.coinage, growers);
    }
    std::printf("Mending: %d worn things mended\n", sim.mendedToDate());
    {
      std::printf("Laid up (picked, sold, rotted, sown of it, bought as seed; now in store):\n");
      for (int r = 0; r < sim.econ.count(); ++r)
        if (const Cellars::Tally& t = sim.cellars.tally[(size_t)r]; t.picked + t.sold > 0)
          std::printf("  %-18s %8.0f %8.0f %7.0f %6.0f %6.0f ; %8.0f\n", sim.econ.def(r).name.c_str(), t.picked, t.sold, t.rotted, t.sown, t.bought, sim.cellars.inStore(sim, r));
      std::printf("Cooking: at home %ld meals from the fire and %ld from a cold hearth; in the taverns %ld cooked with %.0f of fuel, %ld cold\n", sim.hearths.hot, sim.hearths.cold, sim.hearths.tavernHot, sim.hearths.fuelForMeals, sim.hearths.tavernCold);
      std::printf("Water: the trades bought %.0f buckets and carried %.0f themselves; pickers left %ld places bare\n", sim.used.water, sim.used.carried, sim.foraging.bare);
      const Sim::FoodTally& f = sim.larderTally;
      std::printf("Food: %.0f units bought at the stalls, %.1f%% of them corn for want of bread; %.0f units went off, last day %.0f; barrels: %.0f came back, %.0f were past use\n", f.meals, 100.0 * f.pottage / std::max(1.0, f.meals), f.spoilt,
                  f.spoiltToday, f.barrelsBack, f.barrelsWorn);
      const Pets& pets = sim.pets;
      std::printf("  mice ate %.0f units of corn, last day %.1f; %d mice, %d born and %d caught by %d cats; pets got %.0f units from the larders\n", pets.tally.corn, pets.tally.cornToday, pets.count(PK_mouse, true),
                  pets.tally.born, pets.tally.caught, pets.count(PK_cat, true) + pets.count(PK_cat, false), pets.tally.scraps);
      std::printf("  thrown away:");
      for (size_t r = 0; r < f.spoiltOf.size(); ++r)
        if (f.spoiltOf[r] >= 1) std::printf(" %s %.0f", sim.econ.def((int)r).id.c_str(), f.spoiltOf[r]);
      std::printf("\n");
    }
    std::printf("Wild food: %d trips by people short of coin, %.0f food units brought home\n", sim.foraging.outings, sim.foraging.fed);
    if (!noMyth) {
      const myth::Tally& t = realm.tally();
      std::printf("Other folks and beasts:");
      for (int r = 0; r < myth::RC_COUNT; ++r) {
        int alive = 0, all = 0, bands = 0;
        for (auto& b : realm.beings()) all += b.race == r, alive += b.race == r && b.alive();
        for (auto& b : realm.bands()) bands += b.race == r;
        std::printf(" %s %d/%d in %d;", myth::breed((uint8_t)r).plural, alive, all, bands);
      }
      std::printf("\n  %d caravans to towns, %d between camps, wares and food for %.0f coins; %d raids, %d thefts, %.0f food and %.0f coins taken, %.0f food won back\n", t.caravans, t.campTrades,
                  t.waresSold, t.raids, t.thefts, t.foodStolen, t.coinStolen, t.returned);
      std::printf("  villagers: %d hurt, %d killed, %d healed; %d of the others fell; %d foresters sent out of groves\n", t.villagersHurt, t.villagersKilled,
                  t.healed, t.fallen, t.woodcuttersMoved);
      for (uint8_t a = 0; a < FK_COUNT; ++a)
        for (uint8_t b = (uint8_t)(a + 1); b < FK_COUNT; ++b)
          std::printf("  %s and %s: %s for %d days, grudge %.0f, %d wars so far\n", folkName(a), folkName(b), sim.diplomacy.atWar(a, b) ? "war" : "peace", (sim.minute() - sim.diplomacy.since(a, b)) / 1440,
                      sim.diplomacy.grudge(a, b), sim.diplomacy.wars(a, b));
    }
    if (market) {
      std::printf("\n%-14s %6s %9s %9s %9s\n", "resource", "price", "stock", "asked/d", "made/d");
      for (int r = 0; r < sim.econ.count(); ++r) {
        double st = 0, dm = 0, sp = 0, pm = 0;
        for (auto& t : sim.world.settlements) {
          st += t.marketStock[(size_t)r];
          dm += t.demandAvg[(size_t)r];
          sp += t.supplyAvg[(size_t)r];
          pm += t.priceMul[(size_t)r] * t.population;
        }
        std::printf("%-14s %5.2fx %9.1f %9.2f %9.2f\n", sim.econ.def(r).id.c_str(), pm / std::max(1, s.population), st, dm, sp);
      }
      // what the people of each kind live on
      struct Living { int n = 0, poor = 0, idle = 0; double income = 0, coin = 0, store = 0; };
      std::map<std::string, Living> living;
      Living makers;
      for (auto& a : sim.agents) {
        if (!a.alive) continue;
        const Occupation& oc = sim.jobs.occ(a.occ);
        const bool post = sim.salaried(oc);
        Living& l = living[post ? "(paid posts)" : sim.jobs.at(a.job).id];
        double store = 0;
        for (auto& w : a.store) store += w.qty * sim.econ.def(w.res).price;
        auto add = [&](Living& x) { ++x.n, x.poor += a.coin < 2.f, x.idle += a.shortOf, x.income += a.income, x.coin += a.coin, x.store += store; };
        add(l);
        if (!post) add(makers);
      }
      std::printf("\n%-14s %6s %9s %9s %9s %6s %6s\n", "living", "people", "sales/d", "purse", "in store", "poor", "idle");
      living["ALL MAKERS"] = makers;
      for (auto& [name, l] : living)
        std::printf("%-14s %6d %9.2f %9.1f %9.1f %6d %6d\n", name.c_str(), l.n, l.income / l.n, l.coin / l.n, l.store / l.n, l.poor, l.idle);
      std::printf("\nworkers per trade:");
      for (int o = 0; o < sim.jobs.occCount(); ++o) {
        int c = 0;
        for (auto& t : sim.world.settlements) c += t.occCounts[(size_t)o];
        std::printf(" %s=%d", sim.jobs.occ(o).id.c_str(), c);
      }
      std::printf("\nlast day: %d changed trade, %.0f coins of goods sold, %.0f coins of goods hauled\n", s.tradeChanges, s.goodsSold, s.hauled);
    }
    double made = 0, eaten = 0;  // over the last year: barns are full in autumn and low before the harvest, so one day says little
    for (size_t d = food.size() > (size_t)Sim::kDaysPerYear ? food.size() - (size_t)Sim::kDaysPerYear : 0; d < food.size(); ++d) made += food[d].first, eaten += food[d].second;
    const double a = (double)std::min<size_t>(food.size(), (size_t)Sim::kDaysPerYear);
    std::printf("Food made %.0f and eaten %.0f a day over the last %.0f days\n", made / a, eaten / a, a);
    bool healthy = s.population >= alive0 * 0.97 && s.foodDays >= 5.0 && made >= eaten * 0.98;
    std::printf("Health check: %s\n", healthy ? "PASS (population stable, food stock healthy, production covers consumption)" : "FAIL");
    if (strict && !healthy) return 2;
  }
  return 0;
}
