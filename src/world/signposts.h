#pragma once
// Signposts where the roads leave a town or village and where they fork, with an arm for each place one comes to that way,
// and the notice boards on building sites (what they say is in Planning::board).
#include <string>

#include "world/world.h"

namespace signposts {

// Fills World::signposts. Needs the finished land, roads and buildings. The same island always gets the same posts.
void plant(World& w);

// "3 miles", "half a mile"; empty when it is hardly worth counting.
std::string distanceText(float metres);

// Where the board of a building site stands: by the street, to one side of the way in.
// It keeps clear of the street lanterns.
Vec2 boardOf(const World& w, const Building& site);

}  // namespace signposts
