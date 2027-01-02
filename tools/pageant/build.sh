#!/bin/bash
# build.sh SRC OUT [plain|fast|gen|use]   fast: -O3, this CPU, link-time; gen/use: the same, guided by a recorded run
cd "$(dirname "$0")"; export PATH="$(dirname "$(which g++)"):$PATH"
F=""; IPO=OFF
case "$3" in
  fast) F="-O3 -march=native -Wa,-muse-unaligned-vector-move -ffp-contract=off"; IPO=ON;;
  gen)  F="-O3 -march=native -Wa,-muse-unaligned-vector-move -ffp-contract=off -fprofile-generate -fprofile-update=atomic"; IPO=ON;;
  use)  F="-O3 -march=native -Wa,-muse-unaligned-vector-move -ffp-contract=off -fprofile-use -fprofile-partial-training -Wno-missing-profile"; IPO=ON;;
esac
cmake -S $1 -B $2 -G Ninja -DCMAKE_BUILD_TYPE=Release -DTEST_GOALS_BUILD_GAME=OFF -DTEST_GOALS_BUILD_TESTS=${TESTS:-OFF} -DCMAKE_INTERPROCEDURAL_OPTIMIZATION=$IPO "-DCMAKE_CXX_FLAGS=$F" >/dev/null &&
cmake --build $2 -j 16 --target ${TARGET:-pageant} 2>&1 | grep -E "error|FAILED|Linking CXX exec"
