// Cats, dogs and mice in the game client: hands them to the renderer, and the panel in which the player strokes one,
// adopts it, or tells it to come along or to stay at home. How they live is in sim/pets.h and wild/town_animals.h, how
// they look in game/beast.cpp.
#include <algorithm>
#include <cmath>

#include "game/app.h"
#include "game/ui.h"

namespace {
std::string titled(std::string s) {
  if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
  return s;
}
}  // namespace

void App::drawTownAnimals() {
  const World& w = sim_.world;
  const Vec2 cam{camera_.position.x, camera_.position.z};
  const int camIn = w.insideOf(cam.x, cam.y);
  for (const wild::TownAnimal& t : town_.all()) {
    if (t.hidden) continue;
    const Vec2 at = t.a.f.pos;
    if (t.building < 0) {
      renderer_.beasts.add(t.a, w);
      continue;
    }
    // the walls hide what is in other houses, except through the open doors of those close by
    if (t.building != camIn && dist(at, cam) > 25.f) continue;
    const float floor = w.groundAt(at.x, at.y);
    renderer_.beasts.add(t.a, w, &floor);
  }
}

// The animal that E would stroke: the one looked at, when no villager is nearer to the eye.
const wild::TownAnimal* App::petInFront() const {
  float score = 0;
  const wild::TownAnimal* t = town_.inFront(sim_, &score);
  if (!t) return nullptr;
  const Body* b = sim_.villagerInFront(crowd_);
  const Pet* p = sim_.pets.find(t->pet);
  if (p && p->owner == sim_.player.person && (b || nearestGuildHall(12.f))) return nullptr;  // one's own is always about, and can wait
  if (b && wild::TownAnimals::scoreOf(sim_.player, b->pos) < score) return nullptr;
  return t;
}

// "Rufus, your dog", "Tib, the cat of Wren Miller", "a stray cat"
std::string App::petTitle(const Pet& p) const {
  const std::string kind = petKindName(p.kind);
  if (p.owner == kNoPerson) return (p.kind == PK_mouse ? "a " : "a stray ") + kind;
  return p.name + ", " + (p.owner == sim_.player.person ? "your " + kind : "the " + kind + " of " + sim_.families.person(p.owner).name());
}

bool App::startPet() {
  const wild::TownAnimal* t = petInFront();
  const Pet* p = t ? sim_.pets.find(t->pet) : nullptr;
  if (!p) return false;
  pet_ = p->id;
  petLog_.clear();
  static const char* const kSees[PK_COUNT] = {"It looks up at you with half-closed eyes.", "It looks up at you and wags its tail.", "It sits very still, and its whiskers tremble."};
  petLog_.push_back({false, kSees[p->kind]});
  const Player& pl = sim_.player;
  town_.greet(pet_, pl.pos);
  const Vec2 at = t->a.f.pos;
  const float height = wild::kind(t->a.species).height * t->a.size, ground = sim_.world.groundAt(at.x, at.y);
  lookAtSpeaker(at, ground, height);
  // bend down to it: it should fill a good part of the view above the panel
  const Vector3 eye{pl.pos.x + (at.x - pl.pos.x) * 0.2f, ground + std::max(0.55f, height * 1.5f), pl.pos.y + (at.y - pl.pos.y) * 0.2f};
  const float away = std::max(0.3f, dist({eye.x, eye.z}, at)), down = std::atan2(eye.y - (ground + height * 0.5f), away);
  const float fov = std::clamp(2.f * std::atan2(height * 1.9f, away), 0.12f, 1.f);  // radians
  camera_.position = eye;
  camera_.target = {eye.x + (at.x - eye.x) / away, eye.y - std::tan(down + fov * 0.21f), eye.z + (at.y - eye.z) / away};
  camera_.fovy = fov * RAD2DEG;
  setModal(Modal::Pet);
  return true;
}

std::vector<App::PetChoice> App::petChoices(const Pet& p) const {
  std::vector<PetChoice> v = {{PetAct::Stroke, "Stroke it"}};
  if (p.owner == kNoPerson) {
    v.push_back({PetAct::Adopt, "Take it as your pet"});
  } else if (p.owner == sim_.player.person) {
    if (sim_.pets.homeOf(sim_, p) >= 0) v.push_back(p.along ? PetChoice{PetAct::Home, "Go home, " + p.name} : PetChoice{PetAct::Along, "Come with me, " + p.name});
    v.push_back({PetAct::Release, "Let it go free"});
  }
  v.push_back({PetAct::Leave, "Leave it be"});
  return v;
}

void App::petChoose(PetAct act) {
  const Pet* p = sim_.pets.find(pet_);
  if (!p) return closeModal();
  const uint8_t kind = p->kind;
  auto say = [&](const std::string& you, const std::string& it) { petLog_.push_back({true, you}), petLog_.push_back({false, it}); };
  switch (act) {
    case PetAct::Stroke: {
      static const char* const kLikes[PK_COUNT][3] = {{"It purrs.", "It pushes its head into your hand.", "It rolls over, thinks better of it, and washes a paw."},
                                                      {"Its tail beats the ground.", "It licks your hand.", "It leans against your leg with all its weight."},
                                                      {"It runs once round your palm.", "It sniffs at your thumb.", "It holds on to your finger with both paws."}};
      say("There now.", kLikes[kind][petLog_.size() / 2 % 3]);
      break;
    }
    case PetAct::Adopt:
      switch (sim_.pets.adopt(sim_, pet_, sim_.player.person)) {
        case Pets::Adopted::Yes: {
          p = sim_.pets.find(pet_);
          const bool home = sim_.pets.homeOf(sim_, *p) >= 0;
          if (kind == PK_dog && home) sim_.pets.bring(pet_, true);  // a dog wants to be with its owner
          std::string how;
          if (home && kind != PK_dog) how = "It will live at your home from now on.";
          else if (kind == PK_mouse) how = "It climbs into your pocket, and will come out when you are indoors.";
          else how = home ? "It will follow you, and lives at your home." : "You have no home for it, so it goes where you go.";
          say("From now on you are " + p->name + ".", how);
          break;
        }
        case Pets::Adopted::TooMany: say("Will you come with me?", util::fmt("You have %d pets already, and can keep no more.", Pets::kMost)); break;
        default: say("Will you come with me?", "It belongs to somebody else now."); break;
      }
      break;
    case PetAct::Along: sim_.pets.bring(pet_, true); say("Come with me, " + p->name + ".", kind == PK_mouse ? "It climbs into your pocket." : "It gets up at once."); break;
    case PetAct::Home: sim_.pets.bring(pet_, false); say("Go home, " + p->name + ".", "It knows the way."); break;
    case PetAct::Release: {
      const std::string name = p->name;
      sim_.pets.release(pet_, sim_.player.pos, sim_.player.settlement);
      say("Off you go, " + name + ".", "It looks back at you once.");
      break;
    }
    case PetAct::Leave: closeModal(); break;
  }
}

void App::updatePet() {
  const Pet* p = sim_.pets.find(pet_);
  if (!p || IsKeyPressed(KEY_E)) return closeModal();
  const auto choices = petChoices(*p);
  for (size_t k = 0; k < choices.size() && k < 9; ++k)
    if (IsKeyPressed(KEY_ONE + (int)k) || IsKeyPressed(KEY_KP_1 + (int)k)) return petChoose(choices[k].act);
}

void App::drawPetPanel(ScreenSize screen) {
  const Pet* p = sim_.pets.find(pet_);
  if (!p) return;
  const auto choices = petChoices(*p);
  std::vector<TalkChoice> rows;
  for (const PetChoice& c : choices) rows.push_back({c.text, true, c.act == PetAct::Adopt});
  const std::string title = titled(petTitle(*p));
  const int home = sim_.pets.homeOf(sim_, *p);
  std::string where;
  if (p->owner == kNoPerson) where = "belongs to nobody";
  else if (home >= 0) where = "lives " + (p->owner == sim_.player.person ? std::string("at your home") : "with the " + sim_.householdName(home) + " family");
  const int chosen = talkPanel(screen, title, where, petLog_, rows);
  if (chosen >= 0) petChoose(choices[(size_t)chosen].act);
}

// --pet KIND: a few steps from one of the strays of the town.
void App::startAtPet(const std::string& what) {
  int kind = 0;
  while (kind < PK_COUNT && what != petKindName((uint8_t)kind)) ++kind;
  if (kind == PK_COUNT) return toast("Pets are cats, dogs and mice. There is no \"" + what + "\".", 1);
  sim_.setHour(opt_.hour >= 0 ? opt_.hour : (kind == PK_cat ? 19 : 10));
  const World& w = sim_.world;
  Player& pl = sim_.player;
  const Pet* best = nullptr;
  Vec2 stand;
  float yaw = 0;
  for (const Pet& p : sim_.pets.all()) {
    if (p.kind != kind || p.owner != kNoPerson || (best && dist2(p.haunt, pl.pos) >= dist2(best->haunt, pl.pos))) continue;
    for (int k = 0; k < 12; ++k) {
      const float a = (float)k * PI / 6.f, away = kind == PK_mouse ? 1.6f : 2.4f;
      const Vec2 q{p.haunt.x + std::cos(a) * away, p.haunt.y + std::sin(a) * away};
      if (w.blocked(q.x, q.y, 0.6f) || w.insideOf(q.x, q.y) >= 0 || !w.clearLine(q, p.haunt)) continue;
      best = &p, stand = q, yaw = a + PI;
      break;
    }
  }
  if (!best) return toast("There is no stray " + what + " near.", 1);
  pl.pos = stand, pl.yaw = yaw, pl.pitch = kind == PK_mouse ? -0.7f : -0.42f;
  pl.thirdPerson = false;
  arrive(w.groundAt(stand.x, stand.y));
  town_.reset(sim_, crowd_);
}
