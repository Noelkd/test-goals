// Times a run of the normal island (myth realm included) and fingerprints it day by day.
// pageant --seed N --days N --threads N [--csv FILE] [--assets DIR]
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/util.h"
#include "myth/realm.h"
#include "sim/sim.h"
#include "sim/prof.h"

#ifdef PAGEANT_SAMPLE
#include "sampler.h"
#endif

static uint64_t H;
static void mix(const void* p, size_t n) {
  const unsigned char* c = (const unsigned char*)p;
  for (size_t i = 0; i < n; ++i) H = (H ^ c[i]) * 0x100000001B3ULL;
}
template <class T> static void m(const T& v) { mix(&v, sizeof v); }
template <class T> static void mv(const std::vector<T>& v) { if (!v.empty()) mix(v.data(), v.size() * sizeof(T)); }

static uint64_t fingerprint(const Sim& s) {
  H = 0xcbf29ce484222325ULL;
  for (const Agent& a : s.agents) {
    m(a.alive), m(a.occ), m(a.rank), m(a.settlement), m(a.homeB), m(a.workB), m(a.person), m(a.x), m(a.y), m(a.yaw), m(a.loc), m(a.locBuilding), m(a.room), m(a.lying);
    m(a.moving), m(a.pathIdx), m(a.moveTo), m(a.activity), m(a.busyUntil), m(a.chatUntil), m(a.chatWith), m(a.listening), m(a.seated), m(a.bought), m(a.drink), m(a.drunk), m(a.serves);
    m(a.hunger), m(a.thirst), m(a.fatigue), m(a.warmth), m(a.health), m(a.belonging), m(a.purpose), m(a.coin), m(a.larder), m(a.skill), m(a.standing), m(a.toolWear), m(a.income), m(a.slate);
    m(a.fetching), m(a.askFor), m(a.welcomeAt), m(a.browses), m(a.tendUntil), m(a.task), m(a.labour);
    for (uint64_t r : a.rng.s) m(r);
    mv(a.wear), mv(a.kit);
  }
  for (const Settlement& t : s.world.settlements)
    mv(t.marketStock), mv(t.priceMul), mv(t.demandAvg), mv(t.supplyAvg), m(t.marketCoin), m(t.treasury), m(t.safety), m(t.population);
  return H;
}

int main(int argc, char** argv) {
  uint32_t seed = 20260214; int days = 2, threads = 0; std::string csv, assets;
  for (int i = 1; i + 1 < argc; i += 2) {
    if (!std::strcmp(argv[i], "--seed")) seed = (uint32_t)std::strtoul(argv[i + 1], nullptr, 10);
    else if (!std::strcmp(argv[i], "--days")) days = std::atoi(argv[i + 1]);
    else if (!std::strcmp(argv[i], "--threads")) threads = std::atoi(argv[i + 1]);
    else if (!std::strcmp(argv[i], "--csv")) csv = argv[i + 1];
    else if (!std::strcmp(argv[i], "--assets")) assets = argv[i + 1];
    else return std::fprintf(stderr, "unknown %s\n", argv[i]), 2;
  }
  Sim sim(threads);
  std::string err;
  if (!sim.loadAssets(util::findAssetsDir(assets), err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
  sim.stopWatcher();
  if (const char* g = std::getenv("TEST_GOALS_GPU"); g && g[0] == '1' && !sim.onCard()) return std::fprintf(stderr, "no card\n"), 1;
  WorldParams p;
  p.seed = seed;
  const double g0 = util::nowSeconds();
  if (!sim.createWorld(p, &err)) return std::fprintf(stderr, "%s\n", err.c_str()), 1;
  myth::Realm realm;
  realm.reset(sim);
  const double gen = util::nowSeconds() - g0;
  FILE* f = csv.empty() ? nullptr : std::fopen(csv.c_str(), "w");
  if (f) std::fprintf(f, "day,hash,pop,deaths,births,children,foodDays,foodProd,foodCons,hunger,health,belonging,purpose,security,esteem,coin,relief,promotions,tradeChanges,goodsSold,makerSales,orders,idle,poor,hauled,order,till,treasury,price,foodPrice,breadPrice,ms\n");
  double run = 0;
#ifdef PAGEANT_SAMPLE
  Sampler sampler;
#endif
  for (int d = 0; d < days; ++d) {
    const double t = util::nowSeconds();
    for (int i = 0; i < 1440; ++i) {
      sim.tick();
      PROF("realm", realm.live(sim));
    }
    const double took = util::nowSeconds() - t;
    run += took;
    const uint64_t h = fingerprint(sim);
    if (!f) continue;
    const DayStats& s = sim.lastStats();
    double till = 0, tre = 0, price = 0, fprice = 0; int n = 0, fn = 0;
    for (auto& t2 : sim.world.settlements) {
      till += t2.marketCoin, tre += t2.treasury;
      for (size_t r = 0; r < t2.priceMul.size(); ++r) price += t2.priceMul[r], ++n;
      for (int r : sim.econ.foods()) fprice += t2.priceMul[(size_t)r], ++fn;
    }
    const int bread = sim.econ.grain;
    std::fprintf(f, "%d,%016llx,%d,%d,%d,%d,%.3f,%.1f,%.1f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%d,%d,%.1f,%.1f,%d,%d,%d,%.1f,%.3f,%.1f,%.1f,%.5f,%.5f,%.5f,%.1f\n", s.day, (unsigned long long)h, s.population, s.deaths, s.births, s.children,
                 s.foodDays, s.foodProduced, s.foodConsumed, s.avgHunger, s.avgHealth, s.avgBelonging, s.avgPurpose, s.avgSecurity, s.avgEsteem, s.avgCoin, s.relief, s.promotions, s.tradeChanges, s.goodsSold, s.makerSales,
                 s.orders, s.idleMakers, s.poorMakers, s.hauled, s.order, till, tre, price / n, fprice / fn, bread >= 0 ? (double)sim.world.settlements[0].priceMul[(size_t)bread] : 0.0, took * 1000);
    std::fflush(f);
  }
  if (f) std::fclose(f);
  std::printf("seed=%u days=%d threads=%d gen=%.2f run=%.3f ms/min=%.4f hash=%016llx pop=%d\n", seed, days, sim.pool.size(), gen, run, run * 1000 / (days * 1440.0), (unsigned long long)fingerprint(sim), sim.aliveCount());
#ifdef PAGEANT_SAMPLE
  sampler.dump("samples.txt");
#endif
  PROF_REPORT();
  return 0;
}
