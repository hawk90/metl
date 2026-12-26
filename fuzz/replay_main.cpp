// A deterministic driver for the fuzz harnesses, so they run as ordinary tests.
//
// Nothing about a harness needs libFuzzer. `LLVMFuzzerTestOneInput` takes bytes
// and returns; libFuzzer's contribution is *choosing* the bytes. Choosing them
// from a fixed seed instead gives up the coverage guidance and keeps the
// oracles, which is the half that finds wrong answers.
//
// This is NOT a replacement for fuzzing. Coverage-guided mutation reaches states
// a PRNG will not, and the corpus ClusterFuzzLite has accumulated is worth more
// than any seed. What this adds is that the oracles now run wherever ctest runs
// -- Linux, macOS and Windows, gcc, clang and MSVC, under the sanitizers, under
// LTO, through the amalgamation -- and that a mutation whose only killer is a
// harness can be caught by tools/host/check_mutants.py without libFuzzer on the
// machine.
//
// THE LIMIT: the cross targets are not covered. tools/target/run_qemu_tests.py discovers
// `tests/**/*_test.cpp`, and these targets are not in tests/, so no oracle runs
// on Cortex-M. That is the interesting half -- 32-bit size_type and a different
// ABI are where a container's index arithmetic would differ from the host. The
// obstacle is not the driver: the oracles are std::map, which allocates, and this
// file uses <random> and std::vector, so a freestanding build is real work rather
// than a glob change.
//
// Determinism is the point, so nothing here may consult the clock, the
// environment, or an unseeded generator: the same binary must fail on the same
// input every time, or a red run is not reproducible.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

namespace {

constexpr std::uint64_t kSeed = 0x9E3779B97F4A7C15ULL;

// Overridable at build time so ctest can run a cheaper sweep than a manual one.
#ifndef METL_REPLAY_ROUNDS
#define METL_REPLAY_ROUNDS 4000
#endif
constexpr std::size_t kDefaultRounds = METL_REPLAY_ROUNDS;

// Long enough to reach the states that need a run of operations, such as a
// full container that is drained and filled again.
constexpr std::size_t kMaxInput = 8192;

}  // namespace

int main(int argc, char** argv) {
  std::size_t rounds = kDefaultRounds;
  if (argc > 1) {
    rounds = static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 10));
    if (rounds == 0) {
      std::fprintf(stderr, "usage: %s [rounds]\n", argv[0]);
      return 2;
    }
  }

  std::mt19937_64 rng(kSeed);
  std::vector<std::uint8_t> input;
  input.reserve(kMaxInput);

  for (std::size_t round = 0; round < rounds; ++round) {
    const std::size_t size = 1 + static_cast<std::size_t>(rng() % kMaxInput);
    input.resize(size);
    for (std::size_t i = 0; i < size; ++i) {
      input[i] = static_cast<std::uint8_t>(rng());
    }
    // A harness reports a violation by trapping, so reaching the next line at
    // all is the pass condition. The return value is unused by libFuzzer too.
    (void)LLVMFuzzerTestOneInput(input.data(), input.size());
  }

  std::printf("replayed %zu deterministic inputs, no trap\n", rounds);
  return 0;
}
