#pragma once
// Decides what is heard on the island: the beds of wind, sea, woods and crowds by place and hour, bells and
// people at work around the player, and every blow of a fight. It only watches; the mixer makes the noise.
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "audio/mixer.h"
#include "combat/skirmish.h"
#include "wild/birds.h"
#include "wild/herds.h"

namespace audio {

// What there is to hear around a place, 0 none .. 1 all around
struct Surroundings {
  float sea = 0, river = 0, woods = 0, fields = 0, town = 0;
  Vec2 toSea, toRiver, toWoods;                       // which way it lies; short when it is on all sides
  int building = -1, room = -1, floor = 0;
  float hearth = 0;
};
Surroundings lookAround(const World& w, Vec2 at, int floor = 0);
// How loud the people around are, 0..1: those who are up, and mostly those in the same place
float bustleAt(const Sim& sim, const Crowd& crowd, Vec2 at, int building, int floor = 0);

class Soundscape {
 public:
  void reset();       // after a new world
  // Once a frame, after the fight. speed: sim minutes per second.
  void update(Mixer& mix, const Sim& sim, const Crowd& crowd, combat::Skirmish& fights, float dt, float speed);
  // The calls of this frame, each from the bird that makes it. After update().
  void birds(Mixer& mix, const Sim& sim, const std::vector<wild::BirdCall>& calls);
  // Now and then a cow, sheep or goat close by calls. After update().
  void herds(Mixer& mix, const Sim& sim, const std::vector<wild::HerdAnimal>& beasts, float dt, float speed);
  static void silence(Mixer& mix);

 private:
  struct Worker { float next = 0; int left = 0; bool near = false; };
  void beds(Mixer& mix, const Sim& sim, float day, float dt);
  void insects(Mixer& mix, const Sim& sim, float day, float dt);
  void people(Mixer& mix, const Sim& sim, const Crowd& crowd, float dt);
  void shows(Mixer& mix, const Sim& sim, const Crowd& crowd, float dt, float speed);
  void bells(Mixer& mix, const Sim& sim, float speed);
  void fight(Mixer& mix, const Sim& sim, combat::Skirmish& fights, bool jumped);
  bool now(float perSecond, float dt) { return rng_.f() < perSecond * dt; }
  float muffleTo(const Body& b) const { return b.building != here_.building ? 0.6f : (b.floor != here_.floor ? 0.45f : 0.f); }

  Rng rng_;
  Surroundings here_;
  Vec2 last_;
  bool started_ = false;
  float bustle_ = 0, look_ = 0, gust_ = 0.5f, gustTo_ = 0.5f;
  int32_t minute_ = 0;
  float herdRest_ = 4;                           // seconds until the next beast is heard
  float birdRest_ = 0;                           // seconds until another far bird is heard
  std::unordered_map<int, Worker> workers_;      // agents one can hear working
  struct Playing { float next = 0, takings = 0; bool clapped = false, near = false; };
  std::unordered_map<int, Playing> playing_;     // performers one can hear
  std::vector<const Body*> talkers_;
  std::unordered_map<int, uint8_t> phases_;      // of the fighters, last frame
  bool drawn_ = false;
  uint8_t weapon_ = 0;
};

}  // namespace audio
