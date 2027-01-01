#pragma once
// The cats, dogs and mice of the towns: which there are, where the strays among them live, and whose pet each one is.
//
// This is the register of the whole island, kept from night to night; the animals one sees around the player are in
// wild/town_animals.h. A pet belongs to a person, not to an agent or a house: its home is wherever its owner lives, so it
// moves with them. When the owner dies it stays with the household, goes to the next of kin, or is a stray again.
//
// Mice live on the corn in the granary of the town, and breed as long as there is some. Cats catch them, so a town with few
// cats has many mice and loses more corn. Dogs and cats with a home get a bite from the larder of their owner.
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/rng.h"
#include "sim/family.h"
#include "world/world.h"

class Sim;

enum PetKind : uint8_t { PK_cat = 0, PK_dog, PK_mouse, PK_COUNT };
const char* petKindName(uint8_t kind);  // "cat"

struct Pet {
  uint32_t id = 0;              // for good, and never 0
  uint8_t kind = PK_cat;
  uint8_t coat = 0;             // 0 .. kCoats - 1
  bool male = false;
  float size = 1;
  std::string name;             // given by its first owner
  PersonId owner = kNoPerson;   // kNoPerson: a stray
  int town = 0;                 // of the player's own: the town they were last in
  Vec2 haunt;                   // the corner of the town where a stray lives
  bool along = false;           // the player's own: comes with them instead of living at home
};

class Pets {
 public:
  static constexpr int kCoats = 4;
  static constexpr int kMost = 5;       // that one person can keep

  void found(const Sim& sim);           // a new island
  void feed(Sim& sim);                  // what they ate since last night; before night()
  void night(const Sim& sim);           // strays find a home or are born; pets of the dead find a new owner

  const std::vector<Pet>& all() const { return pets_; }
  const Pet* find(uint32_t id) const;   // nullptr once it is gone
  std::vector<const Pet*> of(PersonId owner) const;
  // The building a pet lives in, or -1: a stray, or an owner without a home (the player, until they marry).
  int homeOf(const Sim& sim, const Pet& p) const;
  int count(uint8_t kind, bool strays) const;

  enum class Adopted : uint8_t { Yes, Taken, TooMany, Gone };
  Adopted adopt(const Sim& sim, uint32_t id, PersonId owner);  // moves in with them from now on
  void release(uint32_t id, Vec2 where, int town);             // a stray again, there
  void bring(uint32_t id, bool along);                         // the player's: come along, or live at home
  void caught(uint32_t id);                                    // a mouse that was too slow

  struct Tally { double corn = 0, scraps = 0; int born = 0, caught = 0; float cornToday = 0; } tally;  // what the mice and the pets ate, in food; mice that were born, and that cats caught at night

 private:
  void breedMice(const Sim& sim, int town, std::vector<uint32_t>& mice, int cats);
  Pet& add(const Sim& sim, uint8_t kind, int town);
  bool findHaunt(const Sim& sim, Pet& p);
  static int townOf(const Sim& sim, PersonId owner);
  void give(const Sim& sim, Pet& p, PersonId owner);
  void remove(size_t i);
  std::array<int, PK_COUNT> strayTarget(const Sim& sim, int town) const;
  std::array<int, PK_COUNT> petTarget(const Sim& sim, int town) const;
  void homesOf(const Sim& sim, int town, std::vector<int>& homes) const;  // where people live, in order
  PersonId keeperIn(const Sim& sim, int home) const;  // a grown villager there, or kNoPerson

  std::vector<Pet> pets_;
  std::unordered_map<uint32_t, size_t> at_;  // id -> index in pets_
  uint32_t last_ = 0;
  Rng rng_;
};
