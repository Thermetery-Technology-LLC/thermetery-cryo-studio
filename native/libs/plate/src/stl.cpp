// stl.cpp — N4.1 [O] port target. STUB (foundation skeleton): returns empty until ported.
#include "cryo/plate/stl.hpp"

namespace cryo::plate {

cryo::TriangleMesh parseSTL(const std::vector<uint8_t>& /*bytes*/) { return {}; }
cryo::TriangleMesh scaleMesh(const cryo::TriangleMesh& /*mesh*/, double /*factor*/) { return {}; }
MeshBounds meshBounds(const cryo::TriangleMesh& /*mesh*/) { return {}; }

}  // namespace cryo::plate
