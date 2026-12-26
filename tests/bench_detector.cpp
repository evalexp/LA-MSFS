// Micro-benchmark for the per-frame hot path. Build in Release and run manually.
#include <chrono>
#include <cstdio>

#include "la/detector.h"

using namespace la;

namespace {

double runApproach(Detector& det, long frames) {
  Frame f;
  f.timeSec = 0.0;
  f.onGround = false;
  f.aglFt = 600.0;
  f.vsFpm = 500.0;
  f.iasKt = 140.0;
  f.gsKt = 140.0;

  double t = 0.0;
  constexpr double dt = 1.0 / 60.0;
  for (int i = 0; i < 200; ++i) {
    t += dt;
    f.timeSec = t;
    (void)det.step(f);
  }
  f.aglFt = 300.0;
  f.vsFpm = 700.0;
  t += dt;
  f.timeSec = t;
  (void)det.step(f);

  const auto start = std::chrono::steady_clock::now();
  for (long i = 0; i < frames; ++i) {
    t += dt;
    f.timeSec = t;
    // Keep the same approach state without contacting the ground.
    (void)det.step(f);
  }
  const auto end = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::nano>(end - start).count() / static_cast<double>(frames);
}

double runGrounded(Detector& det, long frames) {
  Frame f;
  f.timeSec = 0.0;
  f.onGround = true;
  f.aglFt = 0.0;
  f.vsFpm = 0.0;
  f.iasKt = 0.0;
  f.gsKt = 0.0;

  double t = 0.0;
  constexpr double dt = 1.0 / 60.0;
  const auto start = std::chrono::steady_clock::now();
  for (long i = 0; i < frames; ++i) {
    t += dt;
    f.timeSec = t;
    (void)det.step(f);
  }
  const auto end = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::nano>(end - start).count() / static_cast<double>(frames);
}

}  // namespace

int main() {
  constexpr long kFrames = 5000000;
  Detector approach;
  Detector grounded;
  const double approachNs = runApproach(approach, kFrames);
  const double groundedNs = runGrounded(grounded, kFrames);
  std::printf("Detector::step grounded: %.2f ns/frame\n", groundedNs);
  std::printf("Detector::step approach: %.2f ns/frame\n", approachNs);
  // At 60 fps there are 5.18 million frames per day. 10 us/frame would be 52 s/day.
  std::printf("Approach overhead per 24h at 60 fps: %.3f s\n", approachNs * 60.0 * 60.0 * 24.0 * 60.0 / 1e9);
  return 0;
}
