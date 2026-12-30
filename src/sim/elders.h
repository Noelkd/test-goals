#pragma once
// The elders of the villages: three older people whom hardly anybody bears a grudge, chosen by
// their neighbours for life.
//
// Once a week, if there is something to decide, they call everybody together on the green in the evening. There they
// choose a new elder if one has died, somebody young to learn a trade the village has not (sim/apprentices.h), and a
// family that gets a plot of its own when the homes are full. The family pays for the materials and a little for the plot,
// with a loan if they need one; the neighbours do the work, after their own. The house is theirs, freehold.
// What is paid for the plots goes into the chest of the village, which helps out when a family is a few coins short.
// Everything runs on the main thread: minute() after the agents have moved, night() in Sim::finishDay.
#include <cstdint>
#include <string>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;

class Elders {
 public:
  struct Meeting {
    int speaker = -1;                   // agent
    PersonId speakerIs = kNoPerson;
    Vec2 at;
    float yaw = 0;
    int32_t from = 0, until = 0;        // minutes; before `from` people are on their way
    bool decided = false;
    std::vector<int> who;               // agents who come, the speaker left out
    std::vector<PersonId> were;
    std::vector<Vec2> seats;
  };
  struct Council {
    std::vector<PersonId> elders;
    double chest = 0;
    int last = -1000;                   // day of the last gathering
    std::vector<Meeting> now;           // one, or none
    std::vector<std::string> said;      // what was decided at the last one
  };
  struct Helper {
    int agent = -1, building = -1;
    PersonId was = kNoPerson;
  };
  struct Tally {
    int gatherings = 0, comers = 0, chosen = 0, homes = 0, tooFew = 0, noFamily = 0;
    double help = 0;                    // days of work by neighbours
  };

  std::vector<Council> councils;        // one for each of World::villages
  std::vector<Helper> helpers;          // at work on a neighbour's house
  Tally tally;

  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);
  void settle(Sim& sim);                // at midnight, everybody goes home
  bool isElder(PersonId who) const;
  const Meeting* meetingOf(const Agent& a) const;
  const Helper* helping(const Agent& a) const;
  float fullness(const Sim& sim, int village) const;  // grown people for each place in its homes
  double held() const;                  // coin in the chests
  std::string text(const Sim& sim, const Agent& a) const;      // "at the gathering of the village"
  std::string villageText(const Sim& sim, int village) const;  // who the elders are, and what they decided last

 private:
  void elect(Sim& sim, int village, bool tell);
  bool matters(const Sim& sim, int village) const;
  void call(Sim& sim, int village);
  void decide(Sim& sim, int village);
  bool giveHome(Sim& sim, int village);
  void letGo(Sim& sim, Meeting& m);
  void release(Sim& sim, int agent, PersonId was);
  void help(Sim& sim);
};
