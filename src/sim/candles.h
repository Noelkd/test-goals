#pragma once
// Candles: one in every holder of every room (world/roomlamps.h). They burn while somebody is up in the room and it is
// dark, get shorter, and go out for good. Then somebody of the house takes a new one from their bundle and puts it in.
//
// At home the bundles are Agent::wear of whoever lives there: 250 is a full one, and each candle taken from it leaves it
// smaller. An empty bundle is bought again at the market like everything else. A maker takes from their own wares,
// and so does a priest from what they keep for the altar. Guild halls, taverns, workshops, offices and manors have a
// bundle or two put by (House::spare), and whoever is in charge there pays for more in the morning.
//
// Everything runs on the main thread. How long one burns and how many are in a bundle: burn-hours and bundle in
// assets/economy/economy.xml.
#include <cstdint>
#include <vector>

#include "sim/family.h"

class Sim;
struct Agent;

class Candles {
 public:
  struct Stick {
    int16_t lamp = 0;        // index into lampsInside()
    int8_t room = 0;
    bool always = false;     // on an altar
    bool burning = false;
    float left = 0;          // 1 new .. 0: the holder is empty
  };
  struct House {
    std::vector<Stick> sticks;
    int spare = 0;           // candles put by, where nobody lives who would have a bundle
    float used = 0;          // a day, on average
    int usedToday = 0;
    uint32_t hearths = 0;    // rooms with a fire, bit by bit
    size_t rooms = 0, furniture = 0;  // when the places were counted
  };
  struct Tally {
    long burnt = 0, placed = 0, bought = 0;  // candles burnt down, put in, and bundles bought for halls and the like
    long lit = 0, dark = 0;  // rooms with somebody up in them after nightfall, looked at every few minutes: with a light, without
    double spent = 0;        // coins, by those halls
  };
  std::vector<House> houses;  // by building
  Tally today, last, all;

  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);
  void settle(Sim& sim);      // after a jump in time

  static bool darkAt(int minuteOfDay);     // when candles are lit
  static int bundle(const Sim& sim);       // candles in a bundle, as the market sells them
  static int inBundle(const Sim& sim, uint8_t wear);  // left in one that is in use
  const Stick* stick(int building, int i) const;
  float hoursLeft(const Sim& sim, const Stick& s) const;
  // Puts a candle into an empty holder. False if one is there.
  bool place(int building, int i, float left = 1.f);
  float remove(int building, int i);       // what is left of it, 0 if there is none

 private:
  struct Tending {
    int agent = -1, building = -1, stick = -1;
    PersonId was = kNoPerson;
    int32_t until = 0;
  };
  void sync(const Sim& sim);
  void burn(Sim& sim, float hours);
  void send(Sim& sim);
  void restock(Sim& sim);
  // Who lives in a building, and who keeps their store there: the first, and for everybody the next
  std::vector<int> firstHome_, nextHome_, firstStore_, nextStore_;
  int32_t listedAt_ = -1;
  bool fetchOne(Sim& sim, int building);   // takes a new candle from whatever the house has
  std::vector<uint32_t> up_;               // by building: the rooms somebody is up in
  std::vector<int> have_;                  // and the new candles there are
  std::vector<Tending> tending_;
};
