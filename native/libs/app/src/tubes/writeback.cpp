// ============================================================================================
// tubes/writeback.cpp — 1:1 port of src/ui/workshop/tubes/writeback.ts (194 lines): the M11
// exactness seam (R2). deriveLineSpec maps RouteGeometry + gauge → the engine LineSpec,
// deriving the denormalized scalars FROM the built segments IN THE SAME FOLD ORDER (web
// :37-73) so the loader's 0.1% aggregate-consistency check (cleanLineSegments) is EXACT for
// router-authored specs. lineSpecEquals/lineSegmentsEqual are the anti-loop guard; the
// debounced writer reproduces the web setTimeout behavior on an INJECTED CLOCK (semantics
// pinned in writeback.hpp — the ctests drive explicit times).
//
// DOUBLE precision, statement order verbatim (web line refs below). Strict SI: m, rad.
// ============================================================================================
#include "cryo/app/tubes/writeback.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace cryo::app::tubes {

// web :37-73. One segment per route leg (straight run + trailing fillet); consecutive
// zero-bend legs merge (defensive — only the final leg is zero-bend by construction). A
// geometry with no legs (degenerate route) falls back to the lumped scalars only.
LineSpec deriveLineSpec(const RouteGeometry& geometry, const TubeGauge& gauge) {
  const double id = innerDiameter(gauge);
  if (geometry.legs.empty()) {
    LineSpec out;
    out.length = geometry.developedLength;
    out.innerDiameter = id;
    out.bendCount = geometry.bendCount;
    out.totalBendAngle = geometry.totalBendAngle;
    return out;
  }
  std::vector<LineSegment> segments;
  for (const RouteLeg& leg : geometry.legs) {
    const double segLength = leg.straightLength + leg.bendRadius * leg.bendAngle;
    const bool hasBend = leg.bendAngle > 0;
    if (!hasBend && !segments.empty() && segments.back().bendCount == 0) {
      segments.back().length += segLength;  // merge into the previous zero-bend segment
      continue;
    }
    if (!hasBend && segLength <= 0) continue;  // empty trailing leg
    LineSegment seg;
    seg.length = segLength;
    seg.innerDiameter = id;
    seg.bendCount = hasBend ? 1 : 0;
    // totalBendAngle PRESENT (0) on a zero-bend segment, exactly like the web object literal.
    seg.totalBendAngle = hasBend ? leg.bendAngle : 0.0;
    segments.push_back(seg);
  }
  // The denormalized scalars are summed FROM the built segments in order (web :64-71) — do
  // not sum from legs. This exact fold makes the loader's aggregate check trivially pass.
  double length = 0;
  double bendCount = 0;
  double totalBendAngle = 0;
  for (const LineSegment& s : segments) {
    length += s.length;
    bendCount += s.bendCount;
    totalBendAngle += s.totalBendAngle.value_or(0.0);
  }
  LineSpec out;
  out.length = length;
  out.innerDiameter = id;
  out.bendCount = bendCount;
  out.totalBendAngle = totalBendAngle;
  out.segments = std::move(segments);
  return out;
}

// web :85-94. heatGain is DELIBERATELY IGNORED at the spec level (the router never derives
// it; a manually-authored value must not defeat the anti-loop skip). optional<double>
// exact-== mirrors the web undefined !== number semantics.
bool lineSpecEquals(const std::optional<LineSpec>& a, const std::optional<LineSpec>& b) {
  if (!a.has_value() || !b.has_value()) return a.has_value() == b.has_value();
  return a->length == b->length && a->innerDiameter == b->innerDiameter &&
         a->bendCount == b->bendCount && a->totalBendAngle == b->totalBendAngle &&
         lineSegmentsEqual(a->segments, b->segments);
}

// web :101-121. nullopt-vs-vector UNEQUAL BY DESIGN: the first re-derive after M11 migrates
// a pre-segments edge with ONE extra write, then the anti-loop guard holds (the pinned
// one-shot migration). Per-segment heatGain IS compared here.
bool lineSegmentsEqual(const std::optional<std::vector<LineSegment>>& a,
                       const std::optional<std::vector<LineSegment>>& b) {
  if (!a.has_value() || !b.has_value()) return a.has_value() == b.has_value();
  if (a->size() != b->size()) return false;
  for (std::size_t i = 0; i < a->size(); i++) {
    const LineSegment& x = (*a)[i];
    const LineSegment& y = (*b)[i];
    if (x.length != y.length || x.innerDiameter != y.innerDiameter ||
        x.bendCount != y.bendCount || x.totalBendAngle != y.totalBendAngle ||
        x.heatGain != y.heatGain) {
      return false;
    }
  }
  return true;
}

namespace {

// web :145-194 on the injected clock (writeback.hpp header block): the pending list is the
// web Map — overwrite keeps a key's insertion position, append is a new key.
class RouteWritebackImpl final : public RouteWriteback {
 public:
  RouteWritebackImpl(SetEdgeLine setEdgeLine, double debounceMs)
      : setEdgeLine_(std::move(setEdgeLine)), debounceMs_(debounceMs) {}

  // web :159-168 — derive EAGERLY (at schedule time); a re-schedule RESETS the window
  // (web clearTimeout + new setTimeout): deadline = nowMs + debounceMs.
  void schedule(const std::string& edgeId, const RouteGeometry& geometry, const TubeGauge& gauge,
                double nowMs) override {
    LineSpec line = deriveLineSpec(geometry, gauge);
    const double deadline = nowMs + debounceMs_;
    for (Pending& p : pending_) {
      if (p.edgeId == edgeId) {  // Map.set on an existing key keeps its position
        p.line = std::move(line);
        p.deadline = deadline;
        return;
      }
    }
    pending_.push_back({edgeId, std::move(line), deadline});
  }

  // Fire every entry with deadline ≤ nowMs in insertion order, erasing before calling (the
  // web write() deletes from the map before setEdgeLine). Due ids are snapshotted first so
  // a reentrant schedule/cancel from the callback sees — and is seen by — a consistent list.
  void tick(double nowMs) override {
    std::vector<std::string> due;
    due.reserve(pending_.size());
    for (const Pending& p : pending_) {
      if (p.deadline <= nowMs) due.push_back(p.edgeId);
    }
    for (const std::string& id : due) {
      for (std::size_t i = 0; i < pending_.size(); i++) {
        if (pending_[i].edgeId == id) {
          if (pending_[i].deadline <= nowMs) write(i);
          break;
        }
      }
    }
  }

  // web :170-176 — fire that edge immediately if pending.
  void flush(const std::string& edgeId) override {
    for (std::size_t i = 0; i < pending_.size(); i++) {
      if (pending_[i].edgeId == edgeId) {
        write(i);
        return;
      }
    }
  }

  // web :177-180 — fire ALL pending in insertion order over a snapshot ([...pending]);
  // entries scheduled by a callback during the flush are NOT flushed.
  void flushAll() override {
    std::vector<std::string> ids;
    ids.reserve(pending_.size());
    for (const Pending& p : pending_) ids.push_back(p.edgeId);
    for (const std::string& id : ids) flush(id);
  }

  // web :182-186 — drop without firing.
  void cancel(const std::string& edgeId) override {
    for (std::size_t i = 0; i < pending_.size(); i++) {
      if (pending_[i].edgeId == edgeId) {
        pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
        return;
      }
    }
  }

  // web :187-192 — drop ALL without firing.
  void dispose() override { pending_.clear(); }

 private:
  struct Pending {
    std::string edgeId;
    LineSpec line;
    double deadline{0};
  };

  // web :151-156 — erase the entry, THEN call setEdgeLine.
  void write(std::size_t i) {
    Pending p = std::move(pending_[i]);
    pending_.erase(pending_.begin() + static_cast<std::ptrdiff_t>(i));
    setEdgeLine_(p.edgeId, p.line);
  }

  SetEdgeLine setEdgeLine_;
  double debounceMs_;
  std::vector<Pending> pending_;
};

}  // namespace

std::unique_ptr<RouteWriteback> createRouteWriteback(SetEdgeLine setEdgeLine,
                                                     double debounceMs) {
  return std::make_unique<RouteWritebackImpl>(std::move(setEdgeLine), debounceMs);
}

}  // namespace cryo::app::tubes
