#include "game/app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

#include "core/rng.h"
#include "core/util.h"
#include "game/ui.h"
#include "world/signposts.h"
#include "world/town.h"
#include "rlgl.h"
#ifdef TEST_GOALS_MOBILE
#include "mobile/mobile.h"
#endif

namespace {
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

std::string goalsText(const Sim& sim, const Agent& a) {
  static size_t n = 0;
  if (n == 0) n = goal::atomCount();
  std::string s;
  for (size_t id = 0; id < n; ++id)
    if (sim.minds.wants(a.id, (uint16_t)id)) {
      if (!s.empty()) s += ", ";
      s += goal::name((uint16_t)id);
    }
  return s.empty() ? "(none)" : s;
}

Color levelColor(int level) { return level == 2 ? ui::th.bad : (level == 1 ? ui::th.warn : ui::th.good); }

std::string wrapCsv(const std::string& s, size_t width) {
  // soft-wrap a comma separated list
  std::string out, cur;
  size_t start = 0;
  while (start < s.size()) {
    size_t comma = s.find(", ", start);
    std::string part = comma == std::string::npos ? s.substr(start) : s.substr(start, comma - start);
    if (!cur.empty() && cur.size() + part.size() + 2 > width) {
      out += cur + "\n";
      cur.clear();
    }
    if (!cur.empty()) cur += ", ";
    cur += part;
    if (comma == std::string::npos) break;
    start = comma + 2;
  }
  if (!cur.empty()) out += cur;
  return out;
}

#ifdef TEST_GOALS_MOBILE
constexpr const char *kQuit = "Quit", *kBegin = "Touch the screen to begin";
#else
constexpr const char *kQuit = "Quit to desktop", *kBegin = "Press E, Space or click to begin";
#endif
}  // namespace

static bool traceOn() { static int v = -1; if (v < 0) v = std::getenv("TEST_GOALS_TRACE") ? 1 : 0; return v == 1; }
#define TRACE(...) do { if (traceOn()) { std::fprintf(stderr, __VA_ARGS__); std::fflush(stderr); } } while (0)

// ============================================================ lifecycle

int App::run(int argc, char** argv) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--assets") opt_.assets = next();
    else if (a == "--params") opt_.paramsFile = next();
    else if (a == "--seed") { opt_.seed = (uint32_t)std::strtoul(next().c_str(), nullptr, 10); opt_.hasSeed = true; }
    else if (a == "--play") opt_.autoGenerate = true;
    else if (a == "--fight") opt_.autoGenerate = opt_.fight = true;
    else if (a == "--manor") opt_.autoGenerate = opt_.manor = true;
    else if (a == "--planning") opt_.autoGenerate = opt_.planning = true;
    else if (a == "--wild") { opt_.autoGenerate = true; opt_.wild = next(); }
    else if (a == "--myth") { opt_.autoGenerate = true; opt_.myth = next(); }
    else if (a == "--pet") { opt_.autoGenerate = true; opt_.pet = next(); }
    else if (a == "--at") { opt_.autoGenerate = true; opt_.at = next(); }
    else if (a == "--hour") opt_.hour = std::atoi(next().c_str());
    else if (a == "--day") opt_.dayOfYear = std::atoi(next().c_str());
    else if (a == "--days") { opt_.autoGenerate = true; opt_.days = std::atoi(next().c_str()); }
    else if (a == "--shot") opt_.shot = next();
    else if (a == "--spin") opt_.spin = true;
    else if (a == "--zoom") opt_.zoom = std::max(1.f, (float)std::atof(next().c_str()));
    else if (a == "--demo") { opt_.demoDir = next(); }
    else if (a == "--width") opt_.width = std::atoi(next().c_str());
    else if (a == "--height") opt_.height = std::atoi(next().c_str());
    else if (a == "--help" || a == "-h") {
      std::printf(
          "test_goals - sprite-based 3D fantasy island with GOAL agents\n"
          "  --assets DIR    assets directory (default: auto-detect)\n"
          "  --params FILE   world params xml to load in the editor\n"
          "  --seed N        world seed\n"
          "  --play          skip the editor: generate a world and start at the port town\n"
          "  --fight         like --play, but start face to face with an outlaw, sword in hand\n"
          "  --wild KIND     like --play, but start near a deer, hare, fox, boar, wolf or bear\n"
          "  --manor         like --play, but start before the manor of the ruling house\n"
          "  --myth RACE     like --play, but start near a goblin, orc, dwarf, werewolf, vampire, unicorn or treant\n"
          "  --pet KIND      like --play, but start near a stray cat, dog or mouse\n"
          "  --at PLACE      like --play, but start at hills, plain, farm, plough (behind two oxen), quarrel (two people falling out), theft (you have just stolen from a stall) or theft:again (from people who know you for a thief), boats, ship (the spice ship at the dock), beach, weir, felling (woodcutters in the forest), mountain, summit, lookout, overlook (a town or village from afar; overlook:2 is the next), gorge, climb or climb:gorge (adventurers on a rock face), camp (their camp; try --hour 20), gold (a camp of gold diggers), goldcart (their cart on the way), mint, vault (of a town; try --days 25 for gold in it), cave or chamber (in a cave), horses (on the farm), stables or horsecart,\n"
          "                  at a place of work (building_site), at a building that was finished (built, after some --days),\n"
          "                  or at X,Z,YAW,PITCH; --hour N sets the time, --day N the day of the year\n"
          "                  (0-119, 0 is the first of March), --shot FILE takes a picture there and exits\n"
          "  --zoom N        look through a spyglass that enlarges N times\n"
          "  --spin          with --at: turn round once on the spot as fast as the graphics card can, print how long the frames took, and exit\n"
          "  --planning      like --play, but start with the plans of the town: lots, loans, and what you can have built\n"
          "  --days N        let N days pass before the start (some seconds each)\n"
          "  --demo DIR      run the scripted screenshot tour into DIR and exit\n"
          "  --width N --height N   window size\n");
      return 0;
    }
  }
#ifdef TEST_GOALS_MOBILE
  mobile::startLog();
  if (opt_.assets.empty()) opt_.assets = mobile::unpackAssets();
#ifdef __ANDROID__
  opt_.autoGenerate = true;  // straight into the game
  opt_.width = opt_.height = 0;  // all of the screen
#endif
#endif
  if (opt_.assets.empty()) opt_.assets = util::findAssetsDir();
  if (opt_.assets.empty()) {
    std::fprintf(stderr, "assets/ not found - pass --assets DIR\n");
    return 1;
  }
  init();
  TRACE("[trace] init done, window ready=%d\n", (int)IsWindowReady());
  while (!quit_ && !WindowShouldClose()) {
    update();
    BeginDrawing();
    draw();
    EndDrawing();
    if (!opt_.shot.empty() && scene_ == Scene::Game && ++shotFrames_ > 12) {  // everything around has been made by then
      const Image picture = LoadImageFromScreen();  // TakeScreenshot() would drop the folder
      if (!ExportImage(picture, opt_.shot.c_str())) std::fprintf(stderr, "cannot write %s\n", opt_.shot.c_str());
      UnloadImage(picture);
      quit_ = true;
    }
    if (opt_.spin && scene_ == Scene::Game && !gen_) spin();
    if (!pendingShot_.empty() && pendingShotGo_) {
      TakeScreenshot(pendingShot_.c_str());
      pendingShot_.clear();
      pendingShotGo_ = false;
    }
  }
  TRACE("[trace] loop exited quit_=%d scene=%d demo=%d step=%d\n", (int)quit_, (int)scene_, (int)demo_, demoStep_);
  shutdown();
  return 0;
}

// One frame of --spin.
void App::spin() {
  constexpr size_t kSettle = 30, kFrames = 360;
  spinTimes_.push_back(GetTime());
  sim_.player.yaw += 2 * PI / (float)kFrames;
  if (spinTimes_.size() < kSettle + kFrames + 1) return;
  std::vector<double> ms;
  for (size_t i = kSettle + 1; i < spinTimes_.size(); ++i) ms.push_back(1000 * (spinTimes_[i] - spinTimes_[i - 1]));
  const double mean = 1000 * (spinTimes_.back() - spinTimes_[kSettle]) / (double)ms.size();
  std::sort(ms.begin(), ms.end());
  std::printf("%zu frames of %dx%d: %.1f ms on average (%.0f a second), 1 in 100 over %.1f ms, the slowest %.1f ms\n", ms.size(), GetRenderWidth(), GetRenderHeight(), mean, 1000 / mean, ms[ms.size() * 99 / 100], ms.back());
  quit_ = true;
}

void App::init() {
  SetTraceLogLevel(LOG_WARNING);
  SetConfigFlags(opt_.spin ? FLAG_WINDOW_RESIZABLE : FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
  InitWindow(opt_.width, opt_.height, "test-goals - island of goals");
  if (!opt_.spin) SetTargetFPS(60);
  SetExitKey(KEY_NULL);
  ui::init();
#ifdef TEST_GOALS_MOBILE
  mobile::layout(720.f);
  BeginDrawing();
  ClearBackground({14, 18, 28, 255});
  ui::label("Loading", GetScreenWidth() / 2.f - 40.f, GetScreenHeight() / 2.f - 14.f, 26, ui::th.dim);
  EndDrawing();
#endif

  std::string err;
  if (!sim_.loadAssets(opt_.assets, err)) {
    std::fprintf(stderr, "failed to load assets from %s:\n  %s\n", opt_.assets.c_str(), err.c_str());
    std::exit(1);
  }
  // every trade gets its own villager: the guild's colour and the tool it works with
  std::vector<NpcLook> looks;
  for (const Occupation& o : sim_.jobs.occs) {
    const JobDef& g = sim_.jobs.at(o.guild);
    unsigned rgb = 0x8c8c8c;
    if (g.colour.size() == 7) rgb = (unsigned)std::strtoul(g.colour.c_str() + 1, nullptr, 16);
    bool outdoors = o.at != AT_workshop && o.at != AT_home && o.at != AT_tavern && o.at != AT_temple && o.at != AT_healer && o.at != AT_hall && o.at != AT_household && o.at != AT_market && o.at != AT_doors;
    for (int s : o.sites) {
      const Site& site = sim_.jobs.sites[(size_t)s];
      outdoors |= site.structure >= 0 && town::isYard(sim_.jobs.at(site.guild).structures[(size_t)site.structure].sprite);
    }
    looks.push_back({o.id, g.id, Color{(unsigned char)(rgb >> 16), (unsigned char)(rgb >> 8), (unsigned char)rgb, 255},
                     o.tool >= 0 ? sim_.econ.def(o.tool).id : std::string(), outdoors});
  }
  if (!realm_.loadLines(opt_.assets, &err)) {
    std::fprintf(stderr, "failed to load the lines of the goblins and their like:\n  %s\n", err.c_str());
    std::exit(1);
  }
  if (!atlas_.build()) {
    std::fprintf(stderr, "sprite atlas failed\n");
    std::exit(1);
  }
#ifdef TEST_GOALS_MOBILE
  mobile::tune(renderer_.tune);
#endif
  if (!renderer_.init(&atlas_, &err)) {
    std::fprintf(stderr, "renderer init failed: %s\n", err.c_str());
    std::exit(1);
  }
  renderer_.setLooks(looks);
  initSound();
  params_ = WorldParams{};
  std::string def = util::pathJoin(opt_.assets, "params/default.xml");
  if (util::fileExists(def)) params_.load(def);
  if (!opt_.paramsFile.empty()) loadParamsFile(opt_.paramsFile);
  if (opt_.hasSeed) params_.seed = opt_.seed;
  seedText_ = std::to_string(params_.seed);
  logView_ = sim_.log.snapshot();
  if (!opt_.demoDir.empty()) {
    demo_ = true;
    demoDir_ = opt_.demoDir;
    params_.seed = opt_.hasSeed ? opt_.seed : params_.seed;
  }
  TRACE("[trace] init: demo=%d auto=%d assets=%s\n", (int)demo_, (int)opt_.autoGenerate, opt_.assets.c_str());
  if (opt_.autoGenerate || demo_) startGeneration(true);
}

void App::shutdown() {
  if (gen_) {
    if (gen_->thread.joinable()) gen_->thread.join();
    gen_.reset();
  }
  sim_.stopWatcher();
  closeSound();
  renderer_.unload();
  atlas_.unload();
  if (IsWindowReady()) CloseWindow();
}

void App::toast(const std::string& text, int level) {
  toasts_.push_back({text, GetTime(), level});
  if (toasts_.size() > 6) toasts_.erase(toasts_.begin());
}

void App::update() {
  dt_ = std::min(GetFrameTime(), 0.1f);
  fps_ = fps_ * 0.92f + (1.f / std::max(0.0001f, dt_)) * 0.08f;
  if (GetTime() - lastLogPoll_ > 0.2) {
    logView_ = sim_.log.snapshot();
    lastLogPoll_ = GetTime();
  }
#ifdef TEST_GOALS_MOBILE
  mobile::measure(GetFrameTime());
  {
    const bool play = scene_ == Scene::Game && modal_ == Modal::None && !showIntro_ && !tree_;
    mobile::layout(scene_ == Scene::Game && modal_ == Modal::None ? 600.f : 720.f);
    mobile::touchFrame(play ? mobile::Mode::Play : mobile::Mode::Menu, sim_.player.weaponDrawn);
  }
#endif
  if (gen_) pollGeneration();
  if (gen_) TRACE("[trace] still have gen after poll\n");
  if (scene_ == Scene::Editor) updateEditor(dt_);
  else updateGame(dt_);
  updateSound(dt_);
  // expire toasts
  double now = GetTime();
  toasts_.erase(std::remove_if(toasts_.begin(), toasts_.end(), [&](const Toast& t) { return now - t.t0 > 5.0; }), toasts_.end());
  if (demo_) demoStep(dt_);
  applyCursor();
}

void App::draw() {
  if (scene_ == Scene::Editor) drawEditor();
  else drawGame();
  if (!pendingShot_.empty()) {
    pendingShotT_ -= dt_;
    if (pendingShotT_ <= 0.f) pendingShotGo_ = true;
  }
}

void App::applyCursor() {
  bool needCursor = (scene_ == Scene::Editor) || modal_ != Modal::None || showIntro_;
  if (needCursor && cursorLocked_) {
    EnableCursor();
    cursorLocked_ = false;
  } else if (!needCursor && !cursorLocked_) {
    DisableCursor();
    cursorLocked_ = true;
  }
}

// ============================================================ editor

void App::randomiseSeed() {
  uint64_t t = (uint64_t)(GetTime() * 1000.0) ^ ((uint64_t)GetRandomValue(0, 1 << 30) << 20);
  params_.seed = (uint32_t)(hash64(t) & 0x7FFFFFFF);
  seedText_ = std::to_string(params_.seed);
}

void App::loadParamsFile(const std::string& path) {
  if (params_.load(path)) {
    seedText_ = std::to_string(params_.seed);
    toast("Loaded parameters from " + path, 0);
  } else {
    toast("Could not load " + path, 2);
  }
}

void App::startGeneration(bool thenPlay) {
  if (generating()) return;
  // apply seed text
  if (!seedText_.empty()) params_.seed = (uint32_t)std::strtoul(seedText_.c_str(), nullptr, 10);
  params_.townPopulationMax = std::max(params_.townPopulationMax, params_.townPopulationMin);
  genStart_ = util::nowSeconds();
  gen_ = std::make_unique<GenJob>();
  gen_->params = params_;
  gen_->playAfter = thenPlay;
  gen_->running = true;
  gen_->done = false;
  gen_->ok = false;
  gen_->progress = 0;
  gen_->t0 = genStart_;
  shownProgress_ = 0.f;
  GenJob* job = gen_.get();
  Sim* sim = &sim_;
  if (gen_->thread.joinable()) gen_->thread.join();
  gen_->thread = std::thread([job, sim]() {
    WorldGenHooks hooks;
    hooks.status = [job](const std::string& msg) {
      std::lock_guard<std::mutex> lk(job->mu);
      job->status = msg;
    };
    std::string err;
    bool ok = sim->createWorld(job->params, &err, &job->progress, &hooks);
    job->err = err;
    if (ok) {
      std::vector<uint8_t> rgb;
      paintMap(sim->world, rgb);
      std::lock_guard<std::mutex> lk(job->mu);
      job->previewRgb = std::move(rgb);
      job->previewSize = sim->world.S;
    }
    job->ok = ok;
    job->t1 = util::nowSeconds();
    job->done = true;
    job->running = false;
  });
}

void App::pollGeneration() {
  if (!gen_ || !gen_->done.load()) return;
  if (gen_->thread.joinable()) gen_->thread.join();
  if (gen_->ok.load()) {
    {
      std::lock_guard<std::mutex> lk(gen_->mu);
      previewRgb_ = gen_->previewRgb;
      previewSize_ = gen_->previewSize;
    }
    previewValid_ = !previewRgb_.empty();
    if (previewValid_) renderer_.adoptPreview(previewRgb_, previewSize_);
    genMs_ = (gen_->t1 - gen_->t0) * 1000.0;
    stats_ = sim_.worldStats;
    haveStats_ = true;
    toast(util::fmt("Island generated in %.2f s (%d agents, %d buildings)", gen_->t1 - gen_->t0, (int)sim_.agents.size(),
                    (int)sim_.world.buildings.size()),
          0);
    bool play = gen_->playAfter.load();
    gen_.reset();
    if (play && !demo_) enterGame();  // the demo photographs the preview first, then enters by itself
  } else {
    std::string e = gen_->err;
    gen_.reset();
    toast("Generation failed: " + e, 2);
  }
}

void App::updateEditor(float dt) {
  if (generating()) {
    shownProgress_ += (std::max(0, gen_->progress.load()) - shownProgress_) * std::min(1.f, dt * 5.f);
  }
  // live preview of progress for the demo
  if (demo_ && generating() && !demoShotProgress_ && gen_->progress.load() >= 30) {
    demoShotProgress_ = true;
    pendingShot_ = util::pathJoin(demoDir_, "01_generating.png");
    pendingShotT_ = 0.02f;
  }
}

void App::drawEditor() {
  const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
  ClearBackground({14, 18, 28, 255});
  // background wash
  DrawRectangleGradientV(0, 0, (int)W, (int)H, {20, 28, 44, 255}, {10, 12, 20, 255});

  // top bar
  ui::label("TEST-GOALS", 20, 14, 26, ui::th.accent);
  ui::label("Procedural island generator  ·  one city, five towns, forests, farms and rivers", 190, 22, 17, ui::th.dim);
  if (ui::button({W - 108, 12, 92, 32}, "Quit")) { TRACE("[trace] editor Quit clicked\n"); quit_ = true; }

  // left parameter panel
  Rectangle left{16, 60, 420, H - 76};
  ui::panel(left);
  DrawLineEx({left.x + 14, left.y + 42}, {left.x + left.width - 14, left.y + 42}, 1.0f, ui::th.border);
  ui::label("World parameters", left.x + 16, left.y + 11, 20, ui::th.accent);

  float footerH = 116.f;
  Rectangle scrollArea{left.x + 10, left.y + 48, left.width - 20, left.height - 48 - footerH};
  bool hovScroll = ui::hovered(scrollArea) && !generating();
  if (hovScroll) editorScroll_ -= GetMouseWheelMove() * 42.f;

  BeginScissorMode((int)scrollArea.x, (int)scrollArea.y, (int)scrollArea.width, (int)scrollArea.height);
  float x = scrollArea.x + 6, w = scrollArea.width - 12;
  float y = scrollArea.y - editorScroll_ + 4;
  auto row = [&]() {
    float r = y;
    y += 52;
    return r;
  };
  auto section = [&](const char* name) {
    y += 6;
    ui::label(name, x, y, 16, ui::th.accent2);
    DrawLineEx({x, y + 20}, {x + w, y + 20}, 1.0f, {50, 58, 76, 255});
    y += 28;
  };
  bool disabled = generating();
  auto sF = [&](const char* label, float& v, float lo, float hi, int dec, const char* suffix = "") {
    float r = row();
    if (disabled) {
      ui::label(label, x, r + 1, 16, ui::th.faint);
      ui::labelf(x, r + 22, 16, ui::th.faint, "%.*f%s", dec, (double)v, suffix);
      return;
    }
    ui::sliderF({x, r, w, 48}, label, v, lo, hi, dec, suffix);
  };
  auto sI = [&](const char* label, int& v, int lo, int hi) {
    float r = row();
    if (disabled) {
      ui::label(label, x, r + 1, 16, ui::th.faint);
      ui::labelf(x, r + 22, 16, ui::th.faint, "%d", v);
      return;
    }
    ui::sliderI({x, r, w, 48}, label, v, lo, hi);
  };

  // seed row
  {
    float r = row();
    ui::label("Seed", x, r + 6, 16, ui::th.dim);
    std::string tmp = seedText_;
    if (!disabled) {
      bool committed = false;
      ui::textInput({x + 54, r + 2, w - 54 - 112, 34}, "seed", tmp, 10, true, &committed);
      seedText_ = tmp;
      if (ui::button({x + w - 104, r + 2, 104, 34}, "Randomise")) randomiseSeed();
    } else {
      ui::label(tmp.c_str(), x + 60, r + 8, 18, ui::th.faint);
    }
  }

  section("Land");
  sF("Island radius", params_.islandRadius, 0.50f, 0.98f, 3);
  sF("Coastline roughness", params_.coastRoughness, 0.0f, 1.1f, 2);
  sF("Mountains", params_.mountains, 0.0f, 1.0f, 2);
  sI("World size (cells per side)", params_.size, 512, 1536);
  sF("Cell size (metres)", params_.cellMeters, 20.f, 48.f, 0, " m");

  section("Settlements");
  sI("Cities", params_.cityCount, 0, 2);
  sI("Towns", params_.townCount, 1, 9);
  sI("City population", params_.cityPopulation, 600, 8000);
  sI("Town population (min)", params_.townPopulationMin, 300, 3000);
  sI("Town population (max)", params_.townPopulationMax, 300, 4000);
  sI("Farm workers to a village (0: none)", params_.villagePeople, 0, 400);
  sF("Minimum town spacing", params_.minTownSpacing, 0.06f, 0.30f, 3);
  sF("Road network density", params_.roadNetwork, 0.0f, 1.0f, 2);

  section("Countryside");
  sF("Forest coverage", params_.forestCoverage, 0.0f, 0.85f, 2);
  sF("Farm belt", params_.farmBelt, 0.0f, 1.0f, 2);
  sI("Rivers", params_.riverCount, 0, 14);
  sF("River width", params_.riverWidth, 1.0f, 4.0f, 2);

  section("Starting stocks");
  sF("Initial food (days)", params_.initialFoodDays, 0.0f, 120.0f, 0);
  sF("Initial goods (days)", params_.initialGoodsDays, 0.0f, 120.0f, 0);

  y += 6;
  ui::labelf(x, y, 15, ui::th.faint, "Map: %.1f km x %.1f km  (%.0f km2)", params_.size * params_.cellMeters / 1000.f,
             params_.size * params_.cellMeters / 1000.f, (double)params_.size * params_.cellMeters * params_.size * params_.cellMeters / 1e6);
  y += 22;
  EndScissorMode();
  // scroll hint
  float contentBottom = y + editorScroll_;
  float contentH = contentBottom - scrollArea.y;
  if (contentH > scrollArea.height) {
    float t = clampf((editorScroll_) / (contentH - scrollArea.height), 0.f, 1.f);
    float trackH = scrollArea.height;
    float thumbH = std::max(30.f, trackH * scrollArea.height / contentH);
    DrawRectangleRounded({scrollArea.x + scrollArea.width - 4, scrollArea.y + t * (trackH - thumbH), 3, thumbH}, 0.5f, 6, {80, 90, 110, 200});
  }

  // footer buttons
  float by = left.y + left.height - footerH + 10;
  float bw = (left.width - 40) / 2;
  bool gen = generating();
  if (ui::button({left.x + 14, by, bw, 40}, gen ? "Generating..." : "Generate", !gen, false)) startGeneration(false);
  if (ui::button({left.x + 26 + bw, by, bw, 40}, "Generate & Play", !gen, true)) startGeneration(true);
  by += 48;
  if (ui::button({left.x + 14, by, bw, 36}, "Save params", !gen)) {
    std::string p = util::pathJoin(opt_.assets, "params/current.xml");
    params_.save(p);
    toast("Saved " + p, 0);
  }
  if (ui::button({left.x + 26 + bw, by, bw, 36}, "Load params", !gen)) {
    std::string p = util::pathJoin(opt_.assets, "params/current.xml");
    if (util::fileExists(p)) loadParamsFile(p);
    else toast("No saved params/current.xml yet", 1);
  }
  by += 42;
  if (ui::button({left.x + 14, by, bw, 32}, "Reset defaults", !gen)) {
    loadParamsFile(util::pathJoin(opt_.assets, "params/default.xml"));
  }
  if (ui::button({left.x + 26 + bw, by, bw, 32}, "About / help", !gen)) {
    toast("Edit parameters, Generate, then Generate & Play.  F1 in game = debug, H = help", 0);
  }

  // preview panel
  Rectangle right{452, 60, W - 468, H - 76};
  drawEditorPreview(right);
}

void App::drawEditorPreview(Rectangle area) {
  ui::panel(area);
  DrawLineEx({area.x + 14, area.y + 42}, {area.x + area.width - 14, area.y + 42}, 1.0f, ui::th.border);
  ui::label("Island preview", area.x + 16, area.y + 11, 20, ui::th.accent);

  float bottomH = 168.f;
  Rectangle body{area.x + 16, area.y + 50, area.width - 32, area.height - 50 - bottomH};
  float side = std::min(body.width, body.height);
  Rectangle sq{body.x + (body.width - side) * 0.5f, body.y + (body.height - side) * 0.5f, side, side};

  bool gen = generating();
  if (gen) {
    // ---- live progress view
    GenJob* job = gen_.get();
    std::string status;
    {
      std::lock_guard<std::mutex> lk(job->mu);
      status = job->status.empty() ? "Preparing..." : job->status;
    }
    double elapsed = util::nowSeconds() - job->t0;
    float cx = body.x + body.width * 0.5f;
    float cy = body.y + 70.f;
    // animated ring
    float spin = (float)GetTime() * 160.f;
    for (int k = 0; k < 12; ++k) {
      float a0 = (spin + k * 30.f) * DEG2RAD, a1 = a0 + 16.f * DEG2RAD;
      float r0 = 34.f, r1 = 52.f;
      Color c = ui::th.accent;
      c.a = (unsigned char)(60 + 190 * (k / 11.f));
      DrawTriangle({cx + std::cos(a0) * r0, cy + std::sin(a0) * r0}, {cx + std::cos(a1) * r0, cy + std::sin(a1) * r0},
                   {cx + std::cos(a0) * r1, cy + std::sin(a0) * r1}, c);
      DrawTriangle({cx + std::cos(a1) * r0, cy + std::sin(a1) * r0}, {cx + std::cos(a1) * r1, cy + std::sin(a1) * r1},
                   {cx + std::cos(a0) * r1, cy + std::sin(a0) * r1}, c);
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "%d%%", (int)std::lround(shownProgress_));
    ui::labelIn(buf, {cx - 60, cy - 14, 120, 28}, 26, ui::th.text, 1);
    ui::labelIn("Shaping the island", {body.x, cy + 74, body.width, 30}, 26, ui::th.accent, 1);
    ui::labelIn(status.c_str(), {body.x, cy + 108, body.width, 26}, 20, ui::th.text, 1);
    Rectangle bar{body.x + body.width * 0.12f, cy + 144, body.width * 0.76f, 20};
    ui::progress(bar, shownProgress_ / 100.f, ui::th.accent);
    ui::labelf(body.x, cy + 172, 16, ui::th.dim, "elapsed %.2f s   ·   seed %u   ·   %d cells x %d   ·   %d threads", elapsed, job->params.seed,
               job->params.size, job->params.size, sim_.pool.size());
    // stage log lines streamed from the generator
    float ly = cy + 204;
    Rectangle logBox{body.x + body.width * 0.08f, ly, body.width * 0.84f, body.y + body.height - ly - 6};
    ui::panel(logBox);
    ui::label("Generator log", logBox.x + 12, logBox.y + 8, 15, ui::th.accent2);
    float ty = logBox.y + 30;
    std::vector<util::LogEntry> recent;
    for (auto& e : logView_)
      if (e.t >= job->t0 - 0.05) recent.push_back(e);
    int startIdx = std::max(0, (int)recent.size() - (int)((logBox.height - 36) / 21));
    for (int i = startIdx; i < (int)recent.size(); ++i) {
      auto& e = recent[(size_t)i];
      Color c = e.level == 2 ? ui::th.bad : (e.level == 1 ? ui::th.warn : ui::th.text);
      ui::labelf(logBox.x + 12, ty, 15, c, "%5.2fs  %s", e.t - job->t0, e.msg.c_str());
      ty += 21;
    }
    return;
  }

  if (previewValid_ && renderer_.mapTex().id) {
    Texture2D tex = renderer_.mapTex();
    Rectangle src{0, 0, (float)tex.width, (float)tex.height};
    DrawRectangleRounded({sq.x - 3, sq.y - 3, sq.width + 6, sq.height + 6}, 0.02f, 6, {36, 42, 58, 255});
    DrawTexturePro(tex, src, sq, {0, 0}, 0, WHITE);
    DrawRectangleLinesEx(sq, 1.5f, ui::th.border);
    // compass
    ui::labelIn("N", {sq.x, sq.y + 4, sq.width, 20}, 16, {255, 255, 255, 200}, 1);
    // settlement markers + names
    for (auto& s : sim_.world.settlements) {
      Vector2 p{sq.x + (s.center.x / sim_.world.worldSizeMeters()) * sq.width, sq.y + (s.center.y / sim_.world.worldSizeMeters()) * sq.height};
      DrawCircleV(p, s.isCity ? 5.f : 3.5f, s.isPort ? Color{120, 200, 255, 255} : Color{255, 232, 180, 255});
      DrawCircleLinesV(p, s.isCity ? 7.f : 5.f, {20, 20, 26, 220});
      std::string nm = s.name + (s.isPort ? " (port)" : "");
      int tw = (int)ui::textW(nm.c_str(), 15);
      int tx = (int)std::min(std::max((float)(p.x + 8), sq.x + 4), sq.x + sq.width - tw - 4);
      int tyy = (int)std::min(std::max((float)(p.y - 8), sq.y + 4), sq.y + sq.height - 20);
      DrawRectangle(tx - 3, tyy - 1, tw + 6, 19, {10, 12, 18, 170});
      ui::label(nm.c_str(), (float)tx, (float)tyy, 15, ui::th.text);
    }
  } else {
    DrawRectangleRounded(sq, 0.02f, 6, {18, 21, 30, 255});
    DrawRectangleRoundedLinesEx(sq, 0.02f, 6, 1.0f, ui::th.border);
    ui::labelIn("No island yet", {sq.x, sq.y + sq.height * 0.5f - 40, sq.width, 34}, 28, ui::th.dim, 1);
    ui::labelIn("Set the parameters on the left, then press Generate", {sq.x, sq.y + sq.height * 0.5f, sq.width, 26}, 18, ui::th.faint, 1);
    ui::labelIn("A full run takes a couple of seconds on all cores", {sq.x, sq.y + sq.height * 0.5f + 28, sq.width, 26}, 18, ui::th.faint, 1);
  }

  // stats strip
  float sy = area.y + area.height - bottomH + 10;
  float sx = area.x + 18;
  if (haveStats_) {
    ui::labelf(sx, sy, 19, ui::th.text, "Seed %u  ·  %d cells x %.0f m = %.1f km per side  ·  %.2f s to generate", params_.seed, sim_.world.S,
               (double)params_.cellMeters, sim_.world.worldSizeMeters() / 1000.0, genMs_ / 1000.0);
    ui::labelf(sx, sy + 28, 18, ui::th.text, "Population %d  ·  %d buildings  ·  %d settlements (%d city, %d towns), %d villages  ·  port: %s",
               stats_.population, stats_.buildings, (int)sim_.world.settlements.size(), sim_.world.cityIndex >= 0 ? 1 : 0, stats_.towns, stats_.villages,
               sim_.world.portIndex >= 0 ? sim_.world.settlements[(size_t)sim_.world.portIndex].name.c_str() : "-");
    ui::labelf(sx, sy + 56, 18, ui::th.text, "Land %.0f km2  ·  forest %.0f%%  ·  farm %.0f%%  ·  roads %.0f km  ·  river cells %d", stats_.landKm2,
               stats_.forestPct, stats_.farmPct, stats_.roadKm, (int)stats_.riverCells);
    ui::labelf(sx, sy + 84, 18, ui::th.good, "Initial stocks: %.0f days of food for everyone  ·  %d agents ready to live", (double)stats_.foodDays,
               stats_.population);
  } else {
    ui::label("Generate a world to see population, forest and farmland statistics here.", sx, sy + 8, 18, ui::th.dim);
  }
  // legend
  struct Leg {
    const char* name;
    Color c;
  };
  Leg legs[] = {{"Sea", {44, 110, 160, 255}}, {"Forest", {52, 100, 52, 255}}, {"Farm", {186, 158, 74, 255}}, {"Town", {140, 128, 112, 255}},
                {"Road", {164, 136, 96, 255}}, {"River", {62, 150, 196, 255}}, {"Mountains", {196, 198, 204, 255}}};
  float lx = sx;
  float lyy = sy + 118;
  for (auto& l : legs) {
    DrawRectangleRounded({lx, lyy + 3, 16, 16}, 0.25f, 4, l.c);
    ui::label(l.name, lx + 22, lyy, 16, ui::th.dim);
    lx += 32 + ui::textW(l.name, 16);
  }
}

// ============================================================ game scene

void App::enterGame() {
  TRACE("[trace] enterGame\n");
  if (opt_.days > 0 && !demo_) sim_.advance(std::exchange(opt_.days, 0) * Sim::kMinutesPerDay);
  scene_ = Scene::Game;
  modal_ = Modal::None;
  std::vector<std::string> guilds;
  for (int j = 0; j < sim_.jobs.count(); ++j) guilds.push_back(sim_.jobs.at(j).id);
  renderer_.setGuilds(std::move(guilds));
  std::vector<std::string> wares;
  for (const ResourceDef& d : sim_.econ.all()) wares.push_back(d.id);
  renderer_.setWares(wares);
  const double t0 = GetTime();
  renderer_.setWorld(sim_.world);
  TRACE("[trace] world made in %.0f ms\n", 1000 * (GetTime() - t0));
  combat_.reset(sim_);
  wild_.reset(sim_);
  birds_.reset(sim_);
  renderer_.perches.clear();
  realm_.reset(sim_);
  renderer_.camps.clear();
  for (const myth::Band& b : realm_.bands())
    if (!b.tents.empty()) renderer_.camps.push_back(b.home);
  for (const ClimbSite& c : sim_.world.climbs) renderer_.camps.push_back(c.camp);
  for (const Lode& l : sim_.world.lodes) renderer_.camps.push_back(l.camp), renderer_.camps.push_back(l.at);
  tows_.clear(), led_.clear(), horsesHere_.clear();
  parley_ = {};
  combat_.setBeasts(&wild_, &realm_);
  soundscape_.reset();
  playerY_ = sim_.player.y;
  crowd_.radius = renderer_.tune.npcRadius + 30.f;
  crowd_.reset(sim_);
  town_.reset(sim_, crowd_);
  herds_.reset(sim_, crowd_);
  speed_ = 1;
  simAccum_ = 0;
  showIntro_ = !demo_;
  introT_ = 0;
  if (demo_) sim_.setHour(9);
  camera_.up = {0, 1, 0};
  camera_.fovy = 68;
  camera_.projection = CAMERA_PERSPECTIVE;
  if (!previewValid_) {
    paintMap(sim_.world, previewRgb_);
    previewSize_ = sim_.world.S;
    previewValid_ = true;
  }
  haveStats_ = true;
  stats_ = sim_.worldStats;
  updateCamera();
  // before the days that some of these live through, so that what is built meanwhile is seen
  lastBuildingCount_ = sim_.world.buildings.size();
  buildingsSeen_ = sim_.planning.revision;
  if (opt_.fight && !demo_) startAtOutlaw();
  else if (!opt_.wild.empty() && !demo_) startAtAnimal(opt_.wild);
  else if (opt_.manor && !demo_) startAtManor();
  else if (opt_.planning && opt_.at.empty() && !demo_) startAtTownHall();
  else if (!opt_.myth.empty() && !demo_) startAtMyth(opt_.myth);
  else if (!opt_.pet.empty() && !demo_) startAtPet(opt_.pet);
  else if (!opt_.at.empty() && !demo_) {
    const bool point = opt_.at.rfind("item:", 0) == 0, theft = opt_.at == "theft" || opt_.at == "theft:again";
    startAtPlace(theft ? "stall" : point ? opt_.at.substr(5) : opt_.at);
    if (point) pointAtItem();
    if (theft) startAtTheft(opt_.at == "theft:again");
    if (opt_.planning) startAtTownHall();  // of the town of that place, as the days have left it
  }
  newsSeen_ = sim_.minute();
  TRACE("[trace] enterGame done: scene=%d intro=%d pos=(%.1f,%.1f,%.1f) cam=(%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f)\n", (int)scene_, (int)showIntro_, sim_.player.pos.x, playerY_, sim_.player.pos.y, camera_.position.x, camera_.position.y, camera_.position.z, camera_.target.x, camera_.target.y, camera_.target.z);
}

void App::openEditorFromGame() {
  modal_ = Modal::None;
  scene_ = Scene::Editor;
  if (gen_) {
    if (gen_->thread.joinable()) gen_->thread.join();
    gen_.reset();
  }
}

float App::dayFactor() const {
  float h = sim_.hour() + sim_.minuteOfHour() / 60.f;
  return clampf((h - 5.0f) / 2.0f, 0.f, 1.f) * clampf((21.0f - h) / 2.0f, 0.f, 1.f);
}

std::string App::clockString() const {
  int h = sim_.hour(), m = sim_.minuteOfHour();
  const char* days[] = {"Moonday", "Tidesday", "Wyrdsday", "Thorsday", "Freyday", "Saturnday", "Sunday"};
  return util::fmt("%s  ·  day %d  ·  %02d:%02d", days[sim_.day() % 7], sim_.day() + 1, h, m);
}

std::string App::seasonName() const {
  static const char* s[] = {"Spring", "Summer", "Autumn", "Winter"};
  return s[sim_.season() & 3];
}

const Building* App::nearestGuildHall(float maxDist) const { return sim_.hallNearPlayer(maxDist); }

void App::setModal(Modal m) {
  modal_ = m;
  leaveArmed_ = false;
  if (m == Modal::None) return;
  // recentre the cursor so the user does not have to hunt for it
  SetMousePosition(GetScreenWidth() / 2, GetScreenHeight() / 2);
}

void App::closeModal() {
  if (modal_ == Modal::Talk) leaveTalk();
  if (modal_ == Modal::Parley) realm_.endParley(parley_);
  if (modal_ == Modal::Pause) {
    modal_ = Modal::None;
    return;
  }
  modal_ = Modal::None;
}

int App::stallNearPlayer(float within) const {
  int best = -1;
  float bd = within;
  for (auto& b : sim_.world.buildings) {
    if (b.kind != BK_stall || b.stallRes < 0) continue;
    float d = dist(sim_.player.pos, b.doorX != 0 || b.doorY != 0 ? Vec2{b.doorX, b.doorY} : Vec2{b.x, b.y});
    float dc = dist(sim_.player.pos, {b.x, b.y}) - std::max(b.w, b.d) * 0.5f;
    float dd = std::min(d, std::max(0.f, dc));
    if (dd < bd) {
      bd = dd;
      best = b.id;
    }
  }
  return best;
}

void App::interact() {
  if (sim_.player.cave < 0 && (startParley() || startPet() || startTalk() || interactPlace())) return;
  toast("Nobody to talk to here. Walk up to a villager, a cat or a dog, a guild hall door or a market stall.", 0);
}

bool App::interactPlace() {
  int job = sim_.guildHallNearPlayer(12.f);
  if (job >= 0 && sim_.jobs.at(job).closed) {
    courtSeat_ = sim_.player.settlement;
    setModal(Modal::Court);
    return true;
  }
  if (job >= 0) {
    guildJob_ = job;
    guildMsg_.clear();
    guildMsgLevel_ = 0;
    setModal(Modal::Guild);
    return true;
  }
  int stall = stallNearPlayer();
  if (stall >= 0) {
    marketStall_ = stall;
    marketMsg_.clear();
    setModal(Modal::Market);
    return true;
  }
  return false;
}

void App::updateCamera() {
  Player& pl = sim_.player;
  float cy = std::cos(pl.pitch), sy = std::sin(pl.pitch);
  Vector3 dir{std::cos(pl.yaw) * cy, sy, std::sin(pl.yaw) * cy};
  Vector3 head{pl.pos.x, playerY_ + 1.62f, pl.pos.y};
  if (!pl.thirdPerson) {
    camera_.position = head;
    camera_.target = {head.x + dir.x, head.y + dir.y, head.z + dir.z};
    camera_.fovy = 74.f;
  } else {
    // the camera backs off until a wall is in the way
    const World& w = sim_.world;
    const int in = w.insideOf(pl.pos.x, pl.pos.y);
    float d = 0.3f;
    int floor = pl.floor;  // where the camera is, which may be further up or down the stairs
    const float feet = playerY_ + 0.3f;
    while (d < 5.8f && !w.blocked(head.x - dir.x * (d + 0.15f), head.z - dir.z * (d + 0.15f), 0.12f, false, floor)) {
      if (pl.cave >= 0 && w.rockAt(head.x - dir.x * (d + 0.15f), head.z - dir.z * (d + 0.15f), feet, 0.9f)) break;
      d += 0.15f;
      floor = w.floorAt(head.x - dir.x * d, head.z - dir.z * d, floor);
    }
    cameraClose_ = d < 1.1f;
    if (cameraClose_) d = 0.05f, floor = pl.floor;
    const float lift = std::min(1.0f, d * 0.17f);
    Vector3 pos{head.x - dir.x * d, head.y - dir.y * d + lift, head.z - dir.z * d};
    int cave = -1;
    float th = w.standingAt(pos.x, pos.z, pl.cave >= 0 ? head.y : pos.y, floor, &cave);
    if (pos.y < th + 0.5f) pos.y = th + 0.5f;
    if (pos.y < 0.9f) pos.y = 0.9f;
    if (cave >= 0) pos.y = std::max(th + 0.5f, std::min(pos.y, w.caves[(size_t)cave].at(pos.x, pos.z).roof - 0.75f));
    if (in >= 0) {
      const Building& b = w.buildings[(size_t)in];
      const Vec2 l = b.toLocal(pos.x, pos.z);
      const Stairs& st = b.stairs;
      if (b.twoFloors() && l.x > st.u0 && l.x < st.u1 && l.y > st.v0) floor = 1;  // over the stairs it is open to the upper ceiling
      pos.y = std::min(pos.y, floorLevel(b, floor) + ceilingHeight(b, floor) - 0.3f);
    }
    camera_.position = pos;
    camera_.target = {head.x + dir.x * 3.f, head.y + dir.y * 3.f - 0.15f, head.z + dir.z * 3.f};
    if (pl.weaponDrawn && !cameraClose_) {  // over the shoulder, so that one's own back does not hide the enemy
      const float sx = -std::sin(pl.yaw) * 1.1f, sz = std::cos(pl.yaw) * 1.1f;
      if (!w.blocked(pos.x + sx, pos.z + sz, 0.15f, false, floor) && (pl.cave < 0 || !w.rockAt(pos.x + sx, pos.z + sz, feet, 0.9f))) {
        camera_.position.x += sx, camera_.position.z += sz;
        camera_.target.x += sx, camera_.target.z += sz;
        if (in < 0 && pl.cave < 0) camera_.position.y += 0.8f;
      }
    }
    camera_.fovy = 64.f;
  }
  if (opt_.zoom > 1.f) camera_.fovy = 2.f * RAD2DEG * std::atan(std::tan(camera_.fovy * 0.5f * DEG2RAD) / opt_.zoom);
}

constexpr float kSteepest = 1.0f;  // rise over run that one can still walk up

void App::updatePlayer(float dt) {
  Player& pl = sim_.player;
  const World& w = sim_.world;
  // mouse look
  Vector2 md = GetMouseDelta();
  float sens = 0.0026f;
  pl.yaw += md.x * sens;
  pl.pitch -= md.y * sens;
  pl.pitch = clampf(pl.pitch, -1.2f, 1.2f);
  if (pl.yaw > PI) pl.yaw -= 2 * PI;
  if (pl.yaw < -PI) pl.yaw += 2 * PI;

  float f = 0, s = 0;
  if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) f += 1;
  if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) f -= 1;
  if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) s += 1;
  if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) s -= 1;
  bool sprint = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
#ifdef TEST_GOALS_MOBILE
  const Vector2 stick = mobile::stick();
  f += stick.y, s += stick.x;
  sprint |= mobile::running();
#endif
  float fx = std::cos(pl.yaw), fz = std::sin(pl.yaw);
  float rx = -fz, rz = fx;
  float dx = fx * f + rx * s, dz = fz * f + rz * s;
  float len = std::sqrt(dx * dx + dz * dz);
  float groundH = w.standingAt(pl.pos.x, pl.pos.y, playerY_, pl.floor);
  float speed = sprint ? 9.2f : 4.8f;
  if (w.insideOf(pl.pos.x, pl.pos.y) >= 0) speed = std::min(speed * 0.62f, 3.6f);
  if (groundH < 0.35f) speed *= 0.55f;  // wading
  if (pl.cave < 0 && sim_.playerHas(sim_.econ.maps) > 0) {  // as Sim::pace
    bool town = false;
    for (const Settlement& q : w.settlements) town |= dist2(pl.pos, q.center) < q.radius * q.radius;
    if (!town) speed *= Sim::kChartPace;
  }
  speed *= combat_.playerSpeed();
#ifdef TEST_GOALS_MOBILE
  if (const float push = std::hypot(stick.x, stick.y); push > 0.f && !sprint) speed *= std::max(0.3f, push);
#endif
  if (len > 0.001f) {
    dx /= len;
    dz /= len;
    if (pl.cave < 0 && w.insideOf(pl.pos.x, pl.pos.y) < 0) {  // uphill is slow going
      const float rise = w.surfaceAt(pl.pos.x + dx, pl.pos.y + dz) - w.surfaceAt(pl.pos.x, pl.pos.y);
      speed /= 1.f + 0.9f * std::max(0.f, rise - 0.08f);
    }
    float nx = pl.pos.x + dx * speed * dt, nz = pl.pos.y + dz * speed * dt;
    float pad = 24.f, ws = w.worldSizeMeters() - pad;
    nx = clampf(nx, pad, ws);
    nz = clampf(nz, pad, ws);
    float nh = w.heightAt(nx, nz);
    if (nh > -1.0f) {  // cannot walk into deep water
      const float kBody = 0.28f;
      // someone already caught in a wall or a chair may always walk out of it
      auto blocked = [&](float x, float z) {
        if (w.blocked(x, z, kBody, true, pl.floor) || realm_.inTent({x, z}, kBody) || (pl.cave < 0 && sim_.tables.hit({x, z}, kBody))) return true;
        if (w.rockAt(x, z, playerY_, kBody + 0.3f)) return true;
        if (pl.settlement < 0) return false;
        const std::vector<StreetLantern>& posts = w.settlements[(size_t)pl.settlement].lanterns;
        return std::any_of(posts.begin(), posts.end(), [&](const StreetLantern& l) { return dist2(l.pos, {x, z}) < 0.4f * 0.4f; });
      };
      const bool stuck = blocked(pl.pos.x, pl.pos.y);
      const float from = w.surfaceAt(pl.pos.x, pl.pos.y);
      auto cliff = [&](float x, float z) {  // too steep to climb; down is always possible
        const float step = dist(pl.pos, {x, z}), up = w.surfaceAt(x, z);
        return pl.cave < 0 && playerY_ < up && playerY_ > from - 0.3f && up - from > kSteepest * step;
      };
      auto free = [&](float x, float z) { return stuck || (!blocked(x, z) && !cliff(x, z)); };
      if (free(nx, nz)) {
        pl.pos.x = nx;
        pl.pos.y = nz;
      } else if (free(nx, pl.pos.y)) {
        pl.pos.x = nx;
      } else if (free(pl.pos.x, nz)) {
        pl.pos.y = nz;
      }
    }
  }
  pl.floor = w.floorAt(pl.pos.x, pl.pos.y, pl.floor);
  // jump / gravity
  const int wasIn = pl.cave;
  groundH = w.standingAt(pl.pos.x, pl.pos.y, playerY_, pl.floor, &pl.cave);
  if (pl.cave >= 0 && pl.cave != wasIn && pl.cave != lastCave_) toast(w.caves[(size_t)pl.cave].name, 0);
  if (pl.cave >= 0) lastCave_ = pl.cave;
  if (IsKeyPressed(KEY_SPACE) && pl.onGround) {
    pl.velY = 5.6f;
    pl.onGround = false;
  }
  pl.velY -= 16.f * dt;
  playerY_ += pl.velY * dt;
  if (pl.cave >= 0) {  // mind the head
    const float top = w.caves[(size_t)pl.cave].at(pl.pos.x, pl.pos.y).roof - 1.85f;
    if (playerY_ > std::max(top, groundH)) playerY_ = std::max(top, groundH), pl.velY = std::min(pl.velY, 0.f);
  }
  if (playerY_ <= groundH || (pl.onGround && playerY_ - groundH < 0.6f)) {  // steps down do not count as falling
    playerY_ = groundH;
    pl.velY = 0;
    pl.onGround = true;
  }
  if (groundH < 0.0f && playerY_ < 0.0f) playerY_ = 0.0f;  // float at the shoreline
  pl.y = playerY_;
  sim_.updatePlayerSettlement();  // also while the sim is paused
  updateCamera();
}

void App::updateGame(float dt) {
  Player& pl = sim_.player;
  // hot reload (agents / jobs / maslow XML edited on disk)
  if (sim_.reloadPending()) {
    if (sim_.pollReload()) toast(util::fmt("Hot-reloaded agent rules from XML (reload #%d)", sim_.reloadCount()), 1);
    else toast("Hot reload rejected, previous rules kept - see the log", 2);
  }
  // a commissioned building needs its mesh
  if (sim_.world.buildings.size() != lastBuildingCount_ || sim_.planning.revision != buildingsSeen_) {
    lastBuildingCount_ = sim_.world.buildings.size();
    buildingsSeen_ = sim_.planning.revision;
    const double t0 = GetTime();
    renderer_.rebuildBuildings();
    TRACE("[trace] buildings made anew in %.0f ms\n", 1000 * (GetTime() - t0));
  }
  const bool intro = showIntro_;  // the key that closes it does nothing else
  if (showIntro_) {
    introT_ += dt;
    if (introT_ > 16.f || IsKeyPressed(KEY_E) || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_ESCAPE) || IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
      showIntro_ = false;
    }
  }
  if (IsKeyPressed(KEY_ESCAPE) && !tree_) {
    if (modal_ != Modal::None) closeModal();
    else if (!showIntro_) setModal(Modal::Pause);
  }
  if (modal_ == Modal::Map && (IsKeyPressed(KEY_M) || IsKeyPressed(KEY_ESCAPE))) modal_ = Modal::None;
  if (modal_ == Modal::Map && IsKeyPressed(KEY_T)) townPlan_ = !townPlan_;
  if (modal_ == Modal::Help && (IsKeyPressed(KEY_H) || IsKeyPressed(KEY_ESCAPE))) modal_ = Modal::None;
  if (modal_ == Modal::None && !intro) {
    if (IsKeyPressed(KEY_M)) {
      const Settlement& s = hereabouts();
      townPlan_ = dist(pl.pos, s.center) < s.radius * 1.15f;  // in town the plan of the town is the more useful one
      setModal(Modal::Map);
    }
    if (IsKeyPressed(KEY_H)) setModal(Modal::Help);
    if (IsKeyPressed(KEY_T)) {
      const Body* b = nullptr;
      const Child* c = nullptr;
      whoIsNear(b, c);
      setModal(Modal::Family);
      openTree(c ? c->id : (b ? sim_.agents[(size_t)b->agent].person : pl.person));  // nobody near: one's own
    }
    if (IsKeyPressed(KEY_F1)) debug_ = !debug_;
    if (IsKeyPressed(KEY_F5)) sim_.requestReload();
    if (IsKeyPressed(KEY_V)) {
      pl.thirdPerson = !pl.thirdPerson;
      toast(pl.thirdPerson ? "Third-person view" : "First-person view", 0);
    }
    if (IsKeyPressed(KEY_E)) interact();
    if (IsKeyPressed(KEY_F)) interactPlace();
    if (IsKeyPressed(KEY_I)) setModal(Modal::Pack);
    if (IsKeyPressed(KEY_C))
      if (const int b = papersHere(); b >= 0) openPapers(b);
    if (IsKeyPressed(KEY_R)) {
      std::string m;
      sim_.playerEat(&m);
      toast(m, 0);
    }
    if (IsKeyPressed(KEY_LEFT_BRACKET)) {
      static const int sp[] = {0, 1, 2, 4, 8, 32};
      int i = 0;
      while (i < 5 && sp[i] != speed_) ++i;
      speed_ = sp[std::max(0, i - 1)];
    }
    if (IsKeyPressed(KEY_RIGHT_BRACKET)) {
      static const int sp[] = {0, 1, 2, 4, 8, 32};
      int i = 0;
      while (i < 5 && sp[i] != speed_) ++i;
      speed_ = sp[std::min(5, i + 1)];
    }
    if (modal_ != Modal::Talk && modal_ != Modal::Parley && modal_ != Modal::Pet) {  // a conversation has set the camera
      updatePlayer(dt);
      updateCombat(dt);
      if (modal_ == Modal::None) updateItems();
    }
  } else if (modal_ == Modal::Board) {
    if (IsKeyPressed(KEY_E) || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_B)) setModal(Modal::Guild);
  } else if (modal_ == Modal::Guild) {
    if (IsKeyPressed(KEY_E)) closeModal();
    else if (IsKeyPressed(KEY_B) && guildJob_ >= 0) {
      boardJob_ = guildJob_;
      boardMsg_.clear();
      boardMsgLevel_ = 0;
      setModal(Modal::Board);
    } else if (IsKeyPressed(KEY_P)) {
      openPlanning();
    }
  } else if (modal_ == Modal::Talk) {
    updateTalk();
  } else if (modal_ == Modal::Family) {
    updateTree();
  } else if (modal_ == Modal::Parley) {
    updateParley();
  } else if (modal_ == Modal::Pet) {
    updatePet();
  } else if (modal_ == Modal::Market) {
    if (IsKeyPressed(KEY_E) || IsKeyPressed(KEY_ESCAPE)) closeModal();
  } else if (modal_ == Modal::Court || modal_ == Modal::Planning) {
    if (IsKeyPressed(KEY_E)) closeModal();
  } else if (modal_ == Modal::Pack) {
    if (IsKeyPressed(KEY_I) || IsKeyPressed(KEY_E)) closeModal();
  } else if (modal_ == Modal::Papers) {
    if (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_E)) closeModal();
  }
  updateNews();
  std::string lapsed;
  if (sim_.errandLapsed(&lapsed)) toast(lapsed, 1);
  familyToasts();
  for (auto& note : sim_.planning.notes) toast(note.text, note.level);
  sim_.planning.notes.clear();
  // simulate: 1 real second = 1 sim minute at 1x
  if (modal_ == Modal::None && !generating()) {
    simAccum_ += dt * (float)speed_;
    int steps = 0;
    while (simAccum_ >= 1.f && steps < 150) {
      sim_.tick();
      realm_.live(sim_);
      simAccum_ -= 1.f;
      ++steps;
    }
    if (simAccum_ > 8.f) simAccum_ = 0;
    for (const std::string& news : realm_.takeNews()) toast(news, 1);
    crowd_.update(sim_, dt * (float)speed_);  // the people around the player walk every frame
    sim_.taverns.onTheWay.clear();
    for (const Body& b : crowd_.bodies())  // nobody is served before one sees them come in
      if (const Agent& a = sim_.agents[(size_t)b.agent]; a.loc == LOC_tavern && b.building != a.locBuilding) sim_.taverns.onTheWay.insert(b.agent);
    town_.update(sim_, crowd_, dt * (float)speed_);
    herds_.update(sim_, crowd_, dt * (float)speed_);
    if (speed_ > 0) birds_.update(sim_, crowd_, renderer_.perches, dt);
  }
}

// ============================================================ game drawing

void App::drawGame() {
  const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
  float hour = sim_.hour() + sim_.minuteOfHour() / 60.f;
  float df = dayFactor();
  renderer_.smooth.begin(GetRenderWidth(), GetRenderHeight());
  ClearBackground({0, 0, 0, 255});  // clears colour AND the depth buffer for the 3D pass
  renderer_.drawSky(camera_, (float)GetTime(), df, hour);
  rlSetClipPlanes(0.4, kNearSceneFar);  // as drawWorld(), so that weapons are hidden by the same walls
  BeginMode3D(camera_);
  bool drawPlayer = sim_.player.thirdPerson && !showIntro_ && !cameraClose_;
  poseFighters();
  drawWildlife();
  drawMyth();
  drawFishing();
  drawExpeditions();
  drawGold();
  drawHorses();
  drawPloughs();
  renderer_.minuteOfDay = (float)(sim_.minute() % Sim::kMinutesPerDay) + std::min(simAccum_, 1.f);
  renderer_.drawWorld(camera_, sim_, crowd_, (float)GetTime(), df, drawPlayer, sim_.player.pos);
  drawCombat3D(drawPlayer);
  if (modal_ == Modal::None) drawItemFrame();
  EndMode3D();
  renderer_.smooth.end();

  // night wash (very light) + vignette
  if (df < 1.f) {
    unsigned char a = (unsigned char)((1.f - df) * 36.f);
    DrawRectangle(0, 0, (int)W, (int)H, {8, 12, 34, a});
  }

  if (!opt_.shot.empty() && modal_ != Modal::Planning && modal_ != Modal::Papers && modal_ != Modal::Pack) return drawItemCard({W, H});  // only the view
  drawTalkMark();
  drawHud();

  if (showIntro_) drawIntro({W, H});
  if (modal_ == Modal::Guild) drawGuildPanel({W, H});
  if (modal_ == Modal::Map) drawMapOverlay({W, H});
  if (modal_ == Modal::Pause) drawPauseMenu({W, H});
  if (modal_ == Modal::Help) drawHelp({W, H});
  if (modal_ == Modal::Market) drawMarketPanel({W, H});
  if (modal_ == Modal::Board) drawBoardPanel({W, H});
  if (modal_ == Modal::Talk) drawTalkPanel({W, H});
  if (tree_) drawFamilyTree({W, H});
  if (modal_ == Modal::Parley) drawParley({W, H});
  if (modal_ == Modal::Pet) drawPetPanel({W, H});
  if (modal_ == Modal::Court) drawCourtPanel({W, H});
  if (modal_ == Modal::Planning) drawPlanningPanel({W, H});
  if (modal_ == Modal::Papers) drawPapersPanel({W, H});
  if (modal_ == Modal::Pack) drawPackPanel({W, H});
  if (modal_ == Modal::Parley) drawParley({W, H});
#ifdef TEST_GOALS_MOBILE
  mobile::drawControls(modal_ == Modal::None && !showIntro_ ? mobile::Mode::Play : mobile::Mode::Menu, !showIntro_ && modal_ != Modal::Pause);
#endif
  drawToasts({W, H});
  if (debug_) drawDebug({W, H});
}

void App::drawToasts(ScreenSize screen) {
  double now = GetTime();
  float y = 14;
  for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
    float age = (float)(now - it->t0);
    float a = clampf(1.f - (age - 4.2f) / 0.8f, 0.f, 1.f);
    float tw = ui::textW(it->text.c_str(), 18) + 28;
    Rectangle r{screen.w * 0.5f - tw * 0.5f, y, tw, 34};
    Color bg = {20, 24, 34, (unsigned char)(230 * a)};
    DrawRectangleRounded(r, 0.3f, 6, bg);
    Color edge = levelColor(it->level);
    edge.a = (unsigned char)(255 * a);
    DrawRectangleRoundedLinesEx(r, 0.3f, 6, 1.2f, edge);
    Color tc = ui::th.text;
    tc.a = (unsigned char)(255 * a);
    ui::labelIn(it->text.c_str(), r, 18, tc, 1);
    y += 40;
  }
}

void App::drawIntro(ScreenSize screen) {
  float W = screen.w, H = screen.h;
  ui::dim({0, 0, W, H}, 0.42f);
  float w = std::min(820.f, W - 80), h = 300;
  Rectangle p{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f, w, h};
  ui::panel(p);
  DrawRectangleRoundedLinesEx(p, 0.035f, 8, 1.5f, ui::th.accent);
  const Settlement& s = sim_.world.settlements[(size_t)sim_.player.settlement];
  ui::labelIn(s.name.c_str(), {p.x, p.y + 22, p.width, 40}, 34, ui::th.accent, 1);
  ui::labelIn(s.isPort ? "A port town on the Isle of Goals" : "A town on the Isle of Goals", {p.x, p.y + 64, p.width, 24}, 18, ui::th.dim, 1);
  std::string body = util::fmt(
      "You step off the merchant ship onto the dock at %s with %d coins in your purse and no guild to your name.\n\n"
      "The island lives on its own: farmers sow and reap, smiths mine and forge, wizards study, watchmen walk the night beat - every "
      "villager is a GOAL agent whose goals come from Maslow's hierarchy of needs, loaded from XML.\n\n"
      "Follow someone to the Guild Hall ([E] at its door) to join a guild. Commissions earn standing; working shifts earns coin and skill; "
      "commissioned structures unlock the higher ranks.",
      s.name.c_str(), (int)sim_.player.coin);
  ui::wrapText(body.c_str(), {p.x + 40, p.y + 104, p.width - 80, 150}, 19, ui::th.text, 1.35f);
  ui::labelIn(kBegin, {p.x, p.y + h - 46, p.width, 30}, 20, ui::th.accent, 1);
}

// The grown villager or the child closest to the player; at most one of the two is set.
void App::whoIsNear(const Body*& body, const Child*& child) const {
  const Player& pl = sim_.player;
  const int in = sim_.world.insideOf(pl.pos.x, pl.pos.y);
  float d = 9.f, dc = 0;
  body = crowd_.nearest(pl.pos, 9.f, &d, in, pl.floor);
  child = pl.floor == 0 ? crowd_.children().nearest(pl.pos, body ? d : 9.f, in, &dc) : nullptr;
  if (child) body = nullptr;
}

void App::drawAgentCard(ScreenSize screen) {
  if (sim_.player.cave >= 0) return;  // whoever is near stands on the hill above
  const Body* body = nullptr;
  const Child* child = nullptr;
  whoIsNear(body, child);
  if (child) {
    const Person& p = sim_.families.person(child->id);
#ifdef TEST_GOALS_MOBILE
    const Rectangle r{16, 190, 440, 88};
#else
    const Rectangle r{16, screen.h - 88 - 144, 440, 88};
#endif
    ui::panel(r);
    ui::label(p.name().c_str(), r.x + 14, r.y + 8, 20, ui::th.accent);
    std::string of;
    for (PersonId q : {p.father, p.mother})
      if (sim_.families.person(q).alive()) of += (of.empty() ? "" : " and ") + (q == sim_.player.person ? std::string("you") : sim_.families.person(q).first);
    ui::labelf(r.x + 14, r.y + 34, 16, ui::th.text, "%s, %d years%s", p.woman ? "Girl" : "Boy", (int)sim_.families.age(p.id), of.empty() ? "  ·  orphan" : ("  ·  child of " + of).c_str());
    ui::label("T family tree", r.x + 14, r.y + 58, 15, ui::th.dim);
    return;
  }
  const Agent* a = body ? &sim_.agents[(size_t)body->agent] : nullptr;
  if (!a || !a->alive) return;
  std::string trade;  // what they live on
  if (sim_.salaried(sim_.jobs.occ(a->occ))) {
    if (!sim_.jobs.at(a->job).closed) trade = "Paid by the town";
  } else if (sim_.jobs.occ(a->occ).begs) {
    trade = "Lives on what people give";
  } else {
    trade = util::fmt("Earns %.0f coins a day", std::max(0.f, a->income));
    if (const std::string l = sim_.lacks(*a); !l.empty()) trade += "  ·  waiting for " + l;
    else if (const std::string s = sim_.storeText(a->store, 2); !s.empty()) trade += "  ·  has " + s;
  }
  const std::string debt = sim_.debts.debtText(*a);
  const std::string grudge = sim_.grudges.text(sim_, a->person);
  std::string kit = sim_.outfitters.kitText(sim_, *a);
  if (!kit.empty()) kit = "In the pack: " + kit;
  const float kitH = kit.empty() ? 0.f : ui::wrapHeight(kit.c_str(), 412, 15) + 4.f;
  const std::string habit = sim_.flaskText(*a);
  const std::string papers = sim_.contracts.papersText(a->person);
  const float more = (debt.empty() ? 0.f : 20.f) + (grudge.empty() ? 0.f : 20.f) + (papers.empty() ? 0.f : 20.f) + (habit.empty() ? 0.f : 20.f) + kitH;
  float w = 440, h = (trade.empty() ? 218.f : 238.f) + more;
#ifdef TEST_GOALS_MOBILE
  Rectangle r{16, 190, w, h};
#else
  Rectangle r{16, screen.h - h - 144, w, h};
#endif
  ui::panel(r);
  const JobDef& jd = sim_.jobs.at(a->job);
  const Occupation& oc = sim_.jobs.occ(a->occ);
  ui::label(sim_.nobility.styled(sim_, *a).c_str(), r.x + 14, r.y + 8, 20, ui::th.accent);
  ui::labelf(r.x + 14, r.y + 34, 16, ui::th.text, "%s  ·  %s  ·  %s", sim_.tradeOf(*a).c_str(), jd.guild.ranks[(size_t)a->rank].name.c_str(),
             activityName(body->arrived ? a->activity : (uint8_t)ACT_walk));
  std::string pets;
  for (const Pet* p : sim_.pets.of(a->person)) pets += (pets.empty() ? "  ·  has " : ", ") + p->name + " the " + petKindName(p->kind);
  ui::labelf(r.x + 14, r.y + 56, 15, ui::th.dim, "%s, %s%s", jd.guildName.c_str(), sim_.livesIn(*a).name.c_str(), ((sim_.elders.isElder(a->person) ? "  ·  village elder" : "") + pets).c_str());
  // needs bars (two columns)
  float bx = r.x + 14, by = r.y + (trade.empty() ? 126.f : 146.f);
  ui::label(trade.c_str(), r.x + 14, r.y + 122, 15, ui::th.dim);
  ui::label(debt.c_str(), r.x + 14, by, 15, ui::th.warn);
  ui::label(grudge.c_str(), r.x + 14, debt.empty() ? by : by + 20, 15, ui::th.warn);
  ui::label(habit.c_str(), r.x + 14, by + more - kitH - 20.f, 15, ui::th.warn);
  ui::label(papers.c_str(), r.x + 14, by + more - kitH - (habit.empty() ? 20.f : 40.f), 15, ui::th.dim);
  if (!kit.empty()) ui::wrapText(kit.c_str(), {r.x + 14, by + more - kitH, 412, kitH}, 15, ui::th.dim);
  by += more;
  ui::label((familyLine(a->person) + "  ·  T family tree").c_str(), r.x + 14, r.y + 100, 15, ui::th.dim);
  char buf[64];
  std::string how = a->fetching ? "Out " + sim_.workText(*a) : sim_.taskOf(*a) || a->bespoke > 0.f ? "Today: " + sim_.workText(*a) : "Works " + sim_.workText(*a);
  if (jd.closed) how = sim_.feuds.prisoner(*a) ? "Held here for a ransom" : "Works at the manor";
  if (oc.horse && !a->horse) how += "  ·  needs a horse";
  if (oc.tool >= 0 && oc.tool != sim_.econ.horses && !a->fetching) {
    std::string tn = sim_.econ.def(oc.tool).item;
    how += a->toolWear >= 1.f ? "  ·  needs new " + tn : util::fmt("  ·  %s %d%% worn", tn.c_str(), (int)(a->toolWear * 100.f));
  }
  if (const std::string drink = sim_.drinkText(*a); !drink.empty()) how = drink, how[0] = (char)std::toupper((unsigned char)how[0]);
  ui::label(how.c_str(), r.x + 14, r.y + 78, 15, ui::th.dim);
  snprintf(buf, sizeof(buf), "hunger %2.0f  thirst %2.0f  tired %2.0f", a->hunger, a->thirst, a->fatigue);
  ui::label(buf, bx, by, 15, ui::th.dim);
  const float worn = sim_.clothes.worn(sim_, *a);
  snprintf(buf, sizeof(buf), "coin %.0f  skill %.0f  standing %.0f  %s", a->coin, a->skill, a->standing, worn >= 1.f ? "in rags" : a->secondHand ? "second-hand clothes" : worn < 0.3f ? "new clothes" : "");
  ui::label(buf, bx, by + 20, 15, ui::th.dim);
  ui::label("goals:", bx, by + 44, 15, ui::th.accent2);
  std::string g = wrapCsv(goalsText(sim_, *a), 34);
  ui::label(g.c_str(), bx + 52, by + 44, 15, ui::th.text);
}

void App::drawHud() {
  const float W = (float)GetScreenWidth(), H = (float)GetScreenHeight();
  Player& pl = sim_.player;
  if (!sim_.world.settlements.empty()) {
    const Settlement& s = sim_.world.settlements[(size_t)std::clamp(pl.settlement, 0, (int)sim_.world.settlements.size() - 1)];
    // top-left: place & time
    const Settlement& here = hereabouts();
    ui::label(here.name.c_str(), 20, 14, 28, ui::th.text);
    ui::labelf(20, 46, 17, ui::th.dim, "%s  ·  %s", clockString().c_str(), seasonName().c_str());
    ui::labelf(20, 68, 17, ui::th.accent, "◈ %d coins", (int)pl.coin);
    {
      Color hc = pl.hunger > 80.f ? Color{232, 110, 90, 255} : (pl.hunger > 55.f ? Color{230, 190, 110, 255} : ui::th.dim);
      ui::labelf(140, 68, 16, hc, "·  hunger %d%%  ·  meals %d%s", (int)pl.hunger, pl.meals, pl.meals > 0 ? "  [R]" : "");
    }
    float sp = dist(pl.pos, s.center);
    const int lord = sim_.nobility.rulerOf(s.id);
    if (here.town >= 0)
      ui::labelf(20, 90, 16, ui::th.dim, "Village  ·  %d people  ·  belongs to %s", here.population, s.name.c_str());
    else if (sp > s.radius * 1.2f)
      ui::labelf(20, 90, 16, ui::th.dim, "%.0f m from %s", sp, s.name.c_str());
    else
      ui::labelf(20, 90, 16, ui::th.dim, "%s%s", s.isCity ? "City" : (s.isPort ? "Port town" : "Town"),
                 sim_.nobility.seats.size() > (size_t)s.id && sim_.nobility.seats[(size_t)s.id].playerRules ? "  ·  under your rule" : lord >= 0 ? ("  ·  under " + sim_.nobility.styled(sim_, sim_.agents[(size_t)lord])).c_str() : "");
    if (here.town >= 0 && sim_.world.insideOf(pl.pos.x, pl.pos.y) < 0) {  // who speaks for them, and what they decided last
      static std::string told;
      static int32_t at = -1;
      static int whose = -1;
      if (at != sim_.minute() / 10 || whose != here.id) at = sim_.minute() / 10, whose = here.id, told = sim_.elders.villageText(sim_, here.id);
#ifdef TEST_GOALS_MOBILE
      if (!mobile::showPeople())
#endif
      ui::wrapText(told.c_str(), {20, sim_.player.errand.kind == Errand::None ? 190.f : 240.f, 420, 80}, 15, ui::th.dim);
    }
  }
  drawErrandLine();
#ifdef TEST_GOALS_MOBILE
  if (modal_ == Modal::None && mobile::showPeople()) drawRoomPanel();
  if (modal_ == Modal::None) drawItemCard({W, H});
#else
  if (modal_ == Modal::None) drawRoomPanel(), drawItemCard({W, H});
#endif
  // crosshair in first person
  if (!pl.thirdPerson && modal_ == Modal::None && !showIntro_) {
    DrawCircle((int)(W * 0.5f), (int)(H * 0.5f), 2.5f, {255, 255, 255, 170});
    DrawCircleLines((int)(W * 0.5f), (int)(H * 0.5f), 6.f, {0, 0, 0, 90});
  }

  // top-right: sim speed & perf
  {
    static const int sp[] = {0, 1, 2, 4, 8, 32};
    float bw = 46, bh = 28, x = W - 16 - 6 * (bw + 4), y = 14;
    for (int i = 0; i < 6; ++i) {
      Rectangle r{x + i * (bw + 4), y, bw, bh};
      bool active = speed_ == sp[i];
      if (ui::button(r, i == 0 ? "II" : (i == 5 ? "32x" : util::fmt("%dx", sp[i]).c_str()), true, active) && !cursorLocked_) speed_ = sp[i];
#ifdef TEST_GOALS_MOBILE
      if (cursorLocked_ && mobile::tapped(r)) speed_ = sp[i];
#endif
    }
#ifdef TEST_GOALS_MOBILE
    int sw = 0, sh = 0;
    mobile::sceneSize(&sw, &sh);
    if (mobile::showSpeed) ui::labelf(W - 400, y + 108, 15, ui::th.text, "%d fps · scene %dx%d · %dk triangles", (int)(fps_ + 0.5f), sw, sh, mobile::trianglesDrawn() / 1000);
#else
    ui::labelf(W - 200, y + 36, 15, ui::th.dim, "%d fps · %d agents · %.2f ms/tick", (int)(fps_ + 0.5f), sim_.aliveCount(), sim_.avgMsPerTick());
#endif
  }

  if (modal_ == Modal::Talk || modal_ == Modal::Parley || modal_ == Modal::Pet) return;  // the conversation takes up the bottom of the screen

  // bottom-left: player / guild panel
#ifdef TEST_GOALS_MOBILE
  if (false)  // the thumbs are there
#endif
  {
    float w = 392, h = 128;
    Rectangle r{16, H - h - 16, w, h};
    ui::panel(r);
    if (pl.job >= 0 && pl.job < sim_.jobs.count()) {
      const JobDef& jd = sim_.jobs.at(pl.job);
      ui::label(jd.guildName.c_str(), r.x + 14, r.y + 8, 20, ui::th.accent);
      ui::labelf(r.x + 14, r.y + 34, 17, ui::th.text, "%s  ·  skill %.0f  ·  standing %.0f", jd.guild.ranks[(size_t)pl.rank].name.c_str(), pl.skill, pl.standing);
      int nr = pl.rank + 1;
      if (nr < (int)jd.guild.ranks.size()) {
        const RankDef& rd = jd.guild.ranks[(size_t)nr];
        float t = clampf(pl.standing / std::max(1.f, rd.standing), 0.f, 1.f);
        ui::bar({r.x + 14, r.y + 62, w - 28, 16}, t, ui::th.accent, util::fmt("next: %s", rd.name.c_str()).c_str(),
                util::fmt("%.0f / %.0f", pl.standing, rd.standing).c_str());
        std::string need = util::fmt("needs skill %.0f%s%s", rd.skill, rd.requiresStructure.empty() ? "" : "  +  ",
                                     rd.requiresStructure.empty() ? "" : jd.structure(rd.requiresStructure)->name.c_str());
        ui::label(need.c_str(), r.x + 14, r.y + 84, 15, pl.skill >= rd.skill && pl.standing >= rd.standing ? ui::th.good : ui::th.dim);
      } else {
        ui::label("Highest rank in the guild", r.x + 14, r.y + 62, 16, ui::th.good);
      }
      ui::label("one guild at a time: leave at its hall to join another", r.x + 14, r.y + 104, 15, ui::th.dim);
    } else {
      ui::label("No guild yet", r.x + 14, r.y + 8, 20, ui::th.accent);
      ui::wrapText("Find a Guild Hall (a large hall with a banner around the plaza) and press [E] at its door to join. "
                   "Earn standing with commissions, then commission structures to unlock higher ranks.",
                   {r.x + 14, r.y + 36, w - 28, 84}, 16, ui::th.dim, 1.25f);
    }
  }

  // bottom-right: market ticker for the current settlement
#ifdef TEST_GOALS_MOBILE
  if (false)
#endif
  {
    float w = 336, h = 128;
    Rectangle r{W - w - 16, H - h - 16, w, h};
    ui::panel(r);
    if (!sim_.world.settlements.empty()) {
      const Settlement& s = sim_.world.settlements[(size_t)std::clamp(pl.settlement, 0, (int)sim_.world.settlements.size() - 1)];
      ui::label("Market", r.x + 14, r.y + 8, 20, ui::th.accent);
      float days = sim_.foodDays(pl.settlement);
      ui::bar({r.x + 14, r.y + 38, w - 28, 18}, clampf(days / 40.f, 0.f, 1.f), days > 10 ? ui::th.good : (days > 4 ? ui::th.warn : ui::th.bad),
              "food stock", util::fmt("%.1f days", days).c_str());
      int row = 0;
      for (int res : sim_.econ.foods()) {
        if (row >= 2) break;
        ui::labelf(r.x + 14 + row * 160, r.y + 66, 16, ui::th.text, "%s %.0f", sim_.econ.def(res).name.c_str(), s.marketStock[(size_t)res]);
        ++row;
      }
      ui::labelf(r.x + 14, r.y + 92, 15, ui::th.dim, "look for: %s · %s", sim_.econ.def(sim_.econ.foods()[0]).name.c_str(),
                 sim_.econ.def(sim_.econ.foods()[1]).name.c_str());
    }
  }

  // interaction prompt at the bottom centre
  if (modal_ == Modal::None && !showIntro_) {
    const Building* hall = nearestGuildHall(12.f);
    const int other = realm_.inFront(sim_);
    const wild::TownAnimal* animal = other < 0 && pl.cave < 0 ? petInFront() : nullptr;
    const Pet* pet = animal ? sim_.pets.find(animal->pet) : nullptr;
    const Body* who = other < 0 && !pet ? sim_.villagerInFront(crowd_) : nullptr;
    std::string prompt;
    if (other >= 0) {
      const myth::Being& b = realm_.beings()[(size_t)other];
      prompt = b.race == myth::RC_unicorn ? "[E]  Hold out your hand to " + b.name : (realm_.bands()[(size_t)b.band].halt >= 0.f ? "[E]  Answer the " : "[E]  Talk to the ") + std::string(myth::breed(b.race).name);
    }
    if (who) prompt = "[E]  Talk to " + sim_.nobility.styled(sim_, sim_.agents[(size_t)who->agent]);
    if (pet) {
      prompt = petTitle(*pet);
      prompt[0] = (char)std::toupper((unsigned char)prompt[0]);
      prompt = "[E]  " + prompt;
    }
    if (prompt.empty() && !hall)
      if (const wild::HerdAnimal* beast = herds_.inFront(sim_)) prompt = herds_.title(sim_, *beast);
    if (prompt.empty() && !hall) prompt = horseText();
    if (hall && sim_.jobs.at(hall->job).closed) prompt += util::fmt("%s  %s", who || pet ? "     [F]" : "[E]", hall->name.c_str());
    else if (hall) prompt += util::fmt("%s  Enter the %s Hall", who || pet ? "     [F]" : "[E]", sim_.jobs.at(hall->job).guildName.c_str());
    else if ((who || pet) && stallNearPlayer() >= 0) prompt += "     [F]  Market stall";
    if (prompt.empty())
      if (const int at = papersHere(); at >= 0 && sim_.world.buildings[(size_t)at].kind == BK_stall) prompt = "[E]  Market stall     [C]  Its book of sales";
    if (prompt.empty() && other < 0) prompt = noticeText();
    if (prompt.empty()) prompt = vaultText();
    if (!prompt.empty()) {
      float tw = ui::textW(prompt.c_str(), 20) + 40;
      Rectangle r{W * 0.5f - tw * 0.5f, H - 96, tw, 38};
      DrawRectangleRounded(r, 0.35f, 6, {18, 22, 32, 225});
      ui::labelIn(prompt.c_str(), r, 20, ui::th.accent, 1);
    }
#ifndef TEST_GOALS_MOBILE
    else {
      ui::labelIn("WASD move · Shift sprint · Space jump · V view · E talk / guild hall / market · R eat · I pack · M map · H help · Esc menu", {0, H - 26, W, 20}, 15,
                  {220, 226, 240, 190}, 1);
    }
#endif
  }
#ifdef TEST_GOALS_MOBILE
  if (mobile::showPeople() && modal_ == Modal::None)
#endif
  if (!drawBeingCard({W, H}) && combat_.fighters().empty()) drawAgentCard({W, H});
  drawCombatHud({W, H});
}

// What the signpost or the board of a building site beside the player says.
std::string App::noticeText() const {
  const Player& pl = sim_.player;
  const World& w = sim_.world;
  if (pl.cave >= 0 || w.insideOf(pl.pos.x, pl.pos.y) >= 0) return "";
  const Vec2 ahead{std::cos(pl.yaw), std::sin(pl.yaw)};
  for (const Signpost& p : w.signposts) {
    if (dist2(p.pos, pl.pos) > 6.f * 6.f) continue;
    std::string way;  // the places that lie the way one looks
    for (const SignArm& a : p.arms) {
      if (a.dir.x * ahead.x + a.dir.y * ahead.y < 0.75f) continue;
      const std::string far = signposts::distanceText(a.metres);
      way += (way.empty() ? "" : ", ") + a.place + (far.empty() ? "" : " " + far);
    }
    return way.empty() ? "" : "This way:  " + way;
  }
  for (const Planning::Works& k : sim_.planning.works) {
    if (k.stage != Planning::Building_ || k.building < 0) continue;
    if (dist2(signposts::boardOf(w, w.buildings[(size_t)k.building]), pl.pos) > 4.f * 4.f) continue;
    return util::fmt("%s for %s, %.0f%% built, %s", k.name.c_str(), sim_.planning.clientName(sim_, k).c_str(), 100.f * k.progress(),
                     k.hands == 0 ? "nobody at work now" : (k.hands == 1 ? "1 builder at work" : util::fmt("%d builders at work", k.hands).c_str()));
  }
  return "";
}

void App::drawGuildPanel(ScreenSize screen) {
  if (guildJob_ < 0 || guildJob_ >= sim_.jobs.count()) {
    modal_ = Modal::None;
    return;
  }
  const float W = screen.w, H = screen.h;
  Player& pl = sim_.player;
  const JobDef& jd = sim_.jobs.at(guildJob_);
  const Settlement& s = sim_.world.settlements[(size_t)pl.settlement];
  ui::dim({0, 0, W, H}, 0.35f);
  float w = std::min(780.f, W - 40), h = std::min(720.f, H - 40);
  Rectangle p{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f, w, h};
  std::string title = util::fmt("%s  -  %s %s", jd.guildName.c_str(), s.name.c_str(), jd.guildHall()->name.c_str());
  if (const int hall = s.guildHall[(size_t)guildJob_]; hall >= 0)
    title += util::fmt("  (%d inside, room for %d)", sim_.peopleIn(hall), Sim::visitorLimit(sim_.world.buildings[(size_t)hall]));
  ui::panelTitle(p, title.c_str());
  float x = p.x + 20, y = p.y + 48, cw = p.width - 40;
  ui::wrapText(jd.description.c_str(), {x, y, cw, 40}, 16, ui::th.dim, 1.2f);
  y += 30;
  bool member = pl.job == guildJob_ && pl.joined[(size_t)guildJob_];
  ui::labelf(x, y, 17, ui::th.text, "You: %s  ·  skill %.0f  ·  standing %.0f  ·  ◈ %.0f", member ? jd.guild.ranks[(size_t)pl.rank].name.c_str() : "not a member",
             pl.skill, member ? pl.standing : 0.f, pl.coin);
  if (ui::button({x + cw - 326, y - 4, 168, 28}, "Town planning  [P]")) return openPlanning();
  if (ui::button({x + cw - 150, y - 4, 150, 28}, "Jobs board  [B]")) {
    boardJob_ = guildJob_;
    boardMsg_.clear();
    boardMsgLevel_ = 0;
    setModal(Modal::Board);
  }
  y += 28;

  // rank ladder
  ui::label("Ranks of the guild", x, y, 17, ui::th.accent2);
  y += 24;
  for (size_t k = 0; k < jd.guild.ranks.size(); ++k) {
    const RankDef& rk = jd.guild.ranks[k];
    bool cur = member && (int)k == pl.rank;
    bool done = member && (int)k < pl.rank;
    Color c = cur ? ui::th.accent : (done ? ui::th.good : ui::th.dim);
    std::string line = util::fmt("%s %zu. %-18s standing %3.0f · skill %2.0f · fee %2.0f", cur ? ">" : " ", k + 1, rk.name.c_str(), rk.standing, rk.skill, rk.fee);
    if (!rk.requiresStructure.empty()) {
      int cnt = sim_.structuresFor(pl.settlement, rk.requiresStructure);
      const StructureDef* sd = jd.structure(rk.requiresStructure);
      line += util::fmt(" · needs %s%s", sd ? sd->name.c_str() : rk.requiresStructure.c_str(), cnt > 0 ? " (built)" : " (not built here)");
    }
    ui::label(line.c_str(), x + 4, y, 16, c);
    y += 22;
  }
  y += 8;
  DrawLineEx({x, y}, {x + cw, y}, 1.0f, ui::th.border);
  y += 10;

  if (!pl.joined[(size_t)guildJob_]) {
    const bool elsewhere = pl.job >= 0 && pl.job < sim_.jobs.count();
    std::string intro = elsewhere ? "You belong to the " + sim_.jobs.at(pl.job).guildName +
                                        ". You can only be in one guild at a time: leave it at its own hall before joining this one."
                                  : std::string("Joining opens the guild's commissions, shifts and structures. Standing buys promotion; "
                                                "structures unlock the higher ranks.");
    ui::wrapText(intro.c_str(), {x, y, cw, 44}, 16, ui::th.dim, 1.2f);
    y += 44;
    if (ui::button({x, y, 300, 40}, util::fmt("Join the guild  (◈ %.0f)", jd.guild.joinFee).c_str(), !elsewhere && pl.coin + 1e-6 >= jd.guild.joinFee, true)) {
      guildMsgLevel_ = sim_.playerJoinGuild(guildJob_, &guildMsg_) ? 0 : 1;
    }
    y += 50;
  } else {
    // commission / shift / promotion
    float bw = (cw - 12) * 0.5f;
    int ci = sim_.econ.index(jd.commissionItem);
    if (ci >= 0) {
      double cost = (double)sim_.priceOf(pl.settlement, ci) * jd.commissionQty;
      bool can = s.marketStock[(size_t)ci] + 1e-4f >= jd.commissionQty && pl.coin + 1e-6 >= cost;
      if (ui::button({x, y, bw, 38}, util::fmt("Deliver commission: %.0f %s (◈ %s)", jd.commissionQty, sim_.econ.def(ci).item.c_str(), util::price(cost).c_str()).c_str(), can)) {
        guildMsgLevel_ = sim_.playerDoCommission(guildJob_, &guildMsg_) ? 0 : 1;
      }
    }
    if (ui::button({x + bw + 12, y, bw, 38}, "Work an 8-hour shift", true, false)) {
      guildMsgLevel_ = sim_.playerWorkShift(guildJob_, &guildMsg_) ? 0 : 1;
    }
    y += 46;
    std::string blocker = sim_.promotionBlocker(guildJob_);
    int nr = pl.rank + 1;
    std::string label = nr < (int)jd.guild.ranks.size() ? util::fmt("Request promotion to %s", jd.guild.ranks[(size_t)nr].name.c_str()) : "Request promotion";
    if (ui::button({x, y, bw, 38}, label.c_str(), blocker.empty(), true)) {
      guildMsgLevel_ = sim_.playerPromote(guildJob_, &guildMsg_) ? 0 : 1;
    }
    ui::labelIn(blocker.empty() ? "You meet every requirement." : blocker.c_str(), {x + bw + 12, y, bw, 38}, 16, blocker.empty() ? ui::th.good : ui::th.dim, 0);
    y += 50;
    DrawLineEx({x, y}, {x + cw, y}, 1.0f, ui::th.border);
    y += 10;
    ui::label("Guild buildings  (they unlock higher ranks for you and for every member)", x, y, 17, ui::th.accent2);
    y += 26;
    for (auto& st : jd.structures) {
      if (sim_.planning.priceOf(sim_, pl.settlement, guildJob_, st.id) <= 0) continue;
      orderRow(x, y, cw, guildJob_, st.id, (st.guildHall ? "[hall] " : "") + st.name, &guildMsg_, &guildMsgLevel_);
      y += 32;
    }
  }
  // the trades the guild brings together, commonest first
  {
    std::vector<int> trades;
    for (int o = jd.occFirst; o < jd.occFirst + jd.occCount; ++o) trades.push_back(o);
    std::stable_sort(trades.begin(), trades.end(), [&](int l, int r) { return s.occCounts[(size_t)l] > s.occCounts[(size_t)r]; });
    std::string here, none;
    for (int o : trades) {
      const std::string& nm = sim_.jobs.occ(o).name;
      if (s.occCounts[(size_t)o] > 0) here += (here.empty() ? "" : ", ") + nm + util::fmt(" %d", s.occCounts[(size_t)o]);
      else none += (none.empty() ? "" : ", ") + nm;
    }
    y += 6;
    const float bottom = p.y + p.height - 90;
    if (y + 40 < bottom) {
      ui::labelf(x, y, 17, ui::th.accent2, "Trades of the guild in %s  (%d members)", s.name.c_str(), s.jobCounts[(size_t)guildJob_]);
      y += 24;
      std::string text = here;
      if (!none.empty()) text += (here.empty() ? "" : ".  ") + std::string("None here: ") + none;
      // keep to the room that is left; the list of every trade is long in some guilds
      const size_t fits = (size_t)std::max(0.f, (bottom - y) / 19.f) * (size_t)(cw / 7.4f);
      if (text.size() > fits) {
        text = text.substr(0, fits > 20 ? fits - 20 : 0);
        text = text.substr(0, text.rfind(", ")) + "...";
      }
      ui::wrapText(text.c_str(), {x, y, cw, bottom - y}, 15, ui::th.dim, 1.25f);
    }
  }
  // message + close
  if (!guildMsg_.empty()) {
    Rectangle mr{x, p.y + p.height - 84, cw, 34};
    DrawRectangleRounded(mr, 0.3f, 6, {18, 22, 32, 220});
    ui::labelIn(guildMsg_.c_str(), {mr.x + 10, mr.y, mr.width - 20, mr.height}, 16, levelColor(guildMsgLevel_), 0);
  }
  if (member && ui::button({x, p.y + p.height - 44, 170, 32}, leaveArmed_ ? "Confirm leaving" : "Leave guild")) {
    if (leaveArmed_) {
      guildMsgLevel_ = sim_.playerLeaveGuild(guildJob_, &guildMsg_) ? 0 : 1;
      leaveArmed_ = false;
    } else {
      guildMsg_ = "Leaving forfeits your rank, standing and open posting. Click again to confirm.";
      guildMsgLevel_ = 1;
      leaveArmed_ = true;
    }
  }
  if (ui::button({p.x + p.width - 132, p.y + p.height - 44, 112, 32}, "Close  [E]")) closeModal();
  if (modal_ == Modal::None) return;
}

// Indoors: the rooms on this floor and who is in each, and how many people are on the other one.
void App::drawRoomPanel() {
  const Player& pl = sim_.player;
  int here = -1;
  const int bi = sim_.world.insideOf(pl.pos.x, pl.pos.y, &here, pl.floor);
  if (bi < 0) return;
  const Building& b = sim_.world.buildings[(size_t)bi];
  std::vector<std::vector<const Body*>> in(b.rooms.size());
  int total = 0, elsewhere = 0, roomsElsewhere = 0;
  for (auto& p : crowd_.bodies()) {
    if (p.building != bi || p.room < 0 || p.room >= (int)in.size()) continue;
    ++total;
    if (b.rooms[(size_t)p.room].floor == pl.floor) in[(size_t)p.room].push_back(&p);
    else ++elsewhere;
  }
  for (auto& r : b.rooms) roomsElsewhere += r.floor != pl.floor;
  const size_t kShown = 3;
  float h = roomsElsewhere ? 87.f : 62.f;
  for (size_t i = 0; i < in.size(); ++i)
    if (b.rooms[i].floor == pl.floor) h += 25.f + 18.f * (float)(std::min(in[i].size(), kShown) + (in[i].size() > kShown ? 1 : 0));
  std::string kids;  // too young to be about on their own
  for (PersonId id : sim_.families.atHome(bi))
    if (!sim_.families.grown(id)) kids += (kids.empty() ? "Children: " : ", ") + util::fmt("%s (%d)", sim_.families.person(id).first.c_str(), (int)sim_.families.age(id));
  const float kidsH = kids.empty() ? 0.f : ui::wrapHeight(kids.c_str(), 302, 15) + 6.f;
  std::string goods = sim_.storeText(sim_.storeOf(bi), 6);
  if (!goods.empty()) goods = "In store: " + goods;
  if (const std::string pits = sim_.storeText(sim_.pitsOf(bi), 3); !pits.empty()) goods += (goods.empty() ? "Not ready yet: " : ".  Not ready yet: ") + pits;
  if (const std::string laid = sim_.storeText(sim_.cellars.at(sim_, bi), 4); !laid.empty()) goods += (goods.empty() ? "Laid up: " : ".  Laid up: ") + laid;
  if (!sim_.hearths.lit(bi)) goods += (goods.empty() ? "" : ".  ") + std::string("The hearth is cold: there is no wood in the house");
  const int papers = papersHere();
  if (papers == bi) goods += (goods.empty() ? "" : ".  ") + std::string("[C] Papers: ") + papersLine(bi);
  if (const std::string pit = sim_.mines.text(bi); !pit.empty()) goods += (goods.empty() ? "" : ".  ") + pit;
  if (const std::string let = sim_.leases.text(sim_, bi); !let.empty()) goods += (goods.empty() ? "" : ".  ") + let;
  const float goodsH = goods.empty() ? 0.f : ui::wrapHeight(goods.c_str(), 302, 15) + 6.f;
  h += kidsH + goodsH;
  Rectangle r{16, pl.errand.kind != Errand::None ? 250.f : 200.f, 330, h};  // below the errand line, health and weapon
  if (r.y + r.height > (float)GetScreenHeight() - 350.f) r.x = (float)GetScreenWidth() - r.width - 16;  // keep clear of the cards on the left
  ui::panel(r);
  std::string title = b.name;
  if (b.kind == BK_home) title = b.structureId == "tenement" ? "Tenement" : "The " + sim_.householdName(bi) + " household";
  ui::label(title.c_str(), r.x + 14, r.y + 8, 20, ui::th.accent);
  ui::labelf(r.x + 14, r.y + 33, 15, ui::th.dim, "%d %s here", total, total == 1 ? "person" : "people");
  if (!kids.empty()) ui::wrapText(kids.c_str(), {r.x + 14, r.y + 55, 302, kidsH}, 15, ui::th.dim);
  if (!goods.empty()) ui::wrapText(goods.c_str(), {r.x + 14, r.y + 55 + kidsH, 302, goodsH}, 15, ui::th.accent2);
  float y = r.y + 58 + kidsH + goodsH;
  for (size_t i = 0; i < in.size(); ++i) {
    if (b.rooms[i].floor != pl.floor) continue;
    ui::label((roomName(b, (int)i) + ((int)i == here ? "  (you are here)" : "")).c_str(), r.x + 14, y, 16, (int)i == here ? ui::th.accent2 : ui::th.text);
    y += 20;
    for (size_t k = 0; k < in[i].size() && k < kShown; ++k, y += 18) {
      const Agent& a = sim_.agents[(size_t)in[i][k]->agent];
      std::string drink = sim_.drinkText(a);
      if (!drink.empty()) drink = ", " + drink;
      ui::labelf(r.x + 28, y, 14, ui::th.dim, "%s, %s%s", a.name.c_str(), sim_.tradeOf(a).c_str(), in[i][k]->lying ? " (asleep)" : drink.c_str());
    }
    if (in[i].size() > kShown) ui::labelf(r.x + 28, y, 14, ui::th.faint, "and %d more", (int)(in[i].size() - kShown)), y += 18;
    y += 5;
  }
  if (roomsElsewhere)
    ui::labelf(r.x + 14, y, 16, ui::th.dim, "%s: %d %s, %d %s", pl.floor ? "Downstairs" : "Upstairs", roomsElsewhere, roomsElsewhere == 1 ? "room" : "rooms", elsewhere,
               elsewhere == 1 ? "person" : "people");
}

// The village the player is in, or else the town.
const Settlement& App::hereabouts() const {
  const World& w = sim_.world;
  const int v = w.villageAt(sim_.player.pos.x, sim_.player.pos.y);
  return v >= 0 ? w.villages[(size_t)v] : w.settlements[(size_t)std::clamp(sim_.player.settlement, 0, (int)w.settlements.size() - 1)];
}

void App::drawTownPlan(Rectangle map) {
  const World& w = sim_.world;
  const Settlement& s = hereabouts();
  const bool village = s.town >= 0;
  const float span = s.radius * 2.12f, k = map.width / span;
  auto at = [&](const Vec2& p) { return Vector2{map.x + (p.x - s.center.x + span * 0.5f) * k, map.y + (p.y - s.center.y + span * 0.5f) * k}; };
  BeginScissorMode((int)map.x, (int)map.y, (int)map.width, (int)map.height);
  DrawRectangleRec(map, Color{148, 164, 120, 255});
  for (int y = w.toCell(s.center.y - span * 0.5f); y <= w.toCell(s.center.y + span * 0.5f); ++y)
    for (int x = w.toCell(s.center.x - span * 0.5f); x <= w.toCell(s.center.x + span * 0.5f); ++x) {
      const uint8_t b = w.biomeAtCell(x, y);
      Color c{150, 166, 122, 255};
      if (b == B_Sea || b == B_River) c = Color{96, 138, 170, 255};
      else if (b == B_Beach) c = Color{206, 192, 150, 255};
      else if (b == B_Farm) c = (x + y) & 1 ? Color{186, 174, 112, 255} : Color{164, 156, 104, 255};
      else if (b == B_Forest) c = Color{104, 134, 88, 255};
      else if (b == B_Road) c = Color{178, 164, 138, 255};
      const Vector2 p = at({x * w.cell, y * w.cell});
      DrawRectangleV(p, {w.cell * k + 1.f, w.cell * k + 1.f}, c);
    }
  for (auto& t : s.trees) DrawCircleV(at(t), 2.4f * k, Color{92, 126, 70, 255});
  for (auto& l : s.lanes) {
    DrawLineEx(at(l.a), at(l.b), l.half * 2.f * k, Color{206, 196, 176, 255});
    DrawCircleV(at(l.a), l.half * k, Color{206, 196, 176, 255});
    DrawCircleV(at(l.b), l.half * k, Color{206, 196, 176, 255});
  }
  for (size_t i = 0; i < s.square.size(); ++i) {
    const Vector2 a = at(s.plaza), b = at(s.square[i]), c = at(s.square[(i + 1) % s.square.size()]);
    const Color ground = village ? Color{136, 168, 104, 255} : Color{206, 196, 176, 255};
    DrawTriangle(a, b, c, ground);
    DrawTriangle(a, c, b, ground);
  }
  for (const EmptyPlot& e : s.plots) {
    const Vector2 p = at(e.pos);
    DrawRectanglePro({p.x, p.y, e.w * k, e.d * k}, {e.w * k * 0.5f, e.d * k * 0.5f}, e.rot * RAD2DEG + 90.f, Color{122, 140, 96, 255});
    DrawRectanglePro({p.x, p.y, (e.w - 1.6f) * k, (e.d - 1.6f) * k}, {(e.w - 1.6f) * k * 0.5f, (e.d - 1.6f) * k * 0.5f}, e.rot * RAD2DEG + 90.f, Color{170, 184, 138, 255});
  }
  const Building* hover = nullptr;
  const Vector2 mouse = GetMousePosition();
  for (auto& b : w.buildings) {
    if (b.settlement != (village ? s.town : s.id) || b.village != (village ? s.id : -1) || std::fabs(b.x - s.center.x) > span * 0.6f || std::fabs(b.y - s.center.y) > span * 0.6f) continue;
    Color c{122, 84, 66, 255};
    if (b.kind == BK_workplace) c = Color{168, 116, 60, 255};
    else if (b.kind == BK_guildhall) c = Color{116, 82, 156, 255};
    else if (b.kind == BK_public) c = Color{66, 88, 116, 255};
    else if (b.kind == BK_stall) c = Color{196, 70, 54, 255};
    if (b.structureId == "building_site") c = Color{222, 176, 64, 255};
    const Vector2 p = at({b.x, b.y});
    const Vec2 m = b.toLocal(s.center.x - span * 0.5f + (mouse.x - map.x) / k, s.center.y - span * 0.5f + (mouse.y - map.y) / k);
    if (std::fabs(m.x) < b.w * 0.5f && std::fabs(m.y) < b.d * 0.5f) hover = &b, c = ui::th.accent;
    DrawRectanglePro({p.x, p.y, b.w * k, b.d * k}, {b.w * k * 0.5f, b.d * k * 0.5f}, b.rot * RAD2DEG + 90.f, c);
  }
  EndScissorMode();
  float lx = map.x;
  auto key = [&](Color c, const char* text) {
    DrawRectangleRec({lx, map.y + map.height + 32, 12, 12}, c);
    ui::label(text, lx + 18, map.y + map.height + 29, 15, ui::th.dim);
    lx += 34 + ui::textW(text, 15);
  };
  key({122, 84, 66, 255}, "homes");
  key({168, 116, 60, 255}, "workshops");
  key({116, 82, 156, 255}, "guild halls");
  key({66, 88, 116, 255}, "public");
  key({196, 70, 54, 255}, "stalls");
  key({222, 176, 64, 255}, "being built");
  if (!s.plots.empty()) key({170, 184, 138, 255}, "empty plots");
  std::string what = "Point at a building to see what it is. Click anywhere to go there.";
  if (hover) what = hover->kind == BK_home && hover->structureId != "tenement" ? "The " + sim_.householdName(hover->id) + " household" : hover->name;
  if (hover && hover->structureId == "building_site")
    if (const Planning::Works* k = sim_.planning.siteAt(hover->id))
      what = util::fmt("%s for %s, %.0f%% built", k->name.c_str(), sim_.planning.clientName(sim_, *k).c_str(), 100.f * k->progress());
  ui::label(what.c_str(), map.x, map.y + map.height + 10, 16, hover ? ui::th.accent : ui::th.dim);
}

void App::drawMapOverlay(ScreenSize screen) {
  const float W = screen.w, H = screen.h;
  const World& w = sim_.world;
  ui::dim({0, 0, W, H}, 0.55f);
#ifdef TEST_GOALS_MOBILE
  const float list = 640;
#else
  const float list = 214;  // the width of the list of places beside the map
#endif
  float side = std::min(W - 120 - list, H - 150);
  Rectangle map{(W - side - list) * 0.5f, 72, side, side};
  ui::panel({map.x - 18, map.y - 62, side + 36, side + 124});
  drawTravelList({map.x + side + 26, map.y - 62, list - 8, side + 124});
  if (modal_ != Modal::Map) return;  // gone there
  // a click on the map goes to that place
  const Vector2 mouse = GetMousePosition();
  const bool over = CheckCollisionPointRec(mouse, map);
  const bool clicked = over && mapPressed_ && IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
  if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) mapPressed_ = over;
  else if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) mapPressed_ = false;
  const Settlement* town = w.settlements.empty() ? nullptr : &hereabouts();
  ui::label(townPlan_ && town ? town->name.c_str() : "Map of the island", map.x, map.y - 52, 24, ui::th.accent);
  if (town && ui::button({map.x + side * 0.5f - 80, map.y - 52, 160, 30}, townPlan_ ? "Island map  [T]" : (town->town >= 0 ? "Village plan  [T]" : "Town plan  [T]"))) townPlan_ = !townPlan_;
#ifndef TEST_GOALS_MOBILE
  ui::label("M or Esc to close", map.x + side - ui::textW("M or Esc to close", 16), map.y - 44, 16, ui::th.dim);
#endif
  auto arrow = [&](Vector2 p) {
    const float yaw = sim_.player.yaw;
    Vector2 f{std::cos(yaw), std::sin(yaw)};
    Vector2 r{-f.y, f.x};
    const Vector2 tip{p.x + f.x * 12, p.y + f.y * 12}, a{p.x - f.x * 6 + r.x * 6, p.y - f.y * 6 + r.y * 6}, b{p.x - f.x * 6 - r.x * 6, p.y - f.y * 6 - r.y * 6};
    DrawTriangle(tip, b, a, {255, 90, 80, 255});  // raylib draws counter-clockwise triangles only

    DrawCircleLinesV(p, 12.f, {255, 90, 80, 200});
  };
  if (clicked) {
    const Vec2 at{(mouse.x - map.x) / side, (mouse.y - map.y) / side};  // 0 to 1 across the map
    const float span = townPlan_ && town ? town->radius * 2.12f : w.worldSizeMeters();
    const Vec2 corner = townPlan_ && town ? town->center - Vec2{span * 0.5f, span * 0.5f} : Vec2{0, 0};
    const int camp = townPlan_ && town ? -1 : campMarkAt(mouse, map, side / span);
    modal_ = Modal::None;
    if (camp >= 0) visitCamp(camp);
    else travelTo(corner + at * span);
    return;
  }
  if (townPlan_ && town) {
    drawTownPlan(map);
    const float k = map.width / (town->radius * 2.12f);
    const Vector2 p{map.x + (sim_.player.pos.x - town->center.x) * k + side * 0.5f, map.y + (sim_.player.pos.y - town->center.y) * k + side * 0.5f};
    drawErrandMark(map, {town->center.x - side * 0.5f / k, town->center.y - side * 0.5f / k}, k);
    if (CheckCollisionPointRec(p, map)) arrow(p);
    DrawRectangleLinesEx(map, 1.5f, ui::th.border);
    return;
  }
  Texture2D tex = renderer_.mapTex();
  if (tex.id) DrawTexturePro(tex, {0, 0, (float)tex.width, (float)tex.height}, map, {0, 0}, 0, WHITE);
  DrawRectangleLinesEx(map, 1.5f, ui::th.border);
  float ws = w.worldSizeMeters();
  auto toMap = [&](Vec2 p) { return Vector2{map.x + p.x / ws * map.width, map.y + p.y / ws * map.height}; };
  // roads as thin lines
  for (auto& r : w.roads) {
    for (size_t i = 0; i + 1 < r.pts.size(); ++i) DrawLineEx(toMap(r.pts[i]), toMap(r.pts[i + 1]), 1.2f, {240, 220, 170, 70});
  }
  for (const Cave& c : w.caves) {  // little dark arches
    const Vector2 p = toMap({c.mouthX, c.mouthY});
    DrawCircleSector(p, 6.5f, 180, 360, 10, {236, 222, 190, 255});
    DrawCircleSector(p, 4.6f, 180, 360, 10, {24, 20, 18, 255});
    if (CheckCollisionPointCircle(GetMousePosition(), p, 9)) ui::label(c.name.c_str(), p.x + 9, p.y - 12, 16, ui::th.text);
  }
  for (auto& v : w.villages) {
    const Vector2 p = toMap(v.center);
    for (size_t i = 0; i + 1 < v.way.size(); ++i) DrawLineEx(toMap(v.way[i]), toMap(v.way[i + 1]), 1.f, {240, 220, 170, 60});
    DrawCircleV(p, 2.6f, Color{255, 232, 180, 255});
    DrawCircleLinesV(p, 3.6f, {20, 20, 26, 200});
    if (CheckCollisionPointCircle(GetMousePosition(), p, 7)) ui::label(v.name.c_str(), p.x + 8, p.y - 18, 16, ui::th.text);
  }
  for (auto& s : w.settlements) {
    Vector2 p = toMap(s.center);
    DrawCircleV(p, s.isCity ? 6.f : 4.f, s.isPort ? Color{120, 200, 255, 255} : Color{255, 232, 180, 255});
    DrawCircleLinesV(p, s.isCity ? 8.f : 6.f, {20, 20, 26, 220});
    ui::label(s.name.c_str(), p.x + 9, p.y - 9, 16, ui::th.text);
    ui::labelf(p.x + 9, p.y + 8, 13, ui::th.dim, "%s · %d pop", s.isCity ? "city" : (s.isPort ? "port" : "town"), s.population - s.villagers);
    if (s.id < (int)sim_.nobility.seats.size()) {
      const Nobility::House& h = sim_.nobility.houses[(size_t)sim_.nobility.seats[(size_t)s.id].house];
      DrawRectangle((int)p.x + 9, (int)p.y + 25, 9, 11, Color{(unsigned char)(h.colour >> 16), (unsigned char)(h.colour >> 8), (unsigned char)h.colour, 255});
      ui::labelf(p.x + 23, p.y + 23, 13, ui::th.dim, "House %s", h.name.c_str());
    }
  }
  drawGoldMarks(map, map.width / ws);
  drawCamps(map, map.width / ws);
  drawErrandMark(map, {0, 0}, map.width / ws);
  arrow(toMap(sim_.player.pos));
  ui::label("Click anywhere to go there. The dark arches are caves, the triangles other folk, and yellow diamonds are gold.", map.x, map.y + side + 10, 16, ui::th.dim);
}

void App::drawPauseMenu(ScreenSize screen) {
  const float W = screen.w, H = screen.h;
  ui::dim({0, 0, W, H}, 0.5f);
  float w = 420, h = 448;
#ifdef TEST_GOALS_MOBILE
  h += 48;
#endif
  Rectangle p{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f, w, h};
  ui::panelTitle(p, "Paused");
  float x = p.x + 28, y = p.y + 56, bw = w - 56;
  if (ui::button({x, y, bw, 44}, "Resume", true, true)) modal_ = Modal::None;
  y += 54;
  if (ui::button({x, y, bw, 40}, "Help & controls")) modal_ = Modal::Help;
  y += 48;
#ifdef TEST_GOALS_MOBILE
  static const char* kDetail[] = {"Graphics: low (fastest)", "Graphics: medium", "Graphics: high"};
  if (ui::button({x, y, bw, 40}, kDetail[(int)mobile::detail()])) {
    mobile::setDetail((mobile::Detail)(((int)mobile::detail() + 1) % 3));
    mobile::tune(renderer_.tune);
    crowd_.radius = renderer_.tune.npcRadius + 30.f;
  }
  y += 48;
  if (ui::button({x, y, bw, 40}, mobile::showSpeed ? "Hide the frame rate" : "Show the frame rate")) mobile::showSpeed = !mobile::showSpeed;
#else
  if (ui::button({x, y, bw, 40}, "Hot-reload XML rules  [F5]")) sim_.requestReload();
#endif
  y += 48;
  if (ui::button({x, y, bw, 40}, "World generator (new island)")) openEditorFromGame();
  y += 48;
  if (ui::button({x, y, bw, 40}, "Save current parameters")) {
    params_.save(util::pathJoin(opt_.assets, "params/current.xml"));
    toast("Saved params/current.xml", 0);
  }
  y += 50;
  drawVolume({x, y, bw, 48});
  y += 64;
  if (ui::button({x, y, bw, 40}, kQuit)) { TRACE("[trace] pause Quit clicked\n"); quit_ = true; }
}

void App::drawMarketPanel(ScreenSize screen) {
  if (marketStall_ < 0 || marketStall_ >= (int)sim_.world.buildings.size()) {
    modal_ = Modal::None;
    return;
  }
  const float W = screen.w, H = screen.h;
  Player& pl = sim_.player;
  const Building& b = sim_.world.buildings[(size_t)marketStall_];
  const Settlement& st = sim_.world.settlements[(size_t)b.settlement];
  const ResourceDef& rd = sim_.econ.def(std::max(0, (int)b.stallRes));
  ui::dim({0, 0, W, H}, 0.35f);
  float w = std::min(820.f, W - 40), h = std::min(680.f, H - 40);
  Rectangle p{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f, w, h};
  ui::panelTitle(p, util::fmt("%s  -  %s market", b.name.c_str(), st.name.c_str()).c_str());
  float x = p.x + 24, y = p.y + 52, cw = p.width - 48;

  ui::labelf(x, y, 18, ui::th.text, "%s stall   ·   %.0f in stock   ·   %s coins each", rd.name.c_str(),
             b.stallRes >= 0 && b.stallRes < (int)st.marketStock.size() ? st.marketStock[(size_t)b.stallRes] : 0.f, util::price(sim_.priceOf(b.settlement, b.stallRes)).c_str());
  y += 26;
  ui::wrapText(rd.food ? "Fresh from the town's farms and boats. One unit makes a meal for your satchel."
                       : "Trade goods from the town's workshops. Bought wares are stowed in your pack.",
               {x, y, cw, 22}, 15, ui::th.dim, 1.25f);
  y += 34;
  ui::labelf(x, y, 17, ui::th.accent, "Your purse: %d coins   ·   satchel: %d meals   ·   hunger %d%%", (int)pl.coin, pl.meals, (int)pl.hunger);
  y += 30;
  {
    std::string carried;
    for (int r = 0; r < sim_.econ.count() && r < (int)pl.goods.size(); ++r)
      if (pl.goods[(size_t)r] > 0) {
        if (!carried.empty()) carried += ", ";
        carried += util::fmt("%d %s", pl.goods[(size_t)r], sim_.econ.def(r).name.c_str());
      }
    if (!carried.empty()) {
      ui::labelf(x, y, 16, ui::th.dim, "In your pack: %s", carried.c_str());
      y += 22;
    } else {
      y += 4;
    }
  }

  if (ui::button({x, y, 300, 40}, util::fmt("Buy 1 %s   -   %s coins", rd.name.c_str(), util::price(sim_.priceOf(b.settlement, b.stallRes)).c_str()).c_str())) {
    sim_.playerBuy(marketStall_, &marketMsg_);
  }
  y += 50;
  if (pl.meals > 0) {
    if (ui::button({x, y, 300, 40}, "Eat a meal from the satchel  [R]")) {
      sim_.playerEat(&marketMsg_);
    }
    y += 50;
  }
  if (!marketMsg_.empty()) {
    ui::wrapText(marketMsg_.c_str(), {x, y, cw, 22}, 16, ui::th.accent2, 1.25f);
  }

  // everything on sale in the town, with today's price against the usual one
  std::vector<int> wares;
  for (int r = 0; r < sim_.econ.count(); ++r)
    if (!sim_.econ.def(r).service && r < (int)st.marketStock.size() && st.marketStock[(size_t)r] >= 1.f) wares.push_back(r);
  const int perPage = 14, pages = std::max(1, ((int)wares.size() + perPage - 1) / perPage);
  marketPage_ = std::clamp(marketPage_, 0, pages - 1);
  y = p.y + p.height - 312;
  ui::labelf(x, y + 4, 16, ui::th.accent2, "Also sold in the square  (%d wares, page %d of %d)", (int)wares.size(), marketPage_ + 1, pages);
  if (ui::button({x + cw - 150, y, 72, 26}, "Back", marketPage_ > 0)) --marketPage_;
  if (ui::button({x + cw - 72, y, 72, 26}, "More", marketPage_ + 1 < pages)) ++marketPage_;
  y += 34;
  const float colW = (cw - 16) * 0.5f;
  for (int k = 0; k < perPage; ++k) {
    const size_t i = (size_t)(marketPage_ * perPage + k);
    if (i >= wares.size()) break;
    const int res = wares[i];
    const float cx = x + (float)(k / 7) * (colW + 16), cy = y + (float)(k % 7) * 31.f;
    const float price = sim_.priceOf(b.settlement, res), mul = st.priceMul[(size_t)res];
    const Color c = mul > 1.15f ? Color{232, 150, 110, 255} : (mul < 0.85f ? ui::th.good : ui::th.dim);
    const char* name = sim_.econ.def(res).name.c_str();
    const float size = std::min(15.f, 15.f * 150.f / std::max(1.f, ui::textW(name, 15)));  // "Wood Writing Tablets" is a long one
    ui::label(name, cx, cy + 4, size, res == b.stallRes ? ui::th.accent : ui::th.text);
    ui::labelf(cx + 158, cy + 4, 15, c, price < 0.95f ? "%.2f (%+.0f%%)" : "%.1f (%+.0f%%)", price, (mul - 1.f) * 100.f);
    ui::labelf(cx + 254, cy + 4, 14, ui::th.dim, "x%.0f", st.marketStock[(size_t)res]);
    if (ui::button({cx + colW - 56, cy, 56, 26}, "Buy", pl.coin + 1e-6 >= price)) sim_.playerBuyWare(res, &marketMsg_);
  }
  if (ui::button({p.x + p.width - 132, p.y + p.height - 44, 112, 32}, "Close  [E]")) modal_ = Modal::None;
}

void App::drawBoardPanel(ScreenSize screen) {
  if (boardJob_ < 0 || boardJob_ >= sim_.jobs.count() || sim_.world.settlements.empty()) {
    modal_ = Modal::Guild;
    return;
  }
  const float W = screen.w, H = screen.h;
  Player& pl = sim_.player;
  const JobDef& jd = sim_.jobs.at(boardJob_);
  const Settlement& s = sim_.world.settlements[(size_t)std::clamp(pl.settlement, 0, (int)sim_.world.settlements.size() - 1)];
  ui::dim({0, 0, W, H}, 0.35f);
  float w = std::min(840.f, W - 40), h = std::min(660.f, H - 40);
  Rectangle p{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f, w, h};
  ui::panelTitle(p, util::fmt("Jobs board  -  %s Hall, %s", jd.guild.name.c_str(), s.name.c_str()).c_str());
  float x = p.x + 22, y = p.y + 50, cw = p.width - 44;
  const bool member = pl.joined[(size_t)boardJob_];
  std::string rankName = member ? jd.guild.ranks[(size_t)std::clamp(pl.rank, 0, (int)jd.guild.ranks.size() - 1)].name : std::string("not a member");
  ui::labelf(x, y, 17, ui::th.text, "You: %s  ·  ◈ %.0f  ·  standing %.0f", rankName.c_str(), pl.coin, member ? pl.standing : 0.f);
  y += 26;
  ui::label(member ? "Buy trade goods at the market stalls, then deliver them at the hall. One posting at a time."
                   : "Join the guild at its hall to take a posting.",
            x, y, 15, ui::th.dim);
  y += 26;
  DrawLineEx({x, y}, {x + cw, y}, 1.0f, ui::th.border);
  y += 12;
  const BoardPosting* active = sim_.activePosting();
  if (jd.board.empty()) ui::label("The board is empty.", x, y, 17, ui::th.dim);
  for (const BoardPosting& post : jd.board) {
    const bool mine = active && pl.activeJob == boardJob_ && active->id == post.id;
    const bool other = active && !mine;
    const bool locked = !member || pl.rank < post.minRank;
    const int have = sim_.playerHas(post.res);
    Rectangle card{x, y, cw, 94};
    DrawRectangleRounded(card, 0.08f, 6, mine ? Color{34, 40, 56, 255} : Color{28, 32, 44, 255});
    DrawRectangleRoundedLinesEx(card, 0.08f, 6, 1.0f, mine ? ui::th.accent : ui::th.border);
    ui::label(post.title.c_str(), x + 12, y + 7, 18, mine ? ui::th.accent : (locked ? ui::th.dim : ui::th.text));
    std::string req = util::fmt("Bring %d %s  (you carry %d)   ->   +%.0f coins, +%.0f standing", post.qty, sim_.econ.def(post.res).item.c_str(), have,
                                post.rewardCoin, post.rewardStanding);
    if (post.minRank > 0) req += util::fmt("  ·  rank %d+", post.minRank + 1);
    ui::label(req.c_str(), x + 12, y + 30, 15, mine ? ui::th.text : ui::th.dim);
    if (!post.description.empty()) ui::wrapText(post.description.c_str(), {x + 12, y + 50, cw - 196, 36}, 14, ui::th.faint, 1.15f);
    const float bx = x + cw - 168, by = y + 10, bw = 156, bh = 30;
    if (mine) {
      const bool can = have >= post.qty;
      if (ui::button({bx, by, bw, bh}, "Deliver", can, true)) boardMsgLevel_ = sim_.playerFinishJob(boardJob_, &boardMsg_) ? 0 : 1;
      if (ui::button({bx, by + 38, bw, 28}, "Abandon")) boardMsgLevel_ = sim_.playerAbandonJob(&boardMsg_) ? 0 : 1;
    } else {
      const bool can = !locked && !other;
      if (ui::button({bx, by, bw, bh}, "Accept", can, false)) boardMsgLevel_ = sim_.playerAcceptJob(boardJob_, post.id, &boardMsg_) ? 0 : 1;
      if (other) {
        ui::labelIn("finish current job first", {bx - 12, by + 36, bw + 24, 20}, 13, ui::th.dim, 1);
      } else if (locked) {
        std::string why = !member ? std::string("join the guild to take") : util::fmt("needs rank %d", post.minRank + 1);
        ui::labelIn(why.c_str(), {bx - 12, by + 36, bw + 24, 20}, 13, ui::th.dim, 1);
      }
    }
    y += 102;
  }
  if (!boardMsg_.empty()) {
    Rectangle mr{x, p.y + p.height - 84, cw - 130, 34};
    DrawRectangleRounded(mr, 0.3f, 6, {18, 22, 32, 220});
    ui::labelIn(boardMsg_.c_str(), {mr.x + 10, mr.y, mr.width - 20, mr.height}, 16, levelColor(boardMsgLevel_), 0);
  }
  if (ui::button({p.x + p.width - 132, p.y + p.height - 44, 112, 32}, "Back  [B]")) setModal(Modal::Guild);
}

void App::drawHelp(ScreenSize screen) {
  const float W = screen.w, H = screen.h;
  ui::dim({0, 0, W, H}, 0.55f);
  float w = std::min(960.f, W - 60), h = std::min(700.f, H - 60);
  Rectangle p{W * 0.5f - w * 0.5f, H * 0.5f - h * 0.5f, w, h};
  ui::panelTitle(p, "How this world works");
#ifdef TEST_GOALS_MOBILE
  const char* text =
      "CONTROLS\n"
      "  Left thumb: walk. Push the stick all the way to run.\n"
      "  Drag anywhere else to look around.\n"
      "  Use: talk to whoever is in front of you, or use the door of a guild hall or a market stall.\n"
      "  A line with a letter in brackets, such as [E] or [G], can be touched to do what it says.\n"
      "  Who: shows who is near you, and the rooms of the house you are in.\n"
      "  Map: touch a place to go there. The numbers at the top right set how fast time passes.\n\n"
      "FIGHTING\n"
      "  Weapon draws it. Hold Strike, push your thumb to a side and let go to strike from there.\n"
      "  Hold Block and push to a side to guard it. The arrow over an enemy's head shows which side to block.\n\n"
      "THE ISLAND\n"
      "  Doors stand open: walk into any house, tavern, workshop or hall. Stairs lead to a second floor.\n"
      "  Point the middle of the screen at a thing on a shelf, a stall or in a chest to see what it is.\n"
      "  Taking what is not yours is stealing: do not be seen.\n"
      "  Join a guild at the door of its hall, and earn standing with commissions and shifts.\n"
      "  Goblins, orcs and dwarves keep camps in the wild. Beware of the towns at night.\n\n"
      "IF IT RUNS SLOWLY\n"
      "  The sharpness follows the speed of your phone. Keep Graphics on low in the menu.\n"
      "  The island is not saved: when Android closes the game, it starts anew.";
#else
  const char* text =
      "CONTROLS\n"
      "  W A S D  walk   ·   mouse  look   ·   Shift  sprint   ·   Space  jump   ·   V  first/third person\n"
      "  E  talk to the villager in front of you, or use a guild hall door / market stall (F: always the hall or stall)   ·   R  eat a meal from your satchel   ·   M  map, T  town plan, click to go there   ·   H  help   ·   [ ]  speed   ·   Esc  menu\n"
      "  Q  draw or put away your weapon   ·   X  change weapon   ·   push the mouse to a side, hold left to draw back, release to strike\n"
      "  Right mouse  block the side the mouse was pushed to; it stops only blows from that side (watch the arrow over their head)\n"
      "  Deer, hares and foxes run from you, and faster if you run. Boar and bears warn before they attack; wolves are bold at night.\n"
      "  Cats, dogs and mice live in the towns: walk up to one and press E to stroke it or take it as your pet. Do not run at a mouse.\n"
      "  A noble house rules every town: press E at the manor door to see how, or talk to the lord to ask for lower taxes, alms or a feast.\n"
      "  Goblins, orcs and dwarves keep camps in the wild. In peace they trade with you and with the towns; at war the evil ones raid.\n  If they stop you, press E to answer: pay, threaten or fight. Beware of the towns at night; seek out the unicorns.\n"
      "  Doors stand open: walk into any house, tavern, workshop or hall to see its rooms and who is in them. The stairs\n  in the front room lead to a second floor, where most people have their beds.\n"
      "  C  read the papers in a house or hall: loan notes, warrants, birth and marriage lines, and the\n      books of the guilds, the temple and the court (births, deaths). Shops, taverns and stalls have a book of what they sell.\n"
      "  Point at a thing on a shelf, a stall or in a chest: G take it (or steal it), B buy it, P put it back.  I what you carry.\n\n"
      "GOAL AGENTS (XML, hot-reloadable)\n"
      "  Every villager runs a program in the GOAL agent language: knowledge, beliefs, goals, percept-rules, rules, program.\n"
      "  Programs live in assets/agents/*.xml and include shared fragments from assets/common/. Edit any XML file, save, and the\n"
      "  engine hot-reloads it into the running world (a watcher thread notices the change; F5 forces a reload).\n\n"
      "MASLOW'S HIERARCHY\n"
      "  Each agent has nine needs in five levels (assets/needs/maslow.xml): physiological (hunger, thirst, rest, warmth, health),\n"
      "  safety (security), belonging, esteem (rank/standing/skill), self-actualisation (purpose). Only the lowest level with a\n"
      "  need in deficit contributes goals; those goals are adopted into the agent's GOAL goal base. Higher goals wait their turn.\n"
      "  In their free time villagers go to the tavern, the square, the temple or home to the family. Guild halls, taverns, temples and\n"
      "  the square only hold so many: whoever finds no room does something else.\n\n"
      "JOBS, GUILDS AND STRUCTURES (assets/jobs/*.xml)\n"
      "  Some 350 trades in 43 guilds, from spinsters and fullers to notaries and lute-players - and an underworld of thieves,\n"
      "  bandits, pirates and worse. Each guild has ranks and the structures that gate promotion. At a\n"
      "  guild hall door press [E]: join, deliver commissions for standing, work shifts for coin and skill, request promotion,\n"
      "  commission structures - a Grand Forge, Chancery or Observatory unlocks the next rank for you and for every NPC. Every\n"
      "  hall has a jobs board [B]: accept a posting, buy the trade goods it asks for at a market stall, and deliver them at the\n"
      "  hall door for coin and standing.\n\n"
      "ECONOMY\n"
      "  Markets start with a full granary (about 40 days of food). After that the world must feed and clothe itself. Candles burn\n"
      "  down, clothes, pots and tools wear out, and whoever needs a new one looks for it at the market; makers buy what they work\n"
      "  with there too. What runs short gets dearer, and people leave poorly paid trades for those that are short of hands.\n"
      "  Many trades work at home or outdoors and need only their tool. Villagers buy food at the market with wages, keep a larder at\n"
      "  home, and the town provides poor relief only when someone truly cannot afford a meal.\n\n"
      "MULTI-CORE\n"
      "  World generation, terrain meshing, the per-minute agent simulation (per-chunk effect buffers merged deterministically) and\n"
      "  file watching all use a thread pool sized to the CPU. F1 shows frame/tick timings and the GOAL state of the nearest villager.";
#endif
  ui::wrapText(text, {p.x + 26, p.y + 52, p.width - 52, p.height - 100}, 16, ui::th.text, 1.3f);
  if (ui::button({p.x + p.width - 132, p.y + p.height - 44, 112, 32}, "Close  [H]")) modal_ = Modal::None;
}

void App::drawDebug(ScreenSize screen) {
  float x = 16, y = screen.h - 420;
  if (y < 130) y = 130;
  Rectangle r{x, y, 520, 260};
  ui::panel(r);
  const World& w = sim_.world;
  ui::labelf(x + 12, y + 8, 15, ui::th.accent2, "DEBUG  (%d threads, %.2f ms/tick, %.0f fps)", sim_.pool.size(), sim_.avgMsPerTick(), fps_);
  ui::labelf(x + 12, y + 28, 15, ui::th.text, "world %d x %d cells @ %.0f m  ·  %d chunks drawn  ·  %d sprites (%d trees, %d buildings, %d npcs)",
             w.S, w.S, (double)w.cell, renderer_.chunksDrawn, renderer_.spritesDrawn, renderer_.treesDrawn, renderer_.buildingsDrawn,
             renderer_.npcsDrawn);
  ui::labelf(x + 12, y + 48, 15, ui::th.text, "player (%.0f, %.1f, %.0f)  yaw %.2f pitch %.2f  %s  ·  speed %dx", sim_.player.pos.x, playerY_,
             sim_.player.pos.y, (double)sim_.player.yaw, (double)sim_.player.pitch, sim_.player.thirdPerson ? "3rd" : "1st", speed_);
  ui::labelf(x + 12, y + 68, 15, ui::th.text, "minute %d  day %d  hour %02d  ·  %.1f%% of sim-day", sim_.minute(), sim_.day(),
             sim_.hour(), 100.0 * (sim_.minute() % 1440) / 1440.0);
  float d = 0;
  const Body* body = crowd_.nearest(sim_.player.pos, 30.f, &d);
  const Agent* a = body ? &sim_.agents[(size_t)body->agent] : nullptr;
  if (a) {
    const JobDef& jd = sim_.jobs.at(a->job);
    ui::labelf(x + 12, y + 94, 15, ui::th.accent, "nearest agent: %s  (%.1f m)", a->name.c_str(), d);
    ui::labelf(x + 12, y + 114, 15, ui::th.text, "%s · %s · rank %d %s · %s at %s", jd.name.c_str(), jd.guildName.c_str(), a->rank,
               jd.guild.ranks[(size_t)a->rank].name.c_str(), activityName(a->activity), locName(a->loc));
    ui::labelf(x + 12, y + 134, 15, ui::th.text, "needs: hunger %.0f thirst %.0f fatigue %.0f warmth %.0f health %.0f | security %.0f belonging %.0f esteem %.0f purpose %.0f",
               a->hunger, a->thirst, a->fatigue, a->warmth, a->health, sim_.needValue(*a, NEED_security), a->belonging, sim_.needValue(*a, NEED_esteem), a->purpose);
    ui::labelf(x + 12, y + 154, 15, ui::th.text, "larder %.1f  coin %.1f  skill %.0f  standing %.0f  beliefs %zu  goals %zu", a->larder, a->coin, a->skill,
               a->standing, sim_.minds.beliefs(a->id).count(), sim_.minds.goals(a->id).count());
    std::string g = wrapCsv(goalsText(sim_, *a), 52);
    ui::label("G: ", x + 12, y + 174, 15, ui::th.accent2);
    ui::label(g.c_str(), x + 42, y + 174, 15, ui::th.text);
  } else {
    ui::label("nearest agent: none within 30 m", x + 12, y + 94, 15, ui::th.dim);
  }
}

// ============================================================ scripted demo (screenshots)

void App::demoStep(float dt) {
  if (!demo_) return;
  static int lastStep = -1;
  if (demoStep_ != lastStep) { lastStep = demoStep_; TRACE("[trace] demoStep=%d scene=%d real=%.2f\n", demoStep_, (int)scene_, demoReal_); }
  double now = GetTime();
  (void)now;
  if (scene_ == Scene::Editor) {
    static int edLogged = 0;
    if (edLogged < 4 && (int)(demoReal_ * 2) >= edLogged) { TRACE("[trace] editor wait: generating=%d stats=%d preview=%d\n", (int)generating(), (int)haveStats_, (int)previewValid_); ++edLogged; }
    if (!generating() && haveStats_ && previewValid_ && demoStep_ == 0 && pendingShot_.empty()) {
      demoStep_ = 1;
      demoReal_ = 0;
      pendingShot_ = util::pathJoin(demoDir_, "02_editor_preview.png");
      pendingShotT_ = 0.3f;
    } else if (demoStep_ == 1 && pendingShot_.empty()) {
      enterGame();  // the preview has been written
    }
    if (demoStep_ != 11) return;  // the last step runs from the editor scene
  }
  // in game
  demoReal_ += dt;
  Player& pl = sim_.player;
  const World& w = sim_.world;
  auto shot = [&](const char* name) { pendingShot_ = util::pathJoin(demoDir_, name); pendingShotT_ = 0.14f; TRACE("[trace] shot %s chunks=%d sprites=%d trees=%d buildings=%d npcs=%d cam=(%.1f,%.1f,%.1f)\n", name, renderer_.chunksDrawn, renderer_.spritesDrawn, renderer_.treesDrawn, renderer_.buildingsDrawn, renderer_.npcsDrawn, camera_.position.x, camera_.position.y, camera_.position.z); };
  auto teleport = [&](Vec2 p, float yaw, float pitch, int floor = 0) {
    pl.pos = p;
    pl.floor = floor;
    playerY_ = w.groundAt(p.x, p.y, floor);
    pl.y = playerY_;
    pl.velY = 0;
    pl.yaw = yaw;
    pl.pitch = pitch;
    crowd_.reset(sim_);
    updateCamera();
  };
  if (demoStep_ == 1 && demoReal_ > 1.2f) {
    // first person at the docks
    pl.thirdPerson = false;
    pl.pitch = 0.04f;
    updateCamera();
    shot("03_first_person_dock.png");
    demoStep_ = 2;
    demoReal_ = 0;
  } else if (demoStep_ == 2 && demoReal_ > 0.8f) {
    pl.thirdPerson = true;
    updateCamera();
    shot("04_third_person_dock.png");
    demoStep_ = 3;
    demoReal_ = 0;
  } else if (demoStep_ == 3 && demoReal_ > 0.8f) {
    const Settlement& s = w.settlements[(size_t)pl.settlement];
    // stand on the market square looking at the town hall (walk round the square until the spot is clear)
    const Building* th = nullptr;
    for (auto& b : w.buildings)
      if (b.settlement == s.id && b.structureId == "town_hall") th = &b;
    Vec2 p{s.plaza.x - 6.f, s.plaza.y + s.radius * 0.26f};
    for (int k = 0; k < 24 && w.buildingAt(p.x, p.y, 1.4f) >= 0; ++k) {
      float a = 0.5f + (float)k * 0.55f;
      float rr = 13.f + 0.6f * (float)k;
      p = {s.plaza.x + std::cos(a) * rr, s.plaza.y + std::sin(a) * rr};
    }
    const Vec2 aim = th ? Vec2{th->x, th->y} : s.plaza;
    teleport(p, std::atan2(aim.y - p.y, aim.x - p.x), -0.03f);
    pl.thirdPerson = true;
    shot("05_town_plaza.png");
    demoStep_ = 4;
    demoReal_ = 0;
  } else if (demoStep_ == 4 && demoReal_ > 0.8f) {
    // somewhere on a road in the countryside
    const RoadEdge* re = nullptr;
    for (auto& r : w.roads)
      if (r.length > 1500.f) re = &r;
    if (!re) re = w.roads.empty() ? nullptr : &w.roads[0];
    if (re) {
      size_t k = re->pts.size() * 2 / 5;
      Vec2 p = re->pts[k];
      Vec2 q = re->pts[std::min(re->pts.size() - 1, k + 2)];
      teleport(p, std::atan2(q.y - p.y, q.x - p.x), 0.02f);
      pl.thirdPerson = false;
      shot("06_countryside_road.png");
    }
    demoStep_ = 5;
    demoReal_ = 0;
  } else if (demoStep_ == 5 && demoReal_ > 0.8f) {
    // guild hall door + open guild panel
    const Building* hall = nullptr;
    for (auto& b : w.buildings)
      if (b.settlement == pl.settlement && b.kind == BK_guildhall && b.job >= 0 && sim_.jobs.at(b.job).id == "blacksmith") hall = &b;
    if (!hall)
      for (auto& b : w.buildings)
        if (b.settlement == pl.settlement && b.kind == BK_guildhall && b.job >= 0) hall = &b;
    if (hall) {
      Vec2 p{hall->doorX, hall->doorY};
      teleport(p, std::atan2(hall->y - p.y, hall->x - p.x), -0.06f);
      pl.thirdPerson = true;
      guildJob_ = hall->job;
      pl.coin = std::max(pl.coin, 150.0);
      guildMsg_.clear();
      bool joinedOk = sim_.playerJoinGuild(hall->job, &guildMsg_);
      (void)joinedOk;
      modal_ = Modal::Guild;
      shot("07_guild_hall.png");
      demoStep_ = 51;
      demoReal_ = 0;
    } else {
      demoStep_ = 7;
    }
  } else if (demoStep_ == 51 && demoReal_ > 0.8f) {
    // the guild's jobs board, with the first posting accepted and its wares in the pack
    boardJob_ = guildJob_;
    boardMsg_.clear();
    boardMsgLevel_ = 0;
    const JobDef& gj = sim_.jobs.at(guildJob_);
    if (!gj.board.empty()) {
      const BoardPosting& p0 = gj.board[0];
      if ((int)pl.goods.size() <= p0.res) pl.goods.resize((size_t)sim_.econ.count(), 0);
      pl.goods[(size_t)p0.res] = std::max(pl.goods[(size_t)p0.res], p0.qty);
      sim_.playerAcceptJob(guildJob_, p0.id, &boardMsg_);
    }
    modal_ = Modal::Board;
    shot("13_jobs_board.png");
    demoStep_ = 6;
    demoReal_ = 0;
  } else if (demoStep_ == 6 && demoReal_ > 0.8f) {
    // a forge workshop yard: chimney, furnace glow, anvil and working smiths
    modal_ = Modal::None;
    const Building* shop = nullptr;
    for (auto& b : w.buildings)
      if (b.settlement == pl.settlement && (b.spriteName == "forge" || b.spriteName == "grand_forge")) { shop = &b; break; }
    if (!shop)
      for (auto& b : w.buildings)
        if (b.settlement == pl.settlement && (b.spriteName == "workshop" || b.spriteName == "sawmill")) { shop = &b; break; }
    if (shop) {
      float fx = std::cos(shop->rot), fy = std::sin(shop->rot);
      Vec2 p{shop->x + fx * 15.f + (-fy) * 4.f, shop->y + fy * 15.f + fx * 4.f};
      teleport(p, std::atan2(shop->y - p.y, shop->x - p.x), -0.02f);
      pl.thirdPerson = true;
      shot("10_workshop.png");
    }
    demoStep_ = 7;
    demoReal_ = 0;
  } else if (demoStep_ == 7 && demoReal_ > 0.8f) {
    // market stall: stand in front of a food stall and open the market panel
    modal_ = Modal::None;
    const Settlement& ps = w.settlements[(size_t)pl.settlement];
    for (int bi : ps.marketStalls) {
      if (bi < 0 || bi >= (int)w.buildings.size()) continue;
      const Building& sb = w.buildings[(size_t)bi];
      if (sb.stallRes < 0 || !sim_.econ.def(sb.stallRes).food) continue;
      float fx = std::cos(sb.rot), fy = std::sin(sb.rot);
      Vec2 p{sb.x + fx * 7.5f - fy * 2.5f, sb.y + fy * 7.5f + fx * 2.5f};
      teleport(p, std::atan2(sb.y - p.y, sb.x - p.x), -0.03f);
      pl.thirdPerson = true;
      marketStall_ = bi;
      marketMsg_.clear();
      modal_ = Modal::Market;
      shot("11_market.png");
      break;
    }
    demoStep_ = 8;
    demoReal_ = 0;
  } else if (demoStep_ == 8) {
    // morning commute: wind the clock back to 07:00 and run fast so the streets fill and people pair up to chat
    // Wait until the market screenshot has been written before changing the scene, or 11_market.png
    // captures this setup instead of the open market panel.
    if (pendingShot_.empty() && speed_ != 8) {
      sim_.setHour(7);
      speed_ = 8;
      modal_ = Modal::None;
      demoReal_ = 0;
    }
    if (demoReal_ > 2.3f && pendingShot_.empty()) {
      const Settlement& s = w.settlements[(size_t)pl.settlement];
      Vec2 c = s.plaza;
      int n = 0;
      float sx = 0, sy = 0;
      for (auto& a : sim_.agents) {
        if (!a.alive || a.settlement != pl.settlement || !a.moving) continue;
        if (std::fabs(a.x - s.center.x) > s.radius * 1.2f) continue;
        sx += a.x;
        sy += a.y;
        ++n;
      }
      if (n > 4) c = {sx / (float)n, sy / (float)n};
      Vec2 p{c.x - 16.f, c.y + 9.f};
      for (int k = 0; k < 24 && (w.buildingAt(p.x, p.y, 1.4f) >= 0 || w.heightAt(p.x, p.y) < 0.5f); ++k) {
        p.x = c.x - 14.f - 2.f * (float)(k % 6);
        p.y = c.y + 8.f + 3.f * (float)(k / 6);
      }
      teleport(p, std::atan2(c.y - p.y, c.x - p.x), -0.02f);
      pl.thirdPerson = true;
      shot("12_commute.png");
      demoStep_ = 9;
      demoReal_ = 0;
    }
  } else if (demoStep_ == 9 && demoReal_ > 0.5f) {
    speed_ = 1;
    modal_ = Modal::Map;
    townPlan_ = false;
    shot("08_map.png");
    demoStep_ = 20;
    demoReal_ = 0;
  } else if (demoStep_ == 20 && demoReal_ > 0.8f) {
    townPlan_ = true;
    shot("14_town_plan.png");
    demoStep_ = 21;
    demoReal_ = 0;
  } else if (demoStep_ >= 21 && demoStep_ <= 26 && demoReal_ > 0.8f) {
    // a street of houses, then indoors: a home by day and by night, the tavern, a workshop, the church
    modal_ = Modal::None;
    static const char* kNames[] = {"15_street.png", "16_home.png", "17_home_at_night.png", "18_tavern.png", "19_workshop_inside.png", "20_temple_inside.png"};
    const int k = demoStep_ - 21;
    sim_.setHour(k == 2 ? 23 : (k == 1 || k == 3 ? 19 : 10));
    for (int i = 0; i < 45; ++i) sim_.tick();
    const Settlement& s = w.settlements[(size_t)pl.settlement];
    const Building* b = nullptr;
    float best = 1e30f;
    for (auto& c : w.buildings) {
      if (c.settlement != s.id || c.rooms.empty()) continue;
      const bool fits = k == 0 ? c.structureId == "house_medium" : (k <= 2 ? c.structureId == "house_medium" && c.rooms.size() >= 4 : (k == 3 ? c.structureId == "tavern" : (k == 4 ? c.spriteName == "forge" : c.structureId == "temple")));
      const float d = std::fabs(dist({c.x, c.y}, s.center) - s.radius * 0.45f);
      if (fits && d < best) best = d, b = &c;
    }
    if (b) {
      if (k == 0) {
        // on the cobbles, looking along the row of fronts
        const Vec2 p = b->toWorld(-6.f, b->d * 0.5f + 2.4f), q = b->toWorld(20.f, b->d * 0.5f + 1.2f);
        teleport(p, std::atan2(q.y - p.y, q.x - p.x), 0.05f);
        pl.thirdPerson = false;
      } else {
        size_t room = 0;
        if (k == 2)
          while (room + 1 < b->rooms.size() && (b->rooms[room].type != RM_chamber || b->rooms[room].floor == 0)) ++room;
        const Room& rm = b->rooms[room];
        const Vec2 p = k == 2 ? b->toWorld((rm.u0 + rm.u1) * 0.5f, rm.v1 - 0.35f) : b->toWorld(0.f, rm.v1 - 0.5f);
        const Vec2 q = b->toWorld((rm.u0 + rm.u1) * 0.5f, rm.v0);
        teleport(p, std::atan2(q.y - p.y, q.x - p.x), k == 2 ? -0.35f : -0.12f, rm.floor);
        pl.thirdPerson = false;
      }
      shot(kNames[k]);
    }
    demoStep_ = k == 5 ? 30 : demoStep_ + 1;
    demoReal_ = 0;
  } else if (demoStep_ >= 30 && demoStep_ <= 33 && demoReal_ > 0.8f) {
    // the stairs of a house from the front room, on the way up, and from the landing; then the street in the evening
    static const char* kNames[] = {"22_stairs.png", "23_on_the_stairs.png", "24_landing.png", "25_street_in_the_evening.png"};
    const int k = demoStep_ - 30;
    const Settlement& s = w.settlements[(size_t)pl.settlement];
    const Building* b = nullptr;
    float best = 1e30f;
    for (auto& c : w.buildings) {
      const float d = std::fabs(dist({c.x, c.y}, s.center) - s.radius * 0.45f);
      if (c.settlement == s.id && c.structureId == "house_large" && c.twoFloors() && d < best) best = d, b = &c;
    }
    if (b && k == 3) {
      sim_.setHour(20);
      for (int i = 0; i < 50; ++i) sim_.tick();
      const Vec2 p = b->toWorld(-7.f, b->d * 0.5f + 3.2f), q = b->toWorld(12.f, b->d * 0.5f - 1.f);
      teleport(p, std::atan2(q.y - p.y, q.x - p.x), 0.12f);
      pl.thirdPerson = false;
      shot(kNames[k]);
    } else if (b) {
      const Stairs& st = b->stairs;
      const float side = (float)st.side;
      const Vec2 from[] = {{-side * std::min(b->w * 0.5f - 0.9f, 2.2f), st.v0 + 0.9f}, {st.mid(), st.v1 + (st.v0 - st.v1) * 0.35f}, {st.inner() - side * 0.55f, b->d * 0.5f - 0.8f}};
      const Vec2 to[] = {{st.inner(), st.v1 - 0.9f}, {st.mid(), st.v0}, {st.inner() - side * 0.2f, st.v0 - 1.f}};
      const Vec2 p = b->toWorld(from[k].x, from[k].y), q = b->toWorld(to[k].x, to[k].y);
      pl.thirdPerson = k == 1;
      teleport(p, std::atan2(q.y - p.y, q.x - p.x), k == 2 ? -0.3f : (k == 1 ? 0.1f : 0.05f), k == 2 ? 1 : 0);
      shot(kNames[k]);
    }
    demoStep_ = k == 3 ? 27 : demoStep_ + 1;
    demoReal_ = 0;
  } else if (demoStep_ == 27 && demoReal_ > 0.8f) {
    // a conversation in the street
    if (demoTalk()) shot("21_talk.png");
    demoStep_ = 28;
    demoReal_ = 0;
  } else if (demoStep_ == 28 && demoReal_ > 0.8f) {
    // the family tree of somebody in the middle of life with plenty of relatives
    for (size_t i = 1; i < sim_.families.all().size() && !tree_; ++i) {
      const PersonId id = (PersonId)i;
      const Person& p = sim_.families.person(id);
      if (p.alive() && p.father && sim_.families.spouseOf(id) && p.children.size() >= 3 && p.children.size() <= 6 && sim_.families.siblingsOf(id).size() >= 2 &&
          !sim_.families.person(p.children[0]).children.empty())
        openTree(id);
    }
    if (tree_) shot("26_family_tree.png");
    demoStep_ = 29;
    demoReal_ = 0;
  } else if (demoStep_ == 29 && demoReal_ > 0.8f) {
    // married into a noble house
    for (const Agent& a : sim_.agents) {
      if (sim_.families.person(a.person).house < 0 || !sim_.playerMayCourt(a)) continue;
      sim_.player.known[a.id].favours = 2;
      sim_.player.coin += 100;
      sim_.nobility.seats[a.settlement].favour = 100.f;
      if (sim_.playerPropose(a.id) == Sim::Courted::Yes) break;
    }
    openTree(sim_.player.person);
    shot("27_your_family.png");
    demoStep_ = 40;
    demoReal_ = 0;
  } else if (demoStep_ == 40 && demoReal_ > 0.8f) {
    // where most children play
    tree_ = kNoPerson;
    leaveTalk();
    modal_ = Modal::None;
    sim_.setHour(15);
    demoChildren();
    shot("28_children.png");
    demoStep_ = 10;
    demoReal_ = 0;
  } else if (demoStep_ == 10 && demoReal_ > 0.8f) {
    tree_ = kNoPerson;
    leaveTalk();
    modal_ = Modal::None;
    scene_ = Scene::Editor;   // editor shows the preview of the island already generated
    shot("09_editor_after_play.png");
    demoStep_ = 11;
    demoReal_ = 0;
  } else if (demoStep_ == 11 && demoReal_ > 0.8f) {
    TRACE("[trace] demo finished, quitting\n");
    // raylib writes screenshots beside the executable's storage path: move them into the demo folder
    for (const char* n : {"01_generating.png", "02_editor_preview.png", "03_first_person_dock.png", "04_third_person_dock.png",
                          "05_town_plaza.png", "07_guild_hall.png", "08_map.png", "09_editor_after_play.png", "06_countryside_road.png", "10_workshop.png", "11_market.png", "12_commute.png",
                          "13_jobs_board.png", "14_town_plan.png", "15_street.png", "16_home.png", "17_home_at_night.png", "18_tavern.png",
                          "19_workshop_inside.png", "20_temple_inside.png", "21_talk.png", "22_stairs.png", "23_on_the_stairs.png", "24_landing.png", "25_street_in_the_evening.png", "26_family_tree.png", "27_your_family.png", "28_children.png"}) {
      std::error_code ec;
      std::filesystem::rename(n, util::pathJoin(demoDir_, n), ec);
    }
    quit_ = true;
  }
}
