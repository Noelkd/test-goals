#pragma once
// Adventurers who stay out overnight: they camp in the mountains, and climb with hooks and rope.
//
// In the morning those whose day is a trip into the wilds, and who have the gear between them, meet at a gate of the town in
// parties of up to three. They walk to one of World::climbs, pitch their tents, dig a pit for the fire with the spade, gather wood,
// and climb: up a face of the mountain, or down the wall of a gorge. In the evening they light the fire with flint and tinder,
// cook in the pot and sleep on their camp rolls. While the others are out one of them gathers what grows wild for it; what is
// missing comes out of the food packs. After one or two nights they pack up and walk home. The cold pit stays for some days.
//
// Everything on the way happens along Party::trail, one line from the gate through the camp and over the face. The people one sees
// (sim/crowd.h) follow the same line, so a body that is behind its agent climbs the face too, instead of walking up it.
//
// Everything runs on the main thread. While somebody is out, Agent::fetching keeps their daily round waiting.
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "sim/family.h"
#include "world/world.h"

class Sim;
struct Agent;

// First guesses, all of them. Metres, minutes and days.
struct ExpeditionRules {
  size_t most = 3;                     // in a party
  float furthest = 9500;               // on foot from the gate
  int rest = 2;                        // days at home between two of them
  float climb = 1.3f;                  // metres along the rock in a minute: up, and down on the rope
  float finds = 2.4f;                  // as against a usual day, for the hours that are left after the walk and the camp: few have looked in such places
  int tent = 25, pit = 20, wood = 25, pack = 15;  // minutes of work for one
  float forage = 90;                   // minutes to gather enough for one person and a day
  int cold = 5;                        // days after which a pit is grown over
};

class Expeditions {
 public:
  enum Deed : uint8_t { Walks = 0, Waits, Pitches, Digs, Gathers, Lights, Cooks, Sits, Eats, Sleeps, Climbs, Searches, Packs, Forages };
  struct Member {
    int agent = -1;
    PersonId was = kNoPerson;
    uint8_t deed = Walks;
    bool climber = false;              // has hooks
    bool here = false;                 // at the gate, or where the party is going
    int32_t next = 0;                  // when they do something else
  };
  struct Party {
    enum Stage : uint8_t { Meeting = 0, Going, Setting, Outing, Evening, Night, Morning, Packing, Returning };
    int town = 0, site = 0;
    std::vector<Member> who;           // the first leads, and climbs first
    uint8_t stage = Meeting;
    int32_t began = 0, since = 0;      // the expedition, and this stage of it
    int homeOn = 0;                    // the day on which they pack up
    std::vector<Vec2> trail;           // from the gate to ClimbSite::beyond
    size_t camp = 0, near = 0;         // points of it: the fire, and the end of the face they come to first. The next one is the other end
    int tents = 0;
    float pitched = 0, dug = 0, wood = 0;  // done, 0 .. 1 (pitched: .. tents)
    bool lit = false, pot = false;
    float greens = 0;                  // food units: gathered wild, for the pot
    bool roped = false;                // the rope hangs in the face
    int32_t back = 0;                  // when they turn round
    bool turned = false;
  };
  struct Pit { Vec2 at; int day = 0; };  // of a camp that has gone
  struct Tally { int parties = 0, people = 0, nights = 0, climbs = 0, home = 0, lost = 0; double metres = 0, finds = 0, greens = 0, eaten = 0; };  // greens and eaten: food units gathered, and those out of the pot

  void found(Sim& sim);
  void minute(Sim& sim);
  void night(Sim& sim);                // after Sim::planWork: tomorrow is another day in the wilds for those who are out

  const Party* of(const Agent& a) const;
  const Member* memberOf(const Agent& a) const;
  bool out(const Agent& a) const { return memberOf(a) != nullptr; }
  const Party* onTheTrail(const Agent& a) const;  // their party, once it has left the gate: from there on they move along the trail
  // The way for somebody of this party from one place to another; false when `from` is not near the trail.
  // face: the point of `way` that is reached over the rock face, or -1.
  static bool route(const World& w, const Party& p, Vec2 from, Vec2 to, std::vector<Vec2>& way, int& face);
  // Whether a place on the way of this party is in the face. up: the direction in which it rises.
  static bool inFace(const Party& p, const World& w, Vec2 at, Vec2* up = nullptr);
  float climbPace(const World& w, const Party& p) const;  // metres on the map in a minute, in the face
  static float facing(const World& w, const Party& p);   // the yaw of somebody who looks at the rock
  static Vec2 tentAt(const World& w, const Party& p, int k);        // its middle; it opens to the fire
  static int bedIn(const Party& p, size_t member);                  // the tent they sleep in, -1 under the open sky
  static Vec2 placeAt(const World& w, const Party& p, size_t member, uint8_t deed, float* yaw = nullptr);  // where they stand or lie in the camp, and where they look (asleep: where their feet are)
  bool inPlace(const Agent& a) const;        // does something in the camp, and looks that way (Agent::yaw)
  bool sociable(const Agent& a) const;       // sits by the fire
  std::string text(const Sim& sim, const Agent& a) const;  // "climbing a rock face"; empty unless they are out
  static bool equipped(const Sim& sim, const std::vector<const Agent*>& who);  // for a night out

  ExpeditionRules rules;
  std::vector<Party> parties;
  std::vector<Pit> pits;
  Tally tally;

 private:
  void muster(Sim& sim);
  bool start(Sim& sim, int town, const std::vector<Agent*>& who);
  void step(Sim& sim, Party& p, bool& over);
  void outing(Sim& sim, Party& p);
  static float potFull(const Sim& sim, const Party& p);  // food units for two meals, 0 when nothing to eat grows now or there is no pot
  void search(Sim& sim, Agent& a, int site, float share);  // site: what there is to find lies there (sim/hoards.h)
  void walkTo(Sim& sim, Party& p, size_t member, Vec2 to);
  void enter(Sim& sim, Party& p, uint8_t stage);
  const std::vector<Vec2>* trailTo(Sim& sim, int town, int site);
  std::map<std::pair<int, int>, std::vector<Vec2>> trails_;  // town and site: found once, and empty if there is none
  std::unordered_map<PersonId, int> restUntil_;
  int32_t last_ = -1;
};
