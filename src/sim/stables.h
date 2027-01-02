#pragma once
// Horses once they have left the farm: who owns them, where they stand, who feeds and shoes them, and who sells them.
//
// They are bred by the herds of horse breeders (sim/livestock.h). Dealers walk out to the farm for the young ones and keep
// them in their stable until somebody comes for one. Whoever works with a cart or on horseback needs one (Occupation::horse),
// and so do the lord's family and his knights, for whom the house pays. Without a horse a carter pushes a hand cart.
//
// Every horse eats every day. Grooms and palfreymen look after those in the stables of the town, and the owner pays them for
// it (the service "livery"); where there is no groom, or no room, it stands at home and the owner buys the hay. Shoes and
// harness wear out, and a horse without them does less. A young one comes from the farm with neither: its first owner goes to the
// farrier and the saddler, unless the harness of an earlier horse of theirs is still good. Between towns horses are ridden over, which takes as long as the way.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "sim/livestock.h"

struct Order;

struct Horse {
  Beast beast;
  int owner = -1;                  // agent; -1: nobody's, and the town sells it
  PersonId ownerWas = kNoPerson;
  bool sale = false;               // the owner is a dealer, or nobody
  bool promised = false;           // sold, and the buyer is on the way
  int town = 0, at = -1;           // the building it stands at
  int slot = 0;                    // its place there
  bool groomed = false;            // a groom looked after it last night, and it was not at home on hay
  float care = 0.85f;              // how well it has been fed of late, 0..1
  float shoes = 1, harness = 1;    // 1 new .. 0 worn out
  int unfed = 0;                   // days in a row
  int32_t arrives = 0;             // on the road from another town until this minute
};

class Stables {
 public:
  static constexpr int kOld = 960;     // days after which a horse may die any night
  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);                // before the makers are paid
  void bought(Sim& sim, const Drive& d);       // a dealer is back from the farm with these
  void handOver(Sim& sim, const Order& o);     // a buyer is home with one
  void onOffer(const Sim& sim, std::vector<float>& shelves) const;  // for the price: settlement * resources

  const Horse* find(uint32_t id) const { return const_cast<Stables*>(this)->get(id); }
  const Horse* of(const Agent& a) const;       // the one they own, or nullptr
  // The person who has it with them just now, out of doors: a carter on the road, or a buyer leading it home. -1: it stands at `at`.
  int with(const Sim& sim, const Horse& h) const;
  bool standsAt(const Sim& sim, const Horse& h, Vec2* p, float* yaw) const;  // false when it is out, on the road, or indoors for want of room
  std::string title(const Sim& sim, const Horse& h) const;  // "A horse of Tom Reed's, 5 years old"
  static bool deals(const Sim& sim, const Agent& a);        // is a dealer in horses
  float worth(const Sim& sim, const Horse& h, int town) const;  // coins there, at its age

  float keptHarness(PersonId who) const;       // of a horse that died: 1 new .. 0 none

  std::vector<Horse> all;
  struct Tally { int bred = 0, sold = 0, died = 0, returned = 0, turnedOut = 0; double livery = 0, hay = 0, shoeing = 0; int unshod = 0, unfed = 0, lacking = 0; } tally;  // the last three: last night

 private:
  Horse* get(uint32_t id);
  bool needs(const Sim& sim, const Agent& a) const;
  bool fund(Sim& sim, Agent& a, float need) const;
  void own(Sim& sim, Horse& h, Agent& a);
  void toDealer(Sim& sim, Horse& h, Agent* from);
  bool toGrass(Sim& sim, const Horse& h);
  void place(Sim& sim, Horse& h);
  void customers(Sim& sim);
  void restock(Sim& sim);
  bool shoe(Sim& sim, Agent& a, Horse& h);
  bool harness(Sim& sim, Agent& a, Horse& h);  // the one they have kept, or a new one
  void refit(Sim& sim);  // Agent::horse and Agent::pull as they are now
  std::unordered_map<PersonId, float> kept_;
  std::vector<std::vector<int>> yards_;  // settlement -> its stables
};
