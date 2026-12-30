#pragma once
// Wild animals: deer, hares and foxes that graze and run away, and boar, wolves and bears that fight
// the player and the villagers.
//
// The countryside is divided into dens, squares of 160 m, most of which are home to a family of one kind. Which
// one follows from the seed of the world, so the same wood always has the same wolves. Only the dens around the
// player are alive; the animals live in real time like the Crowd, and fight by the rules of combat/duel.h, so a
// lunge is blocked and answered like the blow of an outlaw. Nothing here knows about drawing (game/beast.h).
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "combat/skirmish.h"
#include "core/rng.h"

namespace wild {

enum Species : uint8_t { SP_deer = 0, SP_hare, SP_fox, SP_boar, SP_wolf, SP_bear, SP_COUNT,
  SP_unicorn = SP_COUNT,  // lives in myth/realm.h, and is drawn like the others
  SP_cat, SP_dog, SP_mouse,  // live in wild/town_animals.h, likewise
  SP_cow, SP_sheep, SP_goat, SP_horse,  // live in wild/herds.h
  SP_ALL };

struct Kind {
  const char* name;
  bool dangerous;
  float health, armour;   // armour also stands for a thick hide
  float bodyHalf;         // metres from the middle to the chest and the rump
  float height;           // at the shoulder
  float walk, run, tired; // metres per second; `tired` once out of breath
  float breath;           // seconds of running at full speed
  float notice;           // metres at which a walking player is noticed; hunters attack or warn from here
  uint8_t weapon;         // combat::WeaponId
  int least, most;        // animals in a family
  int meals, hides, furs; // what the player gets from one
};
const Kind& kind(uint8_t species);

enum Mood : uint8_t {
  MD_graze = 0,  // head down, feeding or sniffing about
  MD_roam,       // walking to another spot
  MD_alert,      // head up, watching
  MD_flee,
  MD_warn,       // a boar or a bear shows that it means it
  MD_hunt,       // after the player or a villager
  MD_dead,
  MD_sit,        // cats, dogs and mice only, like the next
  MD_lie
};

struct Animal {
  uint32_t id = 0;        // the same whenever the den wakes up
  Species species = SP_deer;
  int64_t den = 0;
  int member = 0;
  bool male = false;
  float size = 1;         // of the body, about 1
  uint8_t coat = 0;       // the colours of a cat, dog or mouse
  combat::Fighter f;
  Mood mood = MD_graze;
  float moodFor = 0;      // seconds in this mood
  float moodEnds = 0;     // calm moods last this long
  float speed = 0;        // metres per second, right now
  float stride = 0;       // walk cycle in radians, grows with the distance covered
  float breath = 0;       // seconds of running left
  float deadFor = 0;
  bool cowed = false;     // a hunter that has had enough: from now on it runs away
  Vec2 home, goal;        // goal: where it is walking or running to
  // the head of a hunter
  int tag = 0;                    // its number in a fight is combat::kBeast - tag
  int prey = combat::kNobody;     // whom it watches, warns or hunts: combat::kPlayer or an agent
  int stalk = combat::kNobody;    // a villager it has left its den for
  float range = 0;                // metres it goes from home; more on a raid
  float fed = 0;                  // seconds during which it leaves villagers alone
  float think = 0, hold = 0, circle = 1;
  float overrun = 0;      // seconds a charging boar still runs on
};

class Wildlife : public combat::Beasts {
 public:
  void reset(const Sim& sim);
  const std::vector<Animal>& animals() const { return animals_; }
  // The nearest living animal (dangerous ones only, if asked), or nullptr.
  const Animal* nearest(Vec2 p, float maxDist, bool dangerous = false) const;
  // Looks beyond the living dens for the home of a kind; used to start the game next to one.
  bool findHome(const Sim& sim, Species s, Vec2 from, float maxDist, Vec2* at) const;

  static bool night(const Sim& sim);

  // combat::Beasts
  void step(Sim& sim, Crowd& crowd, combat::Skirmish& fight, combat::Fighter& player, float dt, std::vector<combat::Event>& out) override;
  void struckBy(Sim& sim, combat::Skirmish& fight, int agent, combat::Fighter& villager, int beast, float t0, float t1, std::vector<combat::Event>& out) override;
  const combat::Fighter* fighter(int beast) const override;
  int hunterOf(int agent, Vec2 at) const override;
  bool struck(Sim& sim, combat::Skirmish& fight, combat::Fighter& player, float t0, float t1, float within, std::vector<combat::Event>& out) override;
  int threats() const override;
  void calm() override;

  static constexpr float kDen = 160.f;     // side of a den, metres
  static constexpr float kWake = 620.f;    // dens this near the player come alive
  static constexpr float kNearby = 300.f;  // but they leave villagers alone further away than this
  static constexpr float kForget = 700.f;  // and animals this far away are forgotten

 private:
  struct Family { Species species; int count; Vec2 home; };
  struct Loss { uint32_t members = 0; int32_t minute = 0; };  // killed, one bit each
  bool family(const World& w, int dx, int dy, Family* out) const;
  void wakeDens(const Sim& sim, Vec2 at);
  // One step of the fights: what the animals need to know of the people.
  struct Scene { Sim& sim; Crowd& crowd; combat::Skirmish& fight; combat::Fighter& player; std::vector<combat::Event>& out; };
  void think(Scene& s, Animal& a, float dt);
  bool refuge(const World& w, Vec2 p) const;       // indoors or in a town
  void choosePrey(Scene& s, Animal& a) const;      // the nearest of the player and the villagers
  void hunt(Sim& sim, Animal& a, const combat::Fighter& pl, float dt);
  void bite(Scene& s, Animal& a, float t0, float t1);
  void go(const World& w, Animal& a, Vec2 dir, float speed, float dt, float agility = 1.f);
  void keepApart(const World& w, Animal& a, Vec2 player, const combat::Fighter* prey);
  bool sweptBy(const World& w, const Animal& a, const combat::Fighter& by, float t0, float t1, float* within) const;
  void wounded(Sim& sim, Animal& a, bool felled, int by, Vec2 from, std::vector<combat::Event>& out);
  void raid(Scene& s);                  // now and then a family goes looking for somebody out in the open
  void feed(const Animal& a);           // the den leaves people alone for a while
  void mood(Animal& a, Mood m, float lasts = 0);
  void startle(Animal& a, Vec2 from);  // and the family with it
  void provoke(Animal& a, int prey, std::vector<combat::Event>& out);
  void relax(Animal& a);

  std::vector<Animal> animals_;
  std::vector<int64_t> awake_;
  std::unordered_map<int64_t, Loss> losses_;
  Rng rng_;
  int tags_ = 0;
  float raid_ = 0;          // seconds until hunters may leave their den for a villager
  Vec2 wokeAt_{-1e9f, -1e9f};
  float scan_ = 0;
  bool safe_ = false;       // the player is indoors or in a town, where no animal follows
};

}  // namespace wild
