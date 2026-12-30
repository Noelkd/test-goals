#pragma once
// Who a home belongs to, and who pays for living in it.
//
// The homes that stood in the towns when the story begins are the ruling house's, which lets them: one lease for every
// home, on parchment (Contracts::Lease), for 120 days and then for as many again. The household shares the rent on rent
// day, each by what they can spare. What they cannot pay is owed. Nobody is put out for a bad month: only when a lease
// runs out with too much owed, and then with ten days' notice.
// Whatever is built in a town later is held for good (Contracts::Title), for a small tithe to the house that has the land.
// Village homes belong to those who live there, and cost nothing.
//
// The house pays tax on its rents, and lives on them: it keeps only so much of the town's taxes as the rents fall short of
// what it kept before (Nobility::night). So its income stays what it was, and the rents end up with the town.
// With rent="0" and tithe="0" in assets/nobility/houses.xml the island is as it was without any of this.
// Everything runs on the main thread: night() in Sim::finishDay, before Nobility::night.
#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"

class Sim;

// <leases> in assets/nobility/houses.xml. First guesses, all of them. Coins and days.
struct LeaseRules {
  float rent = 0.05f, most = 0.17f, rise = 0.1f;  // a day for each place in a home; the most it may come to, and by what part it goes up when somebody who has always paid renews
  int days = 120, every = 5, notice = 10;         // how long a lease runs, the days between two rent days, and those left to somebody who has to go
  float behind = 10;                              // so many days' rent owed at the end, and it is not renewed
  float keeps = 8;                                // coins nobody has to pay rent from
  float tax = 0.2f;                               // of the rents, to the town
  float tithe = 0.1f, titheShop = 0.2f;           // a day, for a home and for any other building
};

class Leases {
 public:
  struct Lease {
    int building = -1, town = 0;
    PersonId tenant = kNoPerson;      // in whose name it is; the household pays together
    float rent = 0;                   // a day
    int from = 0, until = 0;          // days
    double owed = 0;
    int out = -1;                     // the day by which they have to be gone, or -1
    bool late = false;                // has owed more than a rent day's worth since it was signed
    uint32_t paper = 0;               // in Sim::contracts; 0: still to be signed
  };
  struct Tally {
    int made = 0, renewed = 0, passed = 0, ended = 0, putOut = 0, titles = 0;  // passed: to somebody else of the household
    double due = 0, paid = 0, tax = 0, tithes = 0, lost = 0;
  };

  std::vector<Lease> leases;
  Tally tally;

  void found(Sim& sim);               // every home has its lease, some with only a few days to go
  void night(Sim& sim);
  const Lease* at(int building) const;
  void written(int building, uint32_t paper);         // a lease is signed (Contracts::write)
  double rents(int town) const { return (size_t)town < rents_.size() ? rents_[(size_t)town] : 0.0; }  // of last night, after tax: what the house has to live on
  bool letHere(const Sim& sim, int building) const;   // a home of the ruling house
  std::string text(const Sim& sim, int building) const;  // "Let by House Thornhold for 0.3 coins a day, until day 87"; empty where there is nothing to tell

 private:
  PersonId headOf(const Sim& sim, int building, PersonId before) const;
  void begin(Sim& sim, int building, PersonId tenant, float rent);
  void collect(Sim& sim, Lease& l);
  void putOut(Sim& sim, Lease& l);
  void tithes(Sim& sim);
  std::unordered_map<int, size_t> index_;             // building -> leases
  std::set<int> titled_;                              // buildings held for good, with the paper asked for
  std::vector<double> rents_;
};
