// satTable.cpp — N4.2 [O] port target (COOLPROP-free interp copy). STUB (foundation skeleton).
#include "cryo/plate/channels/satTable.hpp"

namespace cryo::plate {

SatInterp::SatInterp(const cryo::SatTable& /*table*/) {}
SatSample SatInterp::at(double /*P*/) { return {}; }
std::size_t SatInterp::findInterval(double /*xq*/) const { return 0; }
double SatInterp::evalColumn(std::size_t /*col*/, std::size_t /*seg*/, double /*xq*/) const {
  return 0.0;
}

std::vector<double> fcTangents(const std::vector<double>& /*x*/, const std::vector<double>& /*y*/) {
  return {};
}
double hermite(double /*x0*/, double /*x1*/, double /*y0*/, double /*y1*/, double /*m0*/,
               double /*m1*/, double /*xq*/) {
  return 0.0;
}

}  // namespace cryo::plate
