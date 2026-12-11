#include "solver_thread.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include <chrono>
#include <algorithm>
#include <thread>
#include <iostream>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <iomanip>
#include <cstdint>
#include <optional>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#endif
namespace {
// 1D test 7: the Waterblock template's coolant temperature rise, mixed exit T minus the 300 K inlet
// (the preset's chInletTemperature). Spec 1D's first band was 2.33 to 2.45 K; the hand check is
// 200 / (0.020 * 4180.6) = 2.3920 K. The centre is the value measured on this machine, rounded to
// four decimals. It is a PER-ENVIRONMENT pin (E18 [F] ruling 8): measured on Linux aarch64, GCC 13.3,
// preset dev-linux-gcc, engine e7-sp-native-1.0.0, tree 49784c8, 2026-11-24, full precision
// exitRiseK=2.3923367888969 (mixedExitT=302.392336788897 K, duty=199.99999999869 W). It awaits the
// confirming run on the owner's Windows machine; if Windows differs by more than the band, the
// owner decides what happens to it. E17 1D.9: the default run is Uniform at 0.25 mm since; on the
// same machine it gives exitRiseK=2.39233672080172 (mixedExitT=302.392336720802 K,
// duty=199.999145829719 W), 6.8e-8 K from the Adaptive value, so the pin is unchanged.
constexpr double kWaterblockExitRiseK=2.3923;
constexpr double kWaterblockExitBandK=0.02;
// E17 1D.9 ([F] ruling 52; owner decision of 2026-11-24): the Waterblock and the parallel cold
// plate are Uniform templates, at 0.25 mm and 0.5 mm, with no adaptive policy.
// E19 no-cap (2026-12-11): no template authors a cell cap (the Waterblock's 1,200,000 and the
// 404a's 2,000,000 solid-cell caps were removed with the default caps). kWaterblockDefaultSolidCap
// checks that the Waterblock as created carries no cell cap, then runs it under an explicit
// solid-cell cap of 600,000 (the web's), which its 542,720 solid voxels must stay under; a cap of
// 500,000 must refuse it (the check after the loop).
constexpr const char* kWaterblockDefaultSolidCap="waterblock-default-solid-cap";
constexpr int64_t kWaterblockExplicitSolidCap=600'000;
// E17 1D.11 ([F] ruling 61 (a); owner decision of 2026-12-08, relayed): the 404a pool template is
// a Uniform template too, at 0.25 mm (1,484,800 solid voxels).
constexpr const char* k404a="thermetery-2hp-404a-14900k";
bool uniformTemplate(const std::string& id){
  return id=="waterblock" || id=="cold-plate-parallel" || id==kWaterblockDefaultSolidCap || id==k404a;
}
double uniformTemplateVoxel(const std::string& id){return id=="cold-plate-parallel"?.0005:.00025;}
// The Waterblock's former authored Adaptive policy (minimum cell 0.5 mm, 4 passes, defaults
// otherwise), kept in the battery as an explicit-policy case so the E16 qualification of Adaptive
// coupling on a channel plate is not lost when the template turns Uniform.
constexpr const char* kWaterblockExplicitAdaptive="waterblock-explicit-adaptive";
// The 404a's former authored policy (Adaptive, minimum cell 0.25 mm, 4 passes, no marking
// fraction, no cell cap, the voxel size of a fresh state), kept in the battery as an explicit-policy
// case (E17 1D.11) the way the Waterblock's is.
constexpr const char* k404aExplicitAdaptive="404a-explicit-adaptive";
}
int main(int argc,char** argv) {
  const std::vector<std::string> presets=argc>1?std::vector<std::string>{argv[1]}:
      std::vector<std::string>{"ln2-pot","dry-ice-pot","waterblock",kWaterblockDefaultSolidCap,"novec-immersion",
                               "water-vacuum-bath",k404a,"cold-plate-parallel",
                               kWaterblockExplicitAdaptive,k404aExplicitAdaptive};
  const double trialMinimum=argc>2?std::strtod(argv[2],nullptr):.00025;
  if(!std::isfinite(trialMinimum)||trialMinimum<=0||trialMinimum>.004)return 2;
  cryostudio::SolverThread worker;int failures=0;
  for(const auto& id:presets) {
    const bool explicit404a=id==k404aExplicitAdaptive;
    const bool explicitAdaptive=id==kWaterblockExplicitAdaptive||explicit404a;
    const bool defaultSolidCap=id==kWaterblockDefaultSolidCap;
    cryo::app::AppState app;
    if(id=="cold-plate-parallel")app.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    else app.loadPlateDesignPreset(explicit404a?k404a:explicitAdaptive||defaultSolidCap?"waterblock":id,
                                   cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    if(explicit404a) {
      // The former 404a template: the default Adaptive policy (0.25 mm floor, 4 passes, no marking
      // fraction), no cell-cap override and the voxel size of a fresh state.
      cryo::AdaptiveDiscretizationPolicy former;former.minCellSize=.00025;
      app.plate.discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,former};
      app.plate.voxelSize=cryo::app::PlateLabState{}.voxelSize;
      app.plate.maxSolidCells.reset();
    } else if(explicitAdaptive) {
      // The former template had no cell-cap override either.
      cryo::AdaptiveDiscretizationPolicy former;former.minCellSize=.0005;
      app.plate.discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,former};
      app.plate.maxSolidCells.reset();
    }
    if(defaultSolidCap) {
      if(app.plate.maxSolidCells || app.plate.maxTotalCells) {
        std::cerr<<id<<": the Waterblock template authors a cell cap (E19 no-cap removed it)\n";
        ++failures;continue;
      }
      app.plate.maxSolidCells=kWaterblockExplicitSolidCap;
    }
    auto input=app.plateInput();
    // Qualification trial only: production creation/load/runtime policies are unchanged.
    if(argc>2&&input)input->discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,cryo::AdaptiveDiscretizationPolicy{}};
    if(argc>2&&input)input->discretization->adaptive->minCellSize=trialMinimum;
    // E17 1D.8 ([F] ruling 51): the four bath templates author a 0.125 mm minimum cell, 5 passes
    // and a marking fraction of 0.5; the 404a's former policy (0.25 mm, 4 passes, no fraction) is
    // the explicit case 404a-explicit-adaptive since E17 1D.11. The
    // Waterblock is Uniform since E17 1D.9; its former 0.5 mm Adaptive policy is only the explicit
    // case waterblock-explicit-adaptive. A trial override carries the default policy and no fraction.
    const bool bath=id=="ln2-pot" || id=="dry-ice-pot" || id=="novec-immersion" || id=="water-vacuum-bath";
    const bool authored=argc<=2;
    // E17 1D.9: the two Uniform templates as created (no trial override): Uniform at the template's
    // voxel size, no adaptive policy, and (E19 no-cap) no total- or solid-cell cap key, except the
    // explicit 600,000 solid-cell cap this test sets on waterblock-default-solid-cap.
    const bool uniform=authored&&uniformTemplate(id);
    const double minimum=!authored?trialMinimum:bath?.000125:(explicit404a?.00025:explicitAdaptive?.0005:.00025);
    const int64_t passes=authored&&bath?5:4;
    const std::optional<double> fraction=authored&&bath?std::optional<double>(.5):std::nullopt;
    if(uniform) {
      if(!input || !input->discretization || input->discretization->mode!=cryo::DiscretizationMode::Uniform ||
          input->discretization->adaptive || input->voxelSize!=uniformTemplateVoxel(id) ||
          input->maxSolidCells!=(defaultSolidCap?std::optional<int64_t>(kWaterblockExplicitSolidCap):std::nullopt) ||
          input->maxTotalCells) {
        std::cerr<<id<<": missing actual authored Uniform template method (voxel "<<uniformTemplateVoxel(id)<<
            " m, no adaptive policy, no solid-cell cap key but the test's own, no total-cell cap key)\n";++failures;continue;
      }
    } else if(!input || !input->discretization || input->discretization->mode!=cryo::DiscretizationMode::Adaptive ||
        !input->discretization->adaptive || input->discretization->adaptive->minCellSize!=minimum ||
        input->discretization->adaptive->maxRefinementPasses!=passes ||
        input->discretization->adaptive->markingFraction!=fraction) {
      std::cerr<<id<<": missing actual authored default policy\n";++failures;continue;
    }
    const auto start=std::chrono::steady_clock::now();
    worker.submitPlateAuto(*input,std::nullopt,app.plate.channels.fluid);
    std::optional<cryostudio::SolverThread::Done> done;
    while(!done && std::chrono::steady_clock::now()-start<std::chrono::minutes(5)) {
      done=worker.takePlateAutoResult();if(!done)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    // An Adaptive run publishes the Adaptive field and no lattice; a Uniform run the reverse.
    bool valid=done&&done->result&&done->result->ok&&std::isfinite(done->result->Tmax)&&
        (uniform?!done->result->adaptive&&!done->result->T.empty():
                 done->result->adaptive&&done->result->T.empty());
    if(uniform)std::cout<<id<<" uniform voxelSize="<<input->voxelSize<<" ok="<<valid<<" seconds="<<seconds;
    else std::cout<<id<<" minCellSize="<<minimum<<" ok="<<valid<<" seconds="<<seconds;
    if(done&&done->result) {
      const auto& result=*done->result;
      if(input->wettedMode==cryo::WettedMode::Bath)valid=valid&&result.bath.has_value();
      if(input->wettedMode==cryo::WettedMode::Bath || input->wettedMode==cryo::WettedMode::FloodedPool) {
        bool audited=false;
        if(result.provenance)for(const auto& audit:result.provenance->audits)if(audit.level==cryo::AuditLevel::OuterCHT) {
          audited=true;valid=valid&&audit.converged;
          std::cout<<" poolConverged="<<audit.converged<<" outerIterations="<<audit.iterations<<
              " outerCap="<<audit.cap<<" wallResidualK="<<audit.residual;
        }
        // E17 1D.11: the OuterCHT audit is the Adaptive pool engine's; the Uniform flooded-pool
        // run (the 404a as created) publishes none. Its energy balance is still checked.
        valid=valid&&(audited||uniform)&&std::isfinite(result.energyBalance.relError)&&result.energyBalance.relError<=1e-3;
        std::cout<<" energyRel="<<result.energyBalance.relError;
      }
      // E17 ruling 39 (a): the 1D test 7 checks below are nested in the channel guards, which skip
      // them silently if the Waterblock template ever loses its channels. Each absence fails here.
      // E17 1D.9: the Waterblock template's default run is Uniform, so the checks need a Uniform
      // result (a lattice and no Adaptive field) as well.
      if(id=="waterblock"&&argc<=2) {
        if(!input->channels){std::cerr<<id<<": the template has no channels, so the 1D test 7 checks cannot run\n";valid=false;}
        else if(!result.channels){std::cerr<<id<<": the result has no channels block, so the 1D test 7 checks cannot run\n";valid=false;}
        else if(result.adaptive || result.T.empty()){std::cerr<<id<<": the result is not a Uniform field, so the 1D test 7 checks cannot run on the Uniform default\n";valid=false;}
      }
      // The explicit-policy case keeps the Adaptive coupling checks it had as the template default.
      if(explicitAdaptive&&!explicit404a&&(!input->channels || !result.channels || !result.adaptive)) {
        std::cerr<<id<<": the explicit Adaptive Waterblock run lacks channels or the Adaptive field\n";valid=false;
      }
      if(input->channels) {
        valid=valid&&result.channels&&result.channels->converged;
        if(result.channels&&result.adaptive) {
          double solidTransfer=0;for(const auto& patch:result.adaptive->patches)
            if(patch.kind==cryo::AdaptivePatchKind::Coolant)solidTransfer+=patch.heatRateA;
          const double discrepancy=std::abs(solidTransfer-result.channels->duty)/
              std::max({std::abs(solidTransfer),std::abs(result.channels->duty),1e-9});
          valid=valid&&std::isfinite(discrepancy)&&discrepancy<=1e-3&&result.energyBalance.relError<=1e-3;
          std::cout<<" channelConverged="<<result.channels->converged<<" outerIterations="<<result.channels->outerIterations<<
              " transferRel="<<discrepancy<<" energyRel="<<result.energyBalance.relError;
        }
        if(result.channels&&uniform) {
          valid=valid&&std::isfinite(result.energyBalance.relError)&&result.energyBalance.relError<=1e-3;
          std::cout<<" channelConverged="<<result.channels->converged<<" outerIterations="<<result.channels->outerIterations<<
              " energyRel="<<result.energyBalance.relError;
        }
        if(result.channels) {
          // 1D test 7: the numbers the user guides quote for the Waterblock template (default run only;
          // a minimum-cell override is its own trial and pins nothing). Since E17 1D.9 that run is
          // Uniform at 0.25 mm.
          if(id=="waterblock"&&argc<=2) {
            const double inletK=300.0;  // the preset's chInletTemperature
            const bool hasExit=result.channels->mixedExitTemperature.has_value();
            const double duty=result.channels->duty;
            const double exitK=hasExit?*result.channels->mixedExitTemperature:std::nan("");
            const double rise=exitK-inletK;
            std::ostringstream pinned;pinned<<std::setprecision(15)<<" duty="<<duty<<" mixedExitT="<<exitK<<
                " exitRiseK="<<rise<<" totalPower="<<result.totalPower;
            std::cout<<pinned.str();
            if(!hasExit){std::cerr<<id<<": mixedExitTemperature is absent\n";valid=false;}
            if(!(std::abs(duty-200.0)<=0.4)){std::cerr<<id<<": duty "<<duty<<" W is not within 0.4 W of 200 W\n";valid=false;}
            if(result.totalPower!=200.0){std::cerr<<id<<": totalPower "<<result.totalPower<<" W is not exactly 200 W\n";valid=false;}
            if(!(std::abs(rise-kWaterblockExitRiseK)<=kWaterblockExitBandK)){
              std::cerr<<id<<": exit rise "<<rise<<" K is outside "<<kWaterblockExitRiseK<<" +/- "<<kWaterblockExitBandK<<" K\n";valid=false;
            }
          }
        }
      }
      if(result.adaptive)std::cout<<" cells="<<result.adaptive->cells.size()<<" levels="<<result.adaptive->levels.size()<<
          " resolution="<<static_cast<int>(result.adaptive->resolution)<<" reason="<<result.adaptive->resolutionReason;
      if(result.error)std::cout<<" error="<<*result.error;
      size_t unresolved=0;
      std::string unresolvedText;
      bool resolutionUnmetWarning=false,resourceLimitWarning=false;
      for(const auto& warning:result.warnings) {
        std::cout<<" warning="<<warning.code<<" message=["<<warning.message<<"]";
        if(warning.code=="THIN_FEATURE_UNRESOLVED"){++unresolved;unresolvedText=warning.message;}
        if(warning.code=="E16_RESOLUTION_UNMET")resolutionUnmetWarning=true;
        if(warning.code=="E16_RESOURCE_LIMIT")resourceLimitWarning=true;
      }
      if(uniform) {
        size_t solid=0;for(const auto cell:result.solid)solid+=cell!=0;
        std::cout<<" grid="<<result.grid.nx<<"x"<<result.grid.ny<<"x"<<result.grid.nz<<" solidVoxels="<<solid;
        // E17 1D.9 ([F] ruling 52): the first run of the template as created is a result (no cap
        // refused it) and carries neither resolution nor resource warning; so is the Waterblock's
        // run under the explicit 600,000 solid-cell cap (waterblock-default-solid-cap).
        if(!result.ok || result.error || resolutionUnmetWarning || resourceLimitWarning) {
          std::cerr<<id<<": the first Uniform run is refused or warned (ok="<<result.ok<<", error="<<
              result.error.value_or("")<<", E16_RESOLUTION_UNMET="<<resolutionUnmetWarning<<
              ", E16_RESOURCE_LIMIT="<<resourceLimitWarning<<")\n";
          valid=false;
        }
      }
      // E17 1D.8: the observables and the per-level sequence, at full precision, so a run is
      // evidence on its own (the step's measurement table is built from these lines).
      std::ostringstream observed;observed<<std::setprecision(17)<<"\n  Tmax="<<result.Tmax<<" TbaseAvg="<<result.TbaseAvg;
      if(result.contactSources)for(size_t k=0;k<result.contactSources->size();++k)
        observed<<" source"<<k<<".mean="<<(*result.contactSources)[k].junctionTemp<<
            " source"<<k<<".peak="<<(*result.contactSources)[k].junctionTempPeak;
      if(result.adaptive) {
        observed<<" minCellSize="<<result.adaptive->minCellSize;
        for(const auto& level:result.adaptive->levels) {
          observed<<"\n  level pass="<<level.pass<<" cells="<<level.cells<<" maxIndicator="<<level.maxIndicator<<
              " marked="<<level.markedCells;
          for(const auto& [key,value]:level.temperatures)observed<<" "<<key<<"="<<value;
          observed<<" wettedArea="<<level.wettedArea;
        }
      }
      std::cout<<observed.str();
      // E17 1D.8 ([F] ruling 51; owner decision of 2026-11-24): the first run of each bath template
      // meets the Resolution check and carries no resolution warning.
      if(authored&&bath) {
        const bool met=result.adaptive&&result.adaptive->resolution==cryo::AdaptiveResolutionState::TargetMet;
        if(!met || resolutionUnmetWarning) {
          std::cerr<<id<<": the first run does not meet the Resolution check (resolution="<<
              (result.adaptive?static_cast<int>(result.adaptive->resolution):-1)<<", E16_RESOLUTION_UNMET="<<
              resolutionUnmetWarning<<");"<<observed.str()<<"\n";
          valid=false;
        }
      }
      // E18 2C.3b ([F] ruling 21, amended): Adaptive counts cell widths along the probe. The pool
      // presets' 6 mm walls cross a 2 mm leaf for 2 mm and a 4 mm leaf for 4 mm (S = 2.0) and are
      // resolved; the 14900k plate's 2 mm wall lies in 2 mm leaves (S = 1.0) and is not. An
      // override of the minimum cell size is its own trial and pins nothing.
      if(argc<=2) {
        if(id=="ln2-pot" || id=="dry-ice-pot" || id=="novec-immersion" || id=="water-vacuum-bath")
          valid=valid&&unresolved==0;
        // E17 1D.11: at 0.25 mm the same 2 mm wall is 8 cells across, so the Uniform 404a as created
        // reports no unresolved thin wall (observed: no THIN_FEATURE_UNRESOLVED warning at all).
        if(id==k404a)valid=valid&&unresolved==0;
        // The former 404a policy, as an explicit case: the 2 mm wall is unresolved at 2 mm leaves.
        if(explicit404a)
          valid=valid&&unresolved==1&&unresolvedText.find("a 2 mm wall")!=std::string::npos&&
              unresolvedText.find("spans fewer than 2 cells at a cell size of 2 mm")!=std::string::npos;
      }
    }
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
    const bool memoryMeasured=GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))!=0;
    valid=valid&&memoryMeasured;
    if(memoryMeasured)std::cout<<" peakWorkingSetBytes="<<memory.PeakWorkingSetSize;
    else std::cout<<" peakWorkingSetError="<<GetLastError();
#endif
    std::cout<<" processCases="<<presets.size()<<" qualified="<<valid<<std::endl;
    if(!valid)++failures;
  }
  // E17 1D.11: unlike the Waterblock, the Uniform 404a could not run under the default solid-cell
  // cap of that time (600,000): it is refused for its solid-cell count (1,484,800 against 600,000).
  // E19 removed that default and the 404a's authored cap, so the case sets the cap explicitly.
  if(argc<=1) {
    cryo::app::AppState app;
    app.loadPlateDesignPreset(k404a,cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    app.plate.maxSolidCells=600'000;
    const auto input=app.plateInput();
    bool refused=false;
    if(input) {
      worker.submitPlateAuto(*input,std::nullopt,app.plate.channels.fluid);
      const auto start=std::chrono::steady_clock::now();
      std::optional<cryostudio::SolverThread::Done> done;
      while(!done && std::chrono::steady_clock::now()-start<std::chrono::minutes(5)) {
        done=worker.takePlateAutoResult();if(!done)std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      refused=done&&done->result&&!done->result->ok&&done->result->error&&
          done->result->error->find("solid voxels")!=std::string::npos;
      std::cout<<k404a<<" default-solid-cap refused="<<refused;
      if(done&&done->result&&done->result->error)std::cout<<" error="<<*done->result->error;
      std::cout<<std::endl;
    }
    if(!refused) {
      std::cerr<<k404a<<": with a 600,000 solid-cell cap in place of its authored one the Uniform template is not refused for its solid-cell count\n";
      ++failures;
    }
  }
  // E19 no-cap: the Waterblock's 542,720 solid voxels run under the explicit 600,000 cap above; an
  // explicit 500,000 refuses them for their solid-cell count, so the case above is a margin check.
  if(argc<=1) {
    cryo::app::AppState app;
    app.loadPlateDesignPreset("waterblock",cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    app.plate.maxSolidCells=500'000;
    const auto input=app.plateInput();
    bool refused=false;
    if(input) {
      worker.submitPlateAuto(*input,std::nullopt,app.plate.channels.fluid);
      const auto start=std::chrono::steady_clock::now();
      std::optional<cryostudio::SolverThread::Done> done;
      while(!done && std::chrono::steady_clock::now()-start<std::chrono::minutes(5)) {
        done=worker.takePlateAutoResult();if(!done)std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      refused=done&&done->result&&!done->result->ok&&done->result->error&&
          done->result->error->find("solid voxels")!=std::string::npos;
      std::cout<<"waterblock solid-cap-500000 refused="<<refused;
      if(done&&done->result&&done->result->error)std::cout<<" error="<<*done->result->error;
      std::cout<<std::endl;
    }
    if(!refused) {
      std::cerr<<"waterblock: with an explicit 500,000 solid-cell cap the Uniform template is not refused for its solid-cell count\n";
      ++failures;
    }
  }
  // Excluded template compositions must retain an explicit method choice.
  for(const auto& id:{"tec-cold-plate","thermetery-2hp-404a-14900k-jet","sco2-block"}) {
    cryo::app::AppState app;app.loadPlateDesignPreset(id,cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    if(!app.plate.discretization || app.plate.discretization->mode!=cryo::DiscretizationMode::Uniform)++failures;
  }
  return failures?1:0;
}
