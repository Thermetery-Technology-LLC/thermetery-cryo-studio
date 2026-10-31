#include <cmath>
#include <cstdio>
#include <limits>
#include "ui/platelab/ruler_model.hpp"

namespace {
int failures = 0;
void check(bool ok, const char* message) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message); ++failures; }
}
bool near(double a, double b) { return std::abs(a - b) < 1e-12; }
}

int main() {
  using namespace cryostudio::ui;
  PlateRulerState state;
  state.enabled = true;
  placeRulerPoint(state, {0.0012, 0, 0});
  placeRulerPoint(state, {0.0042, 0.004, 0});
  check(state.points == 2 && near(rulerLength(state), 0.005), "3-4-5 measurement is in world metres");
  placeRulerPoint(state, {1, 2, 3});
  check(near(state.first[0], 0.0012) && near(rulerLength(state), 0.005), "complete ruler retains precise endpoints");
  const auto originalFirst = state.first;
  const auto originalSecond = state.second;
  beginRulerDrag(state, RulerHandle::Segment, {0.0027, 0.002, 0}, {0, 0, 1});
  moveRulerDrag(state, {0.0127, 0.022, 1}, {0, 0, -1}, RulerPoint{100, 200, 300});
  check(near(state.first[0], 0.0112) && near(state.first[1], 0.02) && near(rulerLength(state), 0.005),
        "segment drag retains grab offset and distance, ignoring surface snapping");
  endRulerDrag(state, true);
  check(state.first == originalFirst && state.second == originalSecond, "Escape restores both endpoints");
  beginRulerDrag(state, RulerHandle::Second, state.second, {0, 0, 1});
  moveRulerDrag(state, {0, 0, 1}, {0, 0, -1}, RulerPoint{0.0012, 0, 0.00731});
  check(near(rulerLength(state), 0.00731), "endpoint follows exact 3D surface point without grid rounding");
  endRulerDrag(state);
  beginRulerDrag(state, RulerHandle::First, state.first, {0, 0, 1});
  moveRulerDrag(state, {0.0022, 0.002, 1}, {0, 0, -1}, std::nullopt);
  check(near(state.first[0], 0.0022) && near(state.first[1], 0.002), "endpoint can drag on original plane off surface");
  const auto beforeParallel = state.first;
  moveRulerDrag(state, {0, 0, 1}, {1, 0, 0}, std::nullopt);
  check(state.first == beforeParallel, "parallel ray never corrupts measurement");
  check(!rulerPlaneHit({0, 0, 1}, {0, 0, 1}, {0, 0, 0}, {0, 0, 1}), "behind-camera plane is refused");
  clearRuler(state);
  check(state.enabled && state.points == 0 && state.drag == RulerHandle::None, "clear keeps measurement tool armed");
  placeRulerPoint(state, {std::numeric_limits<double>::quiet_NaN(), 0, 0});
  check(state.points == 0, "non-finite picks are ignored");
  return failures == 0 ? 0 : 1;
}
