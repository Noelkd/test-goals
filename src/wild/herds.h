#pragma once
// The cattle, sheep and goats around the player, moving in real time like the people of sim/crowd.h.
//
// Sim::livestock says which there are and where each herd is; this shows what they do. A herd spreads out round its keeper,
// grazing, and lies down at night. In winter it stands in the farmyard. Beasts that have been sold follow the drover, in
// their footsteps, to the butcher's door. They step aside for the player, and nobody can hurt them.
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/rng.h"
#include "sim/crowd.h"
#include "sim/livestock.h"
#include "wild/wildlife.h"

namespace wild {

struct HerdAnimal {
  uint32_t beast = 0;     // Beast::id
  uint32_t herd = 0;      // Herd::id, or 0 once it has been sold
  uint32_t party = 0;     // Party::id, once a drover has it
  int place = 0;          // in the line behind the drover
  Animal a;
  Vec2 goal;
  bool going = false;
  double until = 0;       // it stays where it is
  bool seen = false;
  double met = 0;  // when it came into view
};

class Herds {
 public:
  static constexpr float kWake = 240.f;   // metres from the player within which they are alive
  static constexpr size_t kMost = 260;    // of them at once, the nearest herds first

  void reset(const Sim& sim, const Crowd& crowd);
  // minutes of the simulation, so real seconds at normal speed. Call it every frame, after Crowd::update.
  void update(const Sim& sim, const Crowd& crowd, float minutes);
  const std::vector<HerdAnimal>& all() const { return all_; }
  const HerdAnimal* inFront(const Sim& sim) const;  // the one the player looks at from near by
  std::string title(const Sim& sim, const HerdAnimal& h) const;  // "An ewe of Tom Reed's herd, 3 years old"

  static float spreadOf(const Herd& h, bool yard);  // metres from the middle to the edge of a herd

 private:
  // Beasts that were sold and the drover who fetches them. In the simulation they are at the butcher's long before the
  // drover one sees has walked there, so this lasts until that one gets in at a door.
  struct Party {
    uint32_t id = 0;
    int driver = -1, from = -1;
    uint8_t kind = 0;
    std::vector<Beast> beasts;
    Vec2 pasture;              // where they graze until the drover comes
    float spread = 6;
    bool collected = false, stolen = false;
    std::vector<Vec2> steps;   // where the drover walked, the last at the end
  };
  void parties(const Sim& sim, const Crowd& crowd);
  void milking(const Sim& sim, const Crowd& crowd);
  const Party* party(uint32_t id) const;
  void sync(const Sim& sim, const Crowd& crowd, bool fresh);
  bool spot(const Sim& sim, Vec2 middle, float spread, Vec2* out);
  void think(const Sim& sim, HerdAnimal& h, Vec2 middle, float spread, bool night);
  void walk(HerdAnimal& h, float pace, float minutes);

  std::vector<HerdAnimal> all_;
  std::unordered_map<uint32_t, std::pair<Vec2, float>> where_;  // herd -> middle and spread
  std::vector<Party> parties_;
  struct Milked { uint32_t herd = 0, beast = 0; int turn = -1; Vec2 at; float yaw = 0; int maid = -1; };
  std::vector<Milked> milked_;  // which beast stands before each dairymaid at work here
  double clock_ = 0;
  int32_t minute_ = -1;
  Vec2 from_{-1e9f, -1e9f}, player_{-1e9f, -1e9f};
  Rng rng_;
};

Species speciesOfStock(uint8_t stockKind);

}  // namespace wild
