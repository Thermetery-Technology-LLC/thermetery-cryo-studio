// ============================================================================================
// cryo/app/tubes/writeback.hpp — 1:1 mirror of src/ui/workshop/tubes/writeback.ts (194
// lines). N8.0 [F] contract; lane R2 implements src/tubes/writeback.cpp.
//
// M11 INVARIANT LOCATION. deriveLineSpec maps RouteGeometry + gauge → the engine LineSpec,
// deriving the denormalized scalars FROM the segments IN THE SAME FOLD ORDER, so the loader's
// 0.1% aggregate-consistency check (cleanLineSegments, design_file.cpp:110-122) is EXACT for
// router-authored specs. Pinned (web :37-73):
//   - legs empty ⇒ lumped scalars only {developedLength, id, bendCount, totalBendAngle},
//     NO segments key;
//   - per leg: segLength = straightLength + bendRadius·bendAngle; hasBend = bendAngle > 0;
//     a zero-bend leg MERGES into the previous segment when prev.bendCount == 0 (defensive);
//     a zero-bend leg with segLength ≤ 0 is SKIPPED;
//   - segment = {length: segLength, innerDiameter: id, bendCount: hasBend ? 1 : 0,
//     totalBendAngle: hasBend ? bendAngle : 0} — note totalBendAngle PRESENT (0) on the
//     trailing zero-bend segment, exactly like the web object literal;
//   - THEN length/bendCount/totalBendAngle are summed over the built segments in order
//     (totalBendAngle += s.totalBendAngle ?? 0) — do not sum from legs.
//
// lineSpecEquals (web :85-94): exact == on length/innerDiameter/bendCount/totalBendAngle +
// lineSegmentsEqual. heatGain is DELIBERATELY IGNORED at the spec level (the router never
// derives it; a manually-authored value must not defeat the anti-loop skip). Native optionals:
// a.totalBendAngle vs b.totalBendAngle compare as optional<double> with exact ==; the router
// always sets it, manual specs may omit it — optional != value is UNEQUAL (web undefined !==
// number).
//
// lineSegmentsEqual (web :101-121): nullopt-vs-vector UNEQUAL BY DESIGN (the first re-derive
// after M11 migrates a pre-segments edge with ONE extra write, then the guard holds — the
// pinned one-shot migration). Element-wise exact == on length/innerDiameter/bendCount/
// totalBendAngle/heatGain (heatGain IS compared per segment).
//
// RouteWriteback — 300 ms debounce with an INJECTED CLOCK (native has no setTimeout; the
// semantics below reproduce the web timer behavior deterministically and are what the ctests
// drive):
//   - schedule(edgeId, geometry, gauge, nowMs): derive the line EAGERLY (at schedule time),
//     store/overwrite the edge's pending entry with deadline = nowMs + debounceMs (a
//     re-schedule RESETS the window — web clearTimeout + new setTimeout);
//   - tick(nowMs): fire (setEdgeLine) every pending entry with deadline ≤ nowMs, in pending-
//     map INSERTION order (deterministic stand-in for timer order), erasing before calling;
//   - flush(edgeId): fire that edge immediately if pending; flush(): fire ALL pending in
//     insertion order;
//   - cancel(edgeId): drop without firing; dispose(): drop ALL without firing.
// The UI shell calls tick once per frame with its monotonic ms clock; ctests pass explicit
// times. WRITEBACK_DEBOUNCE_MS = 300.
// ============================================================================================
#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/types.hpp"  // LineSpec, LineSegment

namespace cryo::app::tubes {

/// The setEdgeLine action shape from AppState (nullopt clears the spec).
using SetEdgeLine = std::function<void(const std::string&, const std::optional<LineSpec>&)>;

/// Debounce window before a pending route write reaches the store, ms.
inline constexpr double kWritebackDebounceMs = 300;

LineSpec deriveLineSpec(const RouteGeometry& geometry, const TubeGauge& gauge);

bool lineSpecEquals(const std::optional<LineSpec>& a, const std::optional<LineSpec>& b);
bool lineSegmentsEqual(const std::optional<std::vector<LineSegment>>& a,
                       const std::optional<std::vector<LineSegment>>& b);

/// A per-edge debounced writer over a store's setEdgeLine action (injected-clock semantics —
/// see header block).
class RouteWriteback {
 public:
  virtual ~RouteWriteback() = default;
  virtual void schedule(const std::string& edgeId, const RouteGeometry& geometry,
                        const TubeGauge& gauge, double nowMs) = 0;
  virtual void tick(double nowMs) = 0;
  virtual void flush(const std::string& edgeId) = 0;
  virtual void flushAll() = 0;
  virtual void cancel(const std::string& edgeId) = 0;
  virtual void dispose() = 0;
};

std::unique_ptr<RouteWriteback> createRouteWriteback(SetEdgeLine setEdgeLine,
                                                     double debounceMs = kWritebackDebounceMs);

}  // namespace cryo::app::tubes
