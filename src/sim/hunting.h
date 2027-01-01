#pragma once
// The wild animals of the whole island, and those who live by shooting them.
//
// The countryside is divided into dens, squares of 160 m, most of which are home to a family of one kind. Which one follows
// from the seed. This is the one list of who is alive in them: wild/wildlife.h brings the dens round the player to life from it,
// and hunters and poachers (hunts="true" in assets/jobs) take their meat, skins and furs out of it wherever they are. What is
// shot is gone from the den, for everybody. Lost ones are made up for in time, hares fast and deer slowly.
// Hunters go for deer, hares and foxes, and leave the last of a family alone. Poachers do not.
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "world/world.h"

class Sim;
struct Agent;

class Hunting {
 public:
  static constexpr float kDen = 160.f;  // side of a den, metres
  static constexpr int kKinds = 6;      // wild::SP_COUNT

  struct Den {
    int x = 0, y = 0;      // which square
    uint8_t species = 0;   // wild::Species
    int count = 0;         // in the family when nobody is missing
    uint32_t gone = 0;     // killed and not made up for yet, one bit each
    Vec2 home;
    int alive() const;
  };
  struct Tally {  // since the world began
    std::array<int, kKinds> shot{};  // by hunters and poachers
    int poached = 0, born = 0;
    double meat = 0;
  };

  void found(Sim& sim);                 // a new island
  void clear() { dens.clear(), index_.clear(), reach_.clear(), where_.clear(), tally = {}; }
  void minute(Sim& sim);                // who hits something
  void night(Sim& sim);                 // young ones, and dens that had to make way for a house

  const Den* at(int x, int y) const;    // the family of that square, or nullptr
  void killed(int x, int y, int member);
  bool giveGround(Sim& sim, Agent& a, uint32_t salt);  // sends them to a den (Agent::pitch); false if there is nothing to hunt
  float plenty(int town) const;         // part of the game within reach that is alive, 0..1
  std::string text(const Agent& a) const;  // "stalking deer"; empty without a den
  std::vector<int> alive() const;       // by kind, all over the island

  std::vector<Den> dens;
  Tally tally;

 private:
  void chart(const Sim& sim);           // index_ and reach_ anew
  bool fair(const Den& d, bool poacher) const;  // may they shoot one here?
  std::unordered_map<int64_t, int> index_;
  std::vector<std::vector<int>> reach_;      // settlement -> dens worth a walk
  std::unordered_map<int, int> where_;       // hunter -> den
  size_t houses_ = 0;
};
