#pragma once
// What the signs over the doors show: every guild has its own emblem, and an alehouse shows what it is named after.
#include <string>

struct Building;

namespace signs {

constexpr int kGuilds = 43, kPlain = kGuilds;     // emblems by trade, and a bare shield for a trade without one
constexpr int kManners = 12, kCharges = 12;       // "The Golden Boar" is a manner and a charge
constexpr int kFirstTavern = kPlain + 1, kCount = kFirstTavern + kManners * kCharges;

enum Manner { Golden, Black, White, Merry, Crooked, Old, Laughing, Red, Silver, Sleeping, Drunken, Blue };
enum Charge { Lamb, Boar, Hart, Anchor, Plough, Goose, Friar, Bell, Bear, Barrel, Wheatsheaf, Heron };

const char* guild(int sign);                      // the job id of a guild's sign
std::string tavernName(int manner, int charge);
int forGuild(const std::string& jobId);           // kPlain for an unknown trade
int forTavern(const std::string& name);           // -1 when the name is not one of ours
// The sign of a building, -1 when it has none. `jobId` is the id of its trade, empty for none.
int forBuilding(const Building& b, const std::string& jobId);

}  // namespace signs
