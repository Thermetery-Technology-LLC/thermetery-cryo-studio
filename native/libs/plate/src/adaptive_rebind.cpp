#include "cryo/plate/adaptive_rebind.hpp"
#include "json_adapters.hpp"
#include <algorithm>
#include <cmath>
#include <new>
#include <stdexcept>

namespace cryo::plate {
namespace {
using Json=nlohmann::json;
template<class T> Json optional(const std::optional<T>& value){return value?Json(*value):Json(nullptr);}
Json fixed(const PlateSimInput& input) {
  Json out={{"material",input.material},{"wettedMode",static_cast<int>(input.wettedMode)},
            {"policy",optional(input.discretization)},{"ihs",optional(input.ihsBlock)},
            {"ambientH",optional(input.hAmbient)},{"maxIterations",optional(input.maxIterations)},
            {"tolerance",optional(input.tolerance)},{"maxTotalCells",optional(input.maxTotalCells)},
            {"maxSolidCells",optional(input.maxSolidCells)}};
  out["sources"]=Json::array();
  for(const auto& source:input.load.sources){Json row=source;row.erase("power");out["sources"].push_back(std::move(row));}
  out["bodies"]=Json::array();
  for(const auto& body:input.sourceBodies) {
    Json row={{"id",body.id},{"x",body.x},{"y",body.y},{"w",body.w},{"d",body.d},{"h",body.h},
              {"power",body.power},{"material",optional(body.material)},{"component",optional(body.component)}};
    row["regions"]=Json::array();
    for(const auto& r:body.regions)row["regions"].push_back({{"id",r.id},{"x",r.x},{"y",r.y},{"z",r.z},
        {"w",r.w},{"d",r.d},{"h",r.h},{"power",r.power}});
    out["bodies"].push_back(std::move(row));
  }
  out["interfaces"]=Json::array();
  for(const auto& i:input.interfaces)out["interfaces"].push_back({{"a",i.a},{"b",i.b},{"r",i.resistance},
      {"thickness",optional(i.timThicknessMm)},{"k",optional(i.timK)}});
  if(input.channels)out["channels"]={{"inlet",input.channels->inlet},{"outlet",input.channels->outlet},
      {"phase",static_cast<int>(input.channels->phase.value_or(ChannelPhase::TwoPhase))}};
  else out["channels"]=nullptr;
  if(input.bath)out["bath"]={{"family",static_cast<int>(input.bath->family)},
      {"seal",input.bath->seal},{"loop",static_cast<int>(input.bath->loop.value_or(BathLoop::Open))}};
  else out["bath"]=nullptr;
  return out;
}
AdaptivePlatePreparation fail(const char* code,const char* message) {
  AdaptivePlatePreparation out;PlateSimResult result;result.error=message;
  result.warnings.push_back({code,WarningSeverity::Critical,message});out.refusal=std::move(result);return out;
}
}
bool canRebindAdaptivePlate(const PlateSimInput& before,const PlateSimInput& after) {
  if(!before.discretization || !after.discretization || validateDiscretization(*before.discretization) ||
      validateDiscretization(*after.discretization))return false;
  if(before.mesh.positions!=after.mesh.positions || before.sourceBodyComponents.size()!=after.sourceBodyComponents.size())return false;
  for(size_t i=0;i<before.sourceBodyComponents.size();++i) {
    const auto& a=before.sourceBodyComponents[i];const auto& b=after.sourceBodyComponents[i];
    if(a.has_value()!=b.has_value() || (a && a->positions!=b->positions))return false;
  }
  return fixed(before)==fixed(after);
}
AdaptivePlatePreparation rebindAdaptivePlate(const AdaptivePlatePreparation& prepared,const PlateSimInput& input) {
  try {
    if(!prepared.ok())return fail("E16_PREPARATION_INVALID","Runtime rebinding needs a completed immutable preparation.");
    if(!input.discretization || input.discretization->mode!=DiscretizationMode::Adaptive || validateDiscretization(*input.discretization))
      return fail("E16_DISCRETIZATION_INVALID","Runtime rebinding requires the original valid Adaptive request.");
    if(!canRebindAdaptivePlate(prepared.input,input))
      return fail("E16_ASSIGNMENT_INVALID","Fixed-mesh runtime rebinding refused changed geometry, material, assignment, contact or capability.");
    if(!std::isfinite(input.hCoolant)||input.hCoolant<0 || !std::isfinite(input.Tcoolant) ||
        (input.Tambient&&!std::isfinite(*input.Tambient)))
      return fail("E16_PREPARATION_INVALID","Runtime coolant/ambient operating state must be finite.");
    auto out=prepared;out.input=input;out.input.warmStart.reset();out.appliedPower=0;
    for(size_t f=0;f<out.diffusion.boundary.size();++f) {
      auto& boundary=out.diffusion.boundary[f];
      const double ratio=out.geometryField->patches[f].exchangeArea.value_or(out.diffusion.mesh->faces[f].area)/out.diffusion.mesh->faces[f].area;
      if(boundary.kind==conduction::adaptive::DiffusionBoundaryKind::Neumann)boundary.power=0;
      if(out.coolantFace[f])boundary={conduction::adaptive::DiffusionBoundaryKind::Robin,input.Tcoolant,input.hCoolant*ratio,0};
      else if(out.geometryField->patches[f].kind==AdaptivePatchKind::Ambient)
        boundary={conduction::adaptive::DiffusionBoundaryKind::Robin,input.Tambient.value_or(input.Tcoolant),input.hAmbient.value_or(0)*ratio,0};
    }
    for(size_t s=0;s<input.load.sources.size();++s) {
      const double power=input.load.sources[s].power;
      if(!std::isfinite(power)||power<0)return fail("E16_ASSIGNMENT_INVALID","Runtime source power must be finite and nonnegative.");
      double area=0;for(const auto& patch:out.sourcePatchAreas[s])area+=patch.second;
      if(!(area>0)||!std::isfinite(area))return fail("E16_ASSIGNMENT_UNRESOLVED","A runtime source has no physical prepared area.");
      for(const auto& [face,overlap]:out.sourcePatchAreas[s])out.diffusion.boundary[face].power+=power*overlap/area;
      out.appliedPower+=power;
    }
    for(const auto& body:input.sourceBodies)out.appliedPower+=body.power;
    if(!std::isfinite(out.appliedPower))return fail("E16_ASSIGNMENT_INVALID","Runtime total power is not representable.");
    return out;
  } catch(const std::bad_alloc&){return fail("E16_RESOURCE_LIMIT","Runtime fixed-mesh rebinding allocation failed.");}
    catch(const std::length_error&){return fail("E16_RESOURCE_LIMIT","Runtime fixed-mesh rebinding resource limit exceeded.");}
}
} // namespace cryo::plate
