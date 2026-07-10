// ============================================================================================
// writeback_test.cpp (labels cpu;app) — transliteration of src/ui/workshop/tubes/
// writeback.test.ts (248 lines), lane R2, PLUS the pinned M11 exactness additions:
//   - EXACT == assertions that the denormalized scalars reproduce the same fold as the
//     per-segment sums (what makes the loader's 0.1% aggregate check trivially pass);
//   - the derived spec run through the REAL cleanLineSegments (design_file.cpp) asserting
//     the segments SURVIVE;
//   - the seg8 structural cross-check: an 8-segment zigzag route → deriveLineSpec →
//     cleanLineSegments keeps all 8, per-segment bendCount 1 except the final 0.
// The web timer cases are driven through the INJECTED CLOCK (writeback.hpp semantics):
// vi.advanceTimersByTime(t) ⇒ tick(now + t).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/vec_math.hpp"
#include "cryo/types.hpp"
#include "design_file.hpp"  // the REAL cleanLineSegments (libs/core/src include path)
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::LineSegment;
using cryo::LineSpec;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kPi = 3.141592653589793;
constexpr double kR = 0.05;    // minBendRadius, m
constexpr double kLead = 0.1;  // leadOut, m

PortPose pose(const Vec3& position, const Vec3& direction) {
  PortPose pp;
  pp.position = position;
  pp.direction = direction;
  return pp;
}

/// The §3.5 known two-elbow route: two 90° bends in different planes.
RouteInput twoElbowRoute() {
  RouteInput in;
  in.start = pose(Vec3(0, 0, 0), Vec3(1, 0, 0));
  in.end = pose(Vec3(0.5, 0.5, 0.5), Vec3(0, 0, -1));
  in.waypoints = {Vec3(0.5, 0, 0), Vec3(0.5, 0.5, 0)};
  in.minBendRadius = kR;
  in.leadOut = kLead;
  return in;
}

RouteInput straightRoute() {
  RouteInput in;
  in.start = pose(Vec3(0, 0, 0), Vec3(1, 0, 0));
  in.end = pose(Vec3(1, 0, 0), Vec3(-1, 0, 0));
  in.waypoints = {};
  in.minBendRadius = kR;
  in.leadOut = kLead;
  return in;
}

/// Seven 90° corners in the XZ plane + the trailing straight ⇒ exactly 8 legs/segments.
RouteInput seg8ZigzagRoute() {
  RouteInput in;
  in.start = pose(Vec3(0, 0, 0), Vec3(1, 0, 0));
  in.end = pose(Vec3(2.0, 0, 2.0), Vec3(0, 0, -1));
  in.waypoints = {Vec3(0.5, 0, 0),   Vec3(0.5, 0, 0.5), Vec3(1.0, 0, 0.5), Vec3(1.0, 0, 1.0),
                  Vec3(1.5, 0, 1.0), Vec3(1.5, 0, 1.5), Vec3(2.0, 0, 1.5)};
  in.minBendRadius = kR;
  in.leadOut = kLead;
  return in;
}

// vitest toBeCloseTo(expected, precision): |received-expected| < 0.5 * 10^-precision.
bool closeTo(double a, double b, int precision) {
  return std::abs(a - b) < 0.5 * std::pow(10.0, -precision);
}

/// Recorded setEdgeLine calls (the vi.fn() mock).
struct Call {
  std::string edgeId;
  std::optional<LineSpec> line;
};

/// The derived spec's segments as the JSON the design file would carry (edge.data.line).
nlohmann::json segmentsJson(const LineSpec& line) {
  nlohmann::json raw = nlohmann::json::array();
  for (const LineSegment& s : *line.segments) {
    nlohmann::json seg{{"length", s.length},
                       {"innerDiameter", s.innerDiameter},
                       {"bendCount", s.bendCount}};
    if (s.totalBendAngle.has_value()) seg["totalBendAngle"] = *s.totalBendAngle;
    if (s.heatGain.has_value()) seg["heatGain"] = *s.heatGain;
    raw.push_back(seg);
  }
  return raw;
}

}  // namespace

int main() {
  const TubeGauge* const gaugePtr = gaugeById("3/8");
  check(gaugePtr != nullptr, "gaugeById(\"3/8\") resolves");
  const TubeGauge& kGauge = *gaugePtr;
  const double kExpectedLength = 1.5 - 4 * kR + 2 * (kPi / 2) * kR;

  // ---- deriveLineSpec — two-elbow route ---------------------------------------------------

  const RouteGeometry geom = buildRoute(twoElbowRoute());
  const LineSpec line = deriveLineSpec(geom, kGauge);

  {
    // 'the route itself is the two-elbow hand case'
    check(geom.bendCount == 2, "two-elbow: bendCount == 2");
    check(closeTo(geom.totalBendAngle, kPi, 12), "two-elbow: totalBendAngle ~ pi");
    check(geom.violations.empty(), "two-elbow: no violations");
    check(closeTo(geom.developedLength, kExpectedLength, 12),
          "two-elbow: developedLength ~ expected");
  }

  {
    // 'length = developed centerline length'
    check(closeTo(line.length, kExpectedLength, 12), "deriveLineSpec: length = developed");
  }

  {
    // 'innerDiameter = od − 2·wall'
    check(closeTo(line.innerDiameter, kGauge.od - 2 * kGauge.wall, 15),
          "deriveLineSpec: innerDiameter ~ od - 2*wall");
    check(line.innerDiameter == innerDiameter(kGauge),
          "deriveLineSpec: innerDiameter == innerDiameter(gauge)");
  }

  {
    // 'bendCount and totalBendAngle come from the router'
    check(line.bendCount == 2, "deriveLineSpec: bendCount == 2");
    check(line.totalBendAngle.has_value() && closeTo(*line.totalBendAngle, kPi, 12),
          "deriveLineSpec: totalBendAngle ~ pi");
  }

  // ---- route legs → LineSpec.segments (M11.1) ---------------------------------------------

  {
    // 'legs decompose the two-elbow route: two bend legs + the trailing straight'
    check(geom.legs.size() == 3, "legs: 3 legs");
    check(closeTo(geom.legs[0].bendAngle, kPi / 2, 12), "legs[0].bendAngle ~ pi/2");
    check(closeTo(geom.legs[1].bendAngle, kPi / 2, 12), "legs[1].bendAngle ~ pi/2");
    check(geom.legs[2].bendAngle == 0, "legs[2].bendAngle == 0");
    check(geom.legs[2].bendRadius == 0, "legs[2].bendRadius == 0");
  }

  {
    // 'Σ leg.bendAngle reproduces totalBendAngle in exact floats'
    double sum = 0;
    for (const RouteLeg& leg : geom.legs) sum += leg.bendAngle;
    check(sum == geom.totalBendAngle, "legs: sum(bendAngle) == totalBendAngle (exact)");
  }

  {
    // 'Σ leg developed lengths matches developedLength to re-association precision'
    double sum = 0;
    for (const RouteLeg& leg : geom.legs) {
      sum += leg.straightLength + leg.bendRadius * leg.bendAngle;
    }
    check(closeTo(sum, geom.developedLength, 12), "legs: sum(developed) ~ developedLength");
  }

  {
    // 'segments: one per leg; scalars derived FROM the segments in exact floats'
    check(line.segments.has_value(), "segments present");
    const std::vector<LineSegment>& segs = *line.segments;
    check(segs.size() == 3, "segments: 3 segments");
    check(segs[0].bendCount == 1 && segs[1].bendCount == 1 && segs[2].bendCount == 0,
          "segments: bendCounts [1, 1, 0]");
    double len = 0;
    double bends = 0;
    double angle = 0;
    for (const LineSegment& s : segs) {
      len += s.length;
      bends += s.bendCount;
      angle += s.totalBendAngle.value_or(0.0);
    }
    // Exact identities — this is what makes the loader's 0.1% aggregate check trivially
    // pass for every router-authored spec (M11).
    check(len == line.length, "M11: sum(seg.length) == spec.length (EXACT ==)");
    check(bends == line.bendCount, "M11: sum(seg.bendCount) == spec.bendCount (EXACT ==)");
    check(line.totalBendAngle.has_value() && angle == *line.totalBendAngle,
          "M11: sum(seg.totalBendAngle) == spec.totalBendAngle (EXACT ==)");
    for (const LineSegment& s : segs) {
      check(s.innerDiameter == innerDiameter(kGauge), "segments: innerDiameter == gauge id");
    }
  }

  {
    // 'a straight route derives a single zero-bend segment'
    const LineSpec l = deriveLineSpec(buildRoute(straightRoute()), kGauge);
    check(l.segments.has_value() && l.segments->size() == 1,
          "straight route: single segment");
    if (l.segments.has_value() && !l.segments->empty()) {
      check((*l.segments)[0].bendCount == 0, "straight route: segment bendCount == 0");
      check((*l.segments)[0].length == l.length, "straight route: segment length == length");
    }
  }

  {
    // 're-derivation is stable and lineSpecEquals is segment-sensitive'
    const LineSpec again = deriveLineSpec(buildRoute(twoElbowRoute()), kGauge);
    check(lineSpecEquals(line, again), "lineSpecEquals: re-derivation stable (anti-loop)");

    // Same totals, segments absent → unequal (one migration write, then stable).
    LineSpec scalarsOnly = line;
    scalarsOnly.segments = std::nullopt;
    check(!lineSpecEquals(line, scalarsOnly), "lineSpecEquals: segments absent -> unequal");

    // Same totals, different segmentation → unequal.
    LineSpec merged = line;
    LineSegment one;
    one.length = line.length;
    one.innerDiameter = line.innerDiameter;
    one.bendCount = line.bendCount;
    one.totalBendAngle = line.totalBendAngle;
    merged.segments = std::vector<LineSegment>{one};
    check(!lineSpecEquals(line, merged), "lineSpecEquals: different segmentation -> unequal");
  }

  // ---- M11: the derived spec survives the REAL loader sanitizer ---------------------------

  {
    const std::optional<std::vector<LineSegment>> cleaned =
        cryo::cleanLineSegments(segmentsJson(line), line);
    check(cleaned.has_value(), "M11: cleanLineSegments keeps the router-authored segments");
    if (cleaned.has_value()) {
      check(cleaned->size() == line.segments->size(),
            "M11: cleanLineSegments preserves the segment count");
      for (std::size_t i = 0; i < cleaned->size(); i++) {
        const LineSegment& got = (*cleaned)[i];
        const LineSegment& want = (*line.segments)[i];
        check(got.length == want.length && got.innerDiameter == want.innerDiameter &&
                  got.bendCount == want.bendCount && got.totalBendAngle == want.totalBendAngle,
              "M11: cleanLineSegments round-trips segment " + std::to_string(i) + " exactly");
      }
    }
  }

  {
    // seg8 structural cross-check: 8-segment zigzag → all 8 survive, bendCount 1 except the
    // final 0.
    const RouteGeometry zig = buildRoute(seg8ZigzagRoute());
    check(zig.violations.empty(), "seg8: zigzag builds without violations");
    check(zig.bendCount == 7, "seg8: 7 bends");
    const LineSpec spec = deriveLineSpec(zig, kGauge);
    check(spec.segments.has_value() && spec.segments->size() == 8, "seg8: 8 segments derived");
    if (spec.segments.has_value() && spec.segments->size() == 8) {
      for (std::size_t i = 0; i < 7; i++) {
        check((*spec.segments)[i].bendCount == 1,
              "seg8: segment " + std::to_string(i) + " bendCount == 1");
      }
      check((*spec.segments)[7].bendCount == 0, "seg8: final segment bendCount == 0");
    }
    const std::optional<std::vector<LineSegment>> cleaned =
        cryo::cleanLineSegments(segmentsJson(spec), spec);
    check(cleaned.has_value() && cleaned->size() == 8,
          "seg8: cleanLineSegments keeps all 8 segments");
  }

  // ---- createRouteWriteback — setEdgeLine receives the derived numbers --------------------

  {
    // 'flush pushes the exact LineSpec for the two-elbow route'
    std::vector<Call> calls;
    auto wb = createRouteWriteback(
        [&](const std::string& edgeId, const std::optional<LineSpec>& l) {
          calls.push_back({edgeId, l});
        });
    wb->schedule("edge-A", buildRoute(twoElbowRoute()), kGauge, 0);
    check(calls.empty(), "writeback: debounced — nothing before flush");
    wb->flush("edge-A");
    check(calls.size() == 1, "writeback: flush fires exactly once");
    if (calls.size() == 1) {
      check(calls[0].edgeId == "edge-A", "writeback: edge id delivered");
      check(calls[0].line.has_value(), "writeback: line delivered");
      if (calls[0].line.has_value()) {
        check(closeTo(calls[0].line->length, kExpectedLength, 12), "writeback: length");
        check(closeTo(calls[0].line->innerDiameter, kGauge.od - 2 * kGauge.wall, 15),
              "writeback: innerDiameter");
        check(calls[0].line->bendCount == 2, "writeback: bendCount");
        check(calls[0].line->totalBendAngle.has_value() &&
                  closeTo(*calls[0].line->totalBendAngle, kPi, 12),
              "writeback: totalBendAngle");
      }
    }
  }

  {
    // 'debounces: only the latest scheduled geometry per edge is written'
    std::vector<Call> calls;
    auto wb = createRouteWriteback(
        [&](const std::string& edgeId, const std::optional<LineSpec>& l) {
          calls.push_back({edgeId, l});
        });
    wb->schedule("edge-A", buildRoute(straightRoute()), kGauge, 0);
    wb->schedule("edge-A", buildRoute(twoElbowRoute()), kGauge, 0);
    wb->flush("edge-A");
    check(calls.size() == 1, "writeback: debounce collapses to one write");
    check(calls.size() == 1 && calls[0].line.has_value() && calls[0].line->bendCount == 2,
          "writeback: the latest geometry wins");
  }

  {
    // 'cancel drops a pending write; dispose clears all'
    std::vector<Call> calls;
    auto wb = createRouteWriteback(
        [&](const std::string& edgeId, const std::optional<LineSpec>& l) {
          calls.push_back({edgeId, l});
        });
    const RouteGeometry g = buildRoute(twoElbowRoute());
    wb->schedule("edge-A", g, kGauge, 0);
    wb->cancel("edge-A");
    wb->flush("edge-A");
    check(calls.empty(), "writeback: cancel drops the pending write");

    wb->schedule("edge-B", g, kGauge, 0);
    wb->dispose();
    wb->flushAll();
    check(calls.empty(), "writeback: dispose clears all pending writes");
  }

  {
    // 'flush-then-dispose (the unmount path) delivers every pending write exactly once'
    std::vector<Call> calls;
    auto wb = createRouteWriteback(
        [&](const std::string& edgeId, const std::optional<LineSpec>& l) {
          calls.push_back({edgeId, l});
        });
    const RouteGeometry g = buildRoute(twoElbowRoute());
    wb->schedule("edge-A", g, kGauge, 0);
    wb->schedule("edge-B", g, kGauge, 0);
    wb->flushAll();
    wb->dispose();
    check(calls.size() == 2, "writeback: unmount flush delivers both writes");
    if (calls.size() == 2) {
      std::vector<std::string> ids = {calls[0].edgeId, calls[1].edgeId};
      std::sort(ids.begin(), ids.end());
      check(ids[0] == "edge-A" && ids[1] == "edge-B", "writeback: both edges written");
    }
    wb->flushAll();
    check(calls.size() == 2, "writeback: nothing left behind after flush + dispose");
  }

  {
    // 'fires through the real timer after the debounce window' — injected clock: the web
    // advanceTimersByTime(299) + (1) becomes tick(299) + tick(300).
    std::vector<Call> calls;
    auto wb = createRouteWriteback(
        [&](const std::string& edgeId, const std::optional<LineSpec>& l) {
          calls.push_back({edgeId, l});
        });
    wb->schedule("edge-A", buildRoute(twoElbowRoute()), kGauge, 0);
    wb->tick(kWritebackDebounceMs - 1);
    check(calls.empty(), "writeback: nothing 1 ms before the deadline");
    wb->tick(kWritebackDebounceMs);
    check(calls.size() == 1, "writeback: fires at the deadline");
    check(calls.size() == 1 && calls[0].line.has_value() && calls[0].line->bendCount == 2,
          "writeback: timer write carries the derived spec");
  }

  {
    // Native clock-semantics pin (writeback.hpp): a re-schedule RESETS the debounce window
    // (web clearTimeout + new setTimeout).
    std::vector<Call> calls;
    auto wb = createRouteWriteback(
        [&](const std::string& edgeId, const std::optional<LineSpec>& l) {
          calls.push_back({edgeId, l});
        });
    wb->schedule("edge-A", buildRoute(straightRoute()), kGauge, 0);
    wb->schedule("edge-A", buildRoute(twoElbowRoute()), kGauge, 200);
    wb->tick(300);  // original deadline passed, but the window was reset to 200 + 300
    check(calls.empty(), "writeback: re-schedule resets the debounce window");
    wb->tick(500);
    check(calls.size() == 1, "writeback: fires at the reset deadline");
    check(calls.size() == 1 && calls[0].line.has_value() && calls[0].line->bendCount == 2,
          "writeback: the re-scheduled geometry is the one written");
  }

  return exitCode();
}
