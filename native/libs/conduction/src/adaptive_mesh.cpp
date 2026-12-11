#include "cryo/adaptive_mesh.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>

namespace cryo::conduction::adaptive {
namespace {
constexpr uint32_t depthLimit = 20;
constexpr uint32_t lattice = 1U << depthLimit;
constexpr uint32_t noNode = std::numeric_limits<uint32_t>::max();
struct Node {
  std::array<uint32_t, 3> lower{};
  uint32_t span{lattice};
  uint32_t level{0};
  std::array<uint32_t, 8> child{noNode, noNode, noNode, noNode, noNode, noNode, noNode, noNode};
  bool leaf() const { return child[0] == noNode; }
};
bool validBox(const Box& b) {
  for (size_t d = 0; d < 3; ++d)
    if (!std::isfinite(b.min[d]) || !std::isfinite(b.max[d]) || !(b.max[d] > b.min[d]) ||
        !std::isfinite(b.max[d] - b.min[d])) return false;
  return true;
}
bool overlap(const Box& a, const Box& b) {
  for (size_t d = 0; d < 3; ++d)
    if (a.max[d] <= b.min[d] || b.max[d] <= a.min[d]) return false;
  return true;
}
Box physical(const Node& node, const Box& domain) {
  Box out;
  for (size_t d = 0; d < 3; ++d) {
    const double extent = domain.max[d] - domain.min[d];
    out.min[d] = node.lower[d] == 0 ? domain.min[d] :
        domain.min[d] + extent * (static_cast<double>(node.lower[d]) / lattice);
    out.max[d] = node.lower[d] + node.span == lattice ? domain.max[d] :
        domain.min[d] + extent * (static_cast<double>(node.lower[d] + node.span) / lattice);
  }
  return out;
}
double endpointUlp(double value) {
  double next=std::nextafter(value,std::numeric_limits<double>::infinity());
  if(!std::isfinite(next))next=std::nextafter(value,0.0);
  return std::abs(next-value);
}
// Sign of the exact sum of a few doubles: Shewchuk's grow-expansion with
// zero elimination keeps a nonoverlapping expansion of increasing magnitude
// (every TwoSum is error-free), so its largest nonzero component carries the
// sign. Plain IEEE double operations only: the same answer on every platform.
// Exact unless a term underflows, which domain coordinates in metres never do.
int exactSumSign(std::initializer_list<double> terms) {
  std::array<double,8> expansion{};size_t size=0;
  for(double q:terms) {
    size_t kept=0;
    for(size_t i=0;i<size;++i) {
      const double x=expansion[i],s=q+x,bb=s-q,error=(q-(s-bb))+(x-bb);
      if(error!=0)expansion[kept++]=error;
      q=s;
    }
    expansion[kept++]=q;size=kept;
  }
  for(size_t i=size;i-->0;)if(expansion[i]!=0)return expansion[i]>0?1:-1;
  return 0;
}
}  // namespace
bool exceedsTarget(const Box& domain,uint32_t level,double target) {
  // Resolution decisions use the logical dyadic edge, never a subtraction of
  // individually reconstructed world faces. Endpoint rounding also contributes
  // at most their ULPs, scaled to this level. This prevents translated decimal
  // targets gaining a full extra level due only to representational roundoff.
  // Physical cell volumes/faces are still independently validated before publish.
  //
  // The test is edge > target + coordinateRoundoff + 8*eps*edge with
  // edge = (max-min)*2^-level and coordinateRoundoff = (ulp(min)+ulp(max))*2^-level,
  // decided EXACTLY (E17 P2, D-E17-12). It used to be evaluated in long double,
  // whose width differs by platform (x87, binary128, double), so a target within
  // about 1e-16 relative of the threshold refined one level more on one platform
  // than on another. Scaled by 2^level (exact) and with 8*eps = 2^-49, the test
  // is the sign of a sum of seven doubles, all exact: max - min - max*2^-49
  // + min*2^-49 - target*2^level - ulp(min) - ulp(max) > 0.
  constexpr double arithmeticRoundoff=8*std::numeric_limits<double>::epsilon();
  static_assert(arithmeticRoundoff==0x1p-49);
  for(size_t d=0;d<3;++d) {
    const double lo=domain.min[d],hi=domain.max[d];
    if(exactSumSign({hi,-lo,-std::ldexp(hi,-49),std::ldexp(lo,-49),-std::ldexp(target,static_cast<int>(level)),
                     -endpointUlp(lo),-endpointUlp(hi)})>0)return true;
  }
  return false;
}
namespace {
void leaves(const std::vector<Node>& nodes, uint32_t id, std::vector<uint32_t>& out) {
  if (nodes[id].leaf()) { out.push_back(id); return; }
  for (uint32_t child : nodes[id].child) leaves(nodes, child, out);
}
void split(std::vector<Node>& nodes, uint32_t id) {
  const Node parent = nodes[id];
  const uint32_t half = parent.span / 2;
  for (uint32_t c = 0; c < 8; ++c) {
    Node child;
    child.lower = parent.lower;
    child.span = half;
    child.level = parent.level + 1;
    for (uint32_t d = 0; d < 3; ++d) child.lower[d] += ((c >> d) & 1U) * half;
    const uint32_t childId = static_cast<uint32_t>(nodes.size());
    nodes.push_back(child);
    nodes[id].child[c] = childId;
  }
}
// Integer doubled lattice coordinates locate a point just across a cell face.
uint32_t locate(const std::vector<Node>& nodes, const std::array<int64_t, 3>& p) {
  for (int64_t v : p) if (v < 0 || v >= 2LL * lattice) return noNode;
  uint32_t id = 0;
  while (!nodes[id].leaf()) {
    const auto& n = nodes[id];
    uint32_t c = 0;
    for (uint32_t d = 0; d < 3; ++d)
      if (p[d] >= 2LL * n.lower[d] + n.span) c |= 1U << d;
    id = n.child[c];
  }
  return id;
}
void across(const std::vector<Node>& nodes, uint32_t id, const Node& source, uint32_t axis,
            uint32_t plane, std::vector<uint32_t>& out) {
  const Node& n = nodes[id];
  if (n.lower[axis] > plane || n.lower[axis] + n.span <= plane) return;
  for (uint32_t d = 0; d < 3; ++d) {
    if (d == axis) continue;
    if (n.lower[d] >= source.lower[d] + source.span ||
        n.lower[d] + n.span <= source.lower[d]) return;
  }
  if (n.leaf()) {
    if (n.lower[axis] == plane) out.push_back(id);
    return;
  }
  for (uint32_t child : n.child) across(nodes, child, source, axis, plane, out);
}
void hashWord(uint64_t& hash, uint64_t word) {
  for (uint32_t i = 0; i < 8; ++i) { hash ^= (word >> (8U * i)) & 255U; hash *= 1099511628211ULL; }
}
std::string fingerprint(const Mesh& mesh) {
  uint64_t hash = 14695981039346656037ULL;
  for (size_t d = 0; d < 3; ++d) {
    hashWord(hash, std::bit_cast<uint64_t>(mesh.domain.min[d] == 0 ? 0.0 : mesh.domain.min[d]));
    hashWord(hash, std::bit_cast<uint64_t>(mesh.domain.max[d] == 0 ? 0.0 : mesh.domain.max[d]));
  }
  for (const auto& c : mesh.cells) {
    hashWord(hash, c.level);
    for (uint32_t v : c.coordinate) hashWord(hash, v);
  }
  // Formatting integer hex is locale independent (no numeric grouping facet installed).
  constexpr char digits[] = "0123456789abcdef";
  std::string out = mesh.completeDomain ? "cartesian-tree-v1:" : "cartesian-solid-v1:";
  for (int shift = 60; shift >= 0; shift -= 4) out += digits[(hash >> shift) & 15U];
  return out;
}
MeshBuild fail(BuildStatus status, std::string message, std::string entity = {}) {
  MeshBuild out;
  out.status = status;
  out.message = std::move(message);
  out.entityId = std::move(entity);
  return out;
}
MeshBuild build(const MeshPolicy& p, const std::function<bool()>& cancelled) {
  if (!validBox(p.domain) || !std::isfinite(p.minCellSize) || p.minCellSize <= 0 ||
      !std::isfinite(p.maxCellSize) || p.maxCellSize < p.minCellSize || p.maxCells <= 0 ||
      p.maxCells > static_cast<int64_t>(std::numeric_limits<int32_t>::max()) / 2)
    return fail(BuildStatus::Invalid, "Invalid Cartesian mesh domain, cell sizes or budget.");
  if (exceedsTarget(p.domain,depthLimit,p.minCellSize))
    return fail(BuildStatus::Invalid, "Requested minimum cell size exceeds the supported tree depth.");
  for (const auto& r : p.regions)
    if (r.entityId.empty() || !validBox(r.bounds) || !std::isfinite(r.maxCellSize) ||
        r.maxCellSize < p.minCellSize || r.maxCellSize > p.maxCellSize)
      return fail(BuildStatus::Invalid, "Invalid physical refinement region.", r.entityId);
  std::vector<Node> nodes(1);
  int64_t leafCount = 1;
  std::vector<uint32_t> current;
  const auto stopped = [&] { return cancelled && cancelled(); };
  const auto splitMarked = [&](const std::vector<uint32_t>& marked) {
    if (static_cast<int64_t>(marked.size()) > (p.maxCells - leafCount) / 7) return false;
    for (uint32_t id : marked) split(nodes, id);
    leafCount += 7 * static_cast<int64_t>(marked.size());
    return true;
  };
  for (;;) {
    if (stopped()) return fail(BuildStatus::Cancelled, "Cartesian preparation cancelled.");
    current.clear(); leaves(nodes, 0, current);
    std::vector<uint32_t> marked;
    std::string limitingEntity;
    for (uint32_t id : current) {
      const auto& n = nodes[id];
      const Box b = physical(n, p.domain);
      double target = p.maxCellSize;
      std::string cellEntity;
      if (p.refinementTarget) {
        const auto required = p.refinementTarget(b);
        if (required) {
          if (!std::isfinite(*required) || *required < p.minCellSize || *required > p.maxCellSize)
            return fail(BuildStatus::Invalid, "Geometry supplied an invalid refinement target.");
          target = *required;
          cellEntity = "geometry";
        }
      }
      for (const auto& r : p.regions)
        if (overlap(b, r.bounds) && (r.maxCellSize < target ||
            (r.maxCellSize == target && (cellEntity.empty() || r.entityId < cellEntity)))) {
          target = r.maxCellSize;
          cellEntity = r.entityId;
        }
      if (exceedsTarget(p.domain,n.level,target)) {
        if (!cellEntity.empty() && (limitingEntity.empty() || cellEntity < limitingEntity))
          limitingEntity = cellEntity;
        if (n.level == depthLimit) return fail(BuildStatus::Invalid, "Cartesian tree depth exceeded.", cellEntity);
        marked.push_back(id);
      }
    }
    if (marked.empty()) break;
    if (!splitMarked(marked))
      return fail(BuildStatus::BudgetExceeded, "Cell budget cannot satisfy requested resolution.", limitingEntity);
  }
  // Fine leaves identify coarse neighbours. Marking is sorted by stable node id, never time.
  for (;;) {
    if (stopped()) return fail(BuildStatus::Cancelled, "Cartesian balancing cancelled.");
    current.clear(); leaves(nodes, 0, current);
    std::vector<uint32_t> marked;
    for (uint32_t id : current) {
      const auto& n = nodes[id];
      for (uint32_t axis = 0; axis < 3; ++axis) for (int sign : {-1, 1}) {
        std::array<int64_t, 3> point;
        for (uint32_t d = 0; d < 3; ++d) point[d] = 2LL * n.lower[d] + n.span;
        point[axis] = sign < 0 ? 2LL * n.lower[axis] - 1 : 2LL * (n.lower[axis] + n.span) + 1;
        const uint32_t other = locate(nodes, point);
        if (other != noNode && nodes[other].level + 1 < n.level) marked.push_back(other);
      }
    }
    std::sort(marked.begin(), marked.end());
    marked.erase(std::unique(marked.begin(), marked.end()), marked.end());
    if (marked.empty()) break;
    if (!splitMarked(marked)) return fail(BuildStatus::BudgetExceeded, "Cell budget cannot balance refinement interfaces.");
  }
  MeshBuild result;
  result.mesh.domain = p.domain;
  current.clear(); leaves(nodes, 0, current);
  std::vector<uint32_t> index(nodes.size(), noNode);
  for (uint32_t id : current) {
    const auto& n = nodes[id];
    Cell c;
    c.bounds = physical(n, p.domain);
    c.level = n.level;
    for (uint32_t d = 0; d < 3; ++d) c.coordinate[d] = n.lower[d] / n.span;
    c.volume = (c.bounds.max[0] - c.bounds.min[0]) * (c.bounds.max[1] - c.bounds.min[1]) *
               (c.bounds.max[2] - c.bounds.min[2]);
    if (!(c.volume > 0) || !std::isfinite(c.volume))
      return fail(BuildStatus::Invalid, "Cartesian cell volume is not representable.");
    index[id] = static_cast<uint32_t>(result.mesh.cells.size());
    result.mesh.cells.push_back(c);
  }
  for (uint32_t id : current) {
    if (stopped()) return fail(BuildStatus::Cancelled, "Cartesian face construction cancelled.");
    const auto& n = nodes[id];
    const auto& a = result.mesh.cells[index[id]];
    bool validFaces = true;
    for (uint32_t axis = 0; axis < 3; ++axis) {
      const auto append = [&](int64_t b, int sign, const Box& patch) {
        Face f;
        f.a = index[id]; f.b = b; f.axis = static_cast<uint8_t>(axis); f.direction = static_cast<int8_t>(sign);
        f.area = 1;
        for (uint32_t d = 0; d < 3; ++d) {
          f.center[d] = patch.min[d] + (patch.max[d] - patch.min[d]) * 0.5;
          if (d != axis) f.area *= patch.max[d] - patch.min[d];
        }
        f.center[axis] = sign < 0 ? a.bounds.min[axis] : a.bounds.max[axis];
        f.bounds = patch;
        f.bounds.min[axis] = f.center[axis];
        f.bounds.max[axis] = f.center[axis];
        if (!(f.area > 0) || !std::isfinite(f.area) ||
            !std::all_of(f.center.begin(), f.center.end(), [](double v) { return std::isfinite(v); })) {
          validFaces = false;
          return;
        }
        result.mesh.faces.push_back(f);
      };
      if (n.lower[axis] == 0) append(-1, -1, a.bounds);
      if (n.lower[axis] + n.span == lattice) {
        append(-1, 1, a.bounds);
        if (!validFaces) return fail(BuildStatus::Invalid, "Cartesian face area or position is not representable.");
        continue;
      }
      std::vector<uint32_t> adjacent;
      across(nodes, 0, n, axis, n.lower[axis] + n.span, adjacent);
      for (uint32_t other : adjacent) {
        Box patch = a.bounds;
        const auto& b = result.mesh.cells[index[other]];
        for (uint32_t d = 0; d < 3; ++d) if (d != axis) {
          patch.min[d] = std::max(patch.min[d], b.bounds.min[d]);
          patch.max[d] = std::min(patch.max[d], b.bounds.max[d]);
        }
        append(index[other], 1, patch);
      }
      if (!validFaces) return fail(BuildStatus::Invalid, "Cartesian face area or position is not representable.");
    }
  }
  result.mesh.fingerprint = fingerprint(result.mesh);
  result.status = BuildStatus::Complete;
  return result;
}
}  // namespace

MeshBuild buildMesh(const MeshPolicy& policy, const std::function<bool()>& cancelled) {
  try { return build(policy, cancelled); }
  catch (const std::bad_alloc&) { return fail(BuildStatus::AllocationFailed, "Insufficient memory for Cartesian preparation."); }
  catch (const std::length_error&) { return fail(BuildStatus::AllocationFailed, "Cartesian allocation exceeds container limits."); }
}

MeshBuild extractActiveMesh(const Mesh& partition, const std::vector<uint8_t>& active,
                           const std::function<bool()>& cancelled) {
  try {
    if (!partition.completeDomain || partition.cells.size() != active.size() ||
        partition.fingerprint.empty() || partition.cells.empty())
      return fail(BuildStatus::Invalid, "Solid extraction requires a completed domain partition.");
    MeshBuild result;
    result.mesh.domain = partition.domain;
    result.mesh.completeDomain = false;
    std::vector<uint32_t> index(active.size(), noNode);
    for (size_t i = 0; i < active.size(); ++i) {
      if (cancelled && cancelled()) return fail(BuildStatus::Cancelled, "Solid extraction cancelled.");
      if (active[i] > 1) return fail(BuildStatus::Invalid, "Invalid solid classification.");
      if (active[i]) {
        index[i] = static_cast<uint32_t>(result.mesh.cells.size());
        result.mesh.cells.push_back(partition.cells[i]);
      }
    }
    if (result.mesh.cells.empty()) return fail(BuildStatus::Invalid, "No resolved solid cells.");
    for (const auto& original : partition.faces) {
      if (cancelled && cancelled()) return fail(BuildStatus::Cancelled, "Solid face extraction cancelled.");
      if (original.a >= active.size() || original.b < -1 ||
          (original.b >= 0 && static_cast<uint64_t>(original.b) >= active.size()))
        return fail(BuildStatus::Invalid, "Invalid partition face during solid extraction.");
      const bool a = active[original.a] != 0;
      const bool b = original.b >= 0 && active[static_cast<size_t>(original.b)] != 0;
      if (!a && !b) continue;
      Face face = original;
      if (a) {
        face.a = index[original.a];
        face.b = b ? static_cast<int64_t>(index[static_cast<size_t>(original.b)]) : -1;
      } else {
        face.a = index[static_cast<size_t>(original.b)];
        face.b = -1;
        face.direction = -1;
      }
      result.mesh.faces.push_back(face);
    }
    result.mesh.fingerprint = fingerprint(result.mesh);
    result.status = BuildStatus::Complete;
    return result;
  } catch (const std::bad_alloc&) {
    return fail(BuildStatus::AllocationFailed, "Insufficient memory for solid extraction.");
  } catch (const std::length_error&) {
    return fail(BuildStatus::AllocationFailed, "Solid extraction exceeds container limits.");
  }
}
}  // namespace cryo::conduction::adaptive
