#pragma once
#include "cryo/adaptive_field.hpp"
#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace cryo::plate {
struct AdaptiveResolutionAssessment {
  bool targetMet{false};
  std::optional<double> temperatureChange;
  std::string reason;
};
// Empirical physical-observable evidence, not an error bound or GCI. Three
// distinct meshes, two small changes and a consistent trend are required.
inline AdaptiveResolutionAssessment assessAdaptiveResolution(
    const std::vector<AdaptiveResolutionLevel>& levels,double tolerance) {
  AdaptiveResolutionAssessment out;
  if(!std::isfinite(tolerance) || !(tolerance>0) || levels.empty()) {
    out.reason="Invalid resolution observations";return out;
  }
  const auto compatible=[](const auto& a,const auto& b) {
    if(a.topologyIdentity.empty() || a.topologyIdentity!=b.topologyIdentity ||
        a.temperatures.empty() || a.temperatures.size()!=b.temperatures.size())return false;
    std::set<std::string_view> identities;
    for(size_t i=0;i<a.temperatures.size();++i)
      if(a.temperatures[i].first.empty() || !identities.insert(a.temperatures[i].first).second ||
          a.temperatures[i].first!=b.temperatures[i].first ||
          !std::isfinite(a.temperatures[i].second) || !std::isfinite(b.temperatures[i].second))return false;
    return std::isfinite(a.wettedArea) && std::isfinite(b.wettedArea) && a.wettedArea>=0 && b.wettedArea>=0;
  };
  if(levels.size()<2){out.reason="More distinct refinement levels needed";return out;}
  const auto& b=levels[levels.size()-2];const auto& c=levels.back();
  if(!compatible(b,c)){out.reason="Physical topology or observable identity changed";return out;}
  double change=0;
  for(size_t i=0;i<c.temperatures.size();++i)change=std::max(change,std::abs(c.temperatures[i].second-b.temperatures[i].second));
  if(!std::isfinite(change)){out.reason="Temperature change is not representable";return out;}
  out.temperatureChange=change;
  if(levels.size()<3){out.reason="More distinct refinement levels needed";return out;}
  const auto& a=levels[levels.size()-3];
  if(!compatible(a,b)){out.reason="Physical topology or observable identity changed";return out;}
  if(a.meshFingerprint.empty() || b.meshFingerprint.empty() || c.meshFingerprint.empty() || a.meshFingerprint==b.meshFingerprint ||
      b.meshFingerprint==c.meshFingerprint || a.meshFingerprint==c.meshFingerprint) {
    out.reason="Refinement levels are not distinct";return out;
  }
  const auto trend=[](double x,double y,double z,double noise) {
    const double first=y-x,last=z-y;
    return std::abs(first)<=noise || std::abs(last)<=noise || (first>0)==(last>0);
  };
  // Tie band (E17 1D.8, ruling 51): a reversal counts as oscillation only when
  // both of its legs exceed 1% of the requested target.
  const double noise=std::max(1e-8,.01*tolerance);
  for(size_t i=0;i<c.temperatures.size();++i) {
    const double x=a.temperatures[i].second,y=b.temperatures[i].second,z=c.temperatures[i].second;
    if(std::abs(y-x)>tolerance || std::abs(z-y)>tolerance) {
      out.reason="Temperature change exceeds requested target";return out;
    }
    if(!trend(x,y,z,noise)){out.reason="Physical temperature observables are oscillating";return out;}
  }
  const double areaScale=std::max({1e-12,a.wettedArea,b.wettedArea,c.wettedArea});
  if(std::abs(b.wettedArea-a.wettedArea)>.01*areaScale || std::abs(c.wettedArea-b.wettedArea)>.01*areaScale ||
      !trend(a.wettedArea,b.wettedArea,c.wettedArea,1e-9*areaScale)) {
    out.reason="Physical exchange area has not stabilized";return out;
  }
  out.targetMet=true;out.reason="Physical observables meet the inter-level target";return out;
}
} // namespace cryo::plate
