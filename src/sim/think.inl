// One villager's thinking for one minute: goals from needs, then percept rules, rules and program.
// Written once, in the C that C++ and OpenCL share, so that the CPU and the graphics card cannot drift apart:
// sim/minds.cpp compiles it, and gpu/thinker.cpp hands the same text to the driver. Hence no preprocessor lines in
// here, only comparisons on floats (no arithmetic, which cards may round differently), and nothing longer than the
// 16 kB that MSVC allows for a string.
// Includer defines THINK_CORE, GLOBAL (address space), MAX_WORDS and MAX_NUMS.
THINK_CORE(
  // What the tables below are called in sim/minds.h: ThinkTables.
  bool thinkCompare(uint how, float a, float b) {
    switch (how) {
      case 0: return a < b;
      case 1: return a <= b;
      case 2: return a > b;
      case 3: return a >= b;
      case 4: return fabs(a - b) < 1e-4f;
      default: return fabs(a - b) >= 1e-4f;
    }
  }

  // sets: beliefs, goals, knowledge, percepts, each `words` long
  bool thinkHolds(GLOBAL const uint* steps, uint at, const uint* sets, const float* nums, uint words) {
    while (at < 0xFFFEu) {
      GLOBAL const uint* s = steps + 4 * at;
      const uint test = s[0] & 7;
      bool yes;
      if (test == 4) {
        const float a = (s[0] & 64) ? asFloat(s[2]) : nums[(s[0] >> 8) & 255];
        const float b = (s[0] & 128) ? asFloat(s[3]) : nums[(s[0] >> 16) & 255];
        yes = thinkCompare((s[0] >> 3) & 7, a, b);
      } else {
        yes = ((sets[test * words + (s[2] >> 5)] >> (s[2] & 31)) & 1) != 0;
      }
      at = yes ? (s[1] & 0xFFFF) : (s[1] >> 16);
    }
    return at == 0xFFFEu;
  }

  void thinkApply(GLOBAL const uint* acts, uint count, uint* sets, uint words, GLOBAL uint* out, uint* told) {
    for (uint i = 0; i < count; ++i) {
      const uint kind = acts[i] >> 16;
      const uint atom = acts[i] & 0xFFFF;
      if (kind == 4) {
        ++*told;
        out[16 * *told] = atom;
      } else {
        const uint w = (kind >> 1) * words + (atom >> 5);
        if ((kind & 1) == 0) sets[w] |= 1u << (atom & 31);
        else sets[w] &= ~(1u << (atom & 31));
      }
    }
  }

  // in: percepts [words], numbers [nums], who. mind: beliefs [words], goals [words], number of actions, actions.
  // Both point at the villager's lane, and the next field is 16 further on.
  void thinkOne(GLOBAL const uint* in, GLOBAL uint* mind, uint words, uint nums, uint needs, uint programs,
                GLOBAL const uint* program, GLOBAL const uint* refs, GLOBAL const uint* rules, GLOBAL const uint* steps,
                GLOBAL const uint* acts, GLOBAL const uint* know, GLOBAL const uint* need, GLOBAL const uint* masks, GLOBAL const uint* needGoal) {
    const uint who = in[16 * (words + nums)];
    if ((who & 0x40000u) == 0) return;
    const uint prog = who & 0xFFFF;
    const bool canEarn = (who & 0x10000u) != 0;
    const bool canRise = (who & 0x20000u) != 0;
    uint sets[4 * MAX_WORDS];
    float num[MAX_NUMS];
    for (uint w = 0; w < words; ++w) {
      sets[w] = mind[16 * w];
      sets[words + w] = mind[16 * (words + w)];
      sets[2 * words + w] = know[prog * words + w];
      sets[3 * words + w] = in[16 * w];
    }
    for (uint k = 0; k < nums; ++k) num[k] = asFloat(in[16 * (words + k)]);

    // Maslow: the lowest level with a need in deficit decides. A goal that is held is let go at `satisfied`, not at `threshold`.
    uint want[MAX_WORDS];
    for (uint w = 0; w < words; ++w) want[w] = 0;
    uint level = 0xFFFF;
    uint found = 0;
    for (uint n = 0; n < needs; ++n) {
      GLOBAL const uint* d = need + 4 * n;
      const uint at = d[0] & 255;
      if (level != 0xFFFF && at != level) break;
      const bool deficit = (d[0] & 256) != 0;
      const uint alt = d[1];
      const float v = num[(d[0] >> 16) & 255];
      bool held = false;
      for (uint w = 0; w < words; ++w) held = held || (sets[words + w] & masks[(n + 1) * words + w]) != 0;
      const float edge = asFloat((held && deficit) ? d[3] : d[2]);
      bool lacking = deficit ? v >= edge : v <= edge;
      if ((d[0] & 512) != 0 && !canEarn) lacking = false;
      if (!lacking && !deficit && alt != 0xFFFF && canRise) lacking = true;
      if (!lacking) continue;
      level = at;
      if ((d[0] & 1024) == 0 || found == 8) continue;
      ++found;
      const uint goal = needGoal[n * programs + prog];
      if (goal != 0xFFFF) want[goal >> 5] |= 1u << (goal & 31);
      if (alt != 0xFFFF && canRise) want[alt >> 5] |= 1u << (alt & 31);
    }
    for (uint w = 0; w < words; ++w) sets[words + w] = (sets[words + w] & ~masks[w]) | (want[w] & masks[w]);

    GLOBAL uint* out = mind + 16 * 2 * words;
    uint told = 0;
    GLOBAL const uint* p = program + 4 * prog;
    for (uint r = p[0]; r < p[2]; ++r) {
      GLOBAL const uint* q = rules + 4 * refs[r];
      if (thinkHolds(steps, q[0], sets, num, words)) thinkApply(acts + q[1], q[3] & 0xFFFF, sets, words, out, &told);
      else if (r >= p[1]) thinkApply(acts + q[2], q[3] >> 16, sets, words, out, &told);
    }
    for (uint r = p[2]; r < p[3]; ++r) {
      GLOBAL const uint* q = rules + 4 * refs[r];
      if (thinkHolds(steps, q[0], sets, num, words)) {
        thinkApply(acts + q[1], q[3] & 0xFFFF, sets, words, out, &told);
        break;
      }
      if ((q[3] >> 16) != 0) {
        thinkApply(acts + q[2], q[3] >> 16, sets, words, out, &told);
        break;
      }
    }
    for (uint w = 0; w < 2 * words; ++w) mind[16 * w] = sets[w];
    out[0] = told;
  }
)
