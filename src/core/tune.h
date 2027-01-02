#pragma once
// Switches of the year pageant, read once from the environment: PAGEANT_TUNE=spin,sticky,memo,...
// All off is the plain program.
#include <cstdlib>
#include <cstring>

namespace tune {
inline bool on(const char* name) {
  const char* all = std::getenv("PAGEANT_TUNE");
  const size_t n = std::strlen(name);
  for (const char* p = all; p && *p;) {
    const char* e = std::strchr(p, ',');
    const size_t len = e ? (size_t)(e - p) : std::strlen(p);
    if (len == n && !std::strncmp(p, name, n)) return true;
    p = e ? e + 1 : nullptr;
  }
  return false;
}
inline int number(const char* name, int otherwise) {
  const char* v = std::getenv(name);
  return v ? std::atoi(v) : otherwise;
}
// exact: the island goes the same way
inline const bool spin = on("spin");      // threads wait for the next job awake, for a little while
inline const bool sticky = on("sticky");  // and begin with the villagers they had the minute before
inline const bool memo = on("memo");      // a villager who notices nothing new decides as before
// not exact
inline const bool sparse = on("sparse");  // street chats and gathering round performers every other minute
inline const bool drowsy = on("drowsy");  // those asleep at home are looked after every fourth minute
}  // namespace tune
