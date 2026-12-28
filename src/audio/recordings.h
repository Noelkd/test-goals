#pragma once
// Writes what the game sounds like to files, without a sound card: every sound by itself and short scenes on the island.
#include <string>

class Sim;

namespace audio {

// Moves the player and the clock of the simulation about. False if a file cannot be written.
bool writeRecordings(Sim& sim, const std::string& dir);

}  // namespace audio
