// B11 cold linear-solver benchmarks. Elapsed time is measured outside the process.
#pragma once

#include <string>

#include "common.hpp"
#include "geometry.hpp"

namespace e19a {

enum class BenchKind { Poisson, Bicgstab };

std::string benchJson(Pool& pool, const Geometry& g, int threads, BenchKind kind, int repeat);

}  // namespace e19a
