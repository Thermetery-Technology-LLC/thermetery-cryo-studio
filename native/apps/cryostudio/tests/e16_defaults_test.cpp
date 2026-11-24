#include "solver_thread.hpp"
#include "cryo/app/app_state.hpp"
#include <chrono>
#include <algorithm>
#include <thread>
#include <iostream>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <iomanip>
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
// owner decides what happens to it.
constexpr double kWaterblockExitRiseK=2.3923;
constexpr double kWaterblockExitBandK=0.02;
}
int main(int argc,char** argv) {
  const std::vector<std::string> presets=argc>1?std::vector<std::string>{argv[1]}:
      std::vector<std::string>{"ln2-pot","dry-ice-pot","waterblock","novec-immersion","water-vacuum-bath","thermetery-2hp-404a-14900k"};
  const double trialMinimum=argc>2?std::strtod(argv[2],nullptr):.00025;
  if(!std::isfinite(trialMinimum)||trialMinimum<=0||trialMinimum>.004)return 2;
  cryostudio::SolverThread worker;int failures=0;
  for(const auto& id:presets) {
    cryo::app::AppState app;app.loadPlateDesignPreset(id,cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    auto input=app.plateInput();
    // Qualification trial only: production creation/load/runtime policies are unchanged.
    if(argc>2&&input)input->discretization=cryo::DiscretizationSpec{1,cryo::DiscretizationMode::Adaptive,cryo::AdaptiveDiscretizationPolicy{}};
    if(argc>2&&input)input->discretization->adaptive->minCellSize=trialMinimum;
    const double minimum=argc>2?trialMinimum:(id=="waterblock"?.0005:.00025);
    if(!input || !input->discretization || input->discretization->mode!=cryo::DiscretizationMode::Adaptive ||
        !input->discretization->adaptive || input->discretization->adaptive->minCellSize!=minimum ||
        input->discretization->adaptive->maxRefinementPasses!=4) {
      std::cerr<<id<<": missing actual authored default policy\n";++failures;continue;
    }
    const auto start=std::chrono::steady_clock::now();
    worker.submitPlateAuto(*input,std::nullopt,app.plate.channels.fluid);
    std::optional<cryostudio::SolverThread::Done> done;
    while(!done && std::chrono::steady_clock::now()-start<std::chrono::minutes(5)) {
      done=worker.takePlateAutoResult();if(!done)std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    bool valid=done&&done->result&&done->result->ok&&done->result->adaptive&&
        done->result->T.empty()&&std::isfinite(done->result->Tmax);
    std::cout<<id<<" minCellSize="<<minimum<<" ok="<<valid<<" seconds="<<seconds;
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
        valid=valid&&audited&&std::isfinite(result.energyBalance.relError)&&result.energyBalance.relError<=1e-3;
        std::cout<<" energyRel="<<result.energyBalance.relError;
      }
      // E17 ruling 39 (a): the 1D test 7 checks below are nested in the channel guards, which skip
      // them silently if the Waterblock template ever loses its channels. Each absence fails here.
      if(id=="waterblock"&&argc<=2) {
        if(!input->channels){std::cerr<<id<<": the template has no channels, so the 1D test 7 checks cannot run\n";valid=false;}
        else if(!result.channels){std::cerr<<id<<": the result has no channels block, so the 1D test 7 checks cannot run\n";valid=false;}
        else if(!result.adaptive){std::cerr<<id<<": the result has no Adaptive field, so the 1D test 7 checks cannot run\n";valid=false;}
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
          // 1D test 7: the numbers the user guides quote for the Waterblock template (default run only;
          // a minimum-cell override is its own trial and pins nothing).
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
      for(const auto& warning:result.warnings) {
        std::cout<<" warning="<<warning.code<<" message=["<<warning.message<<"]";
        if(warning.code=="THIN_FEATURE_UNRESOLVED"){++unresolved;unresolvedText=warning.message;}
      }
      // E18 2C.3b ([F] ruling 21, amended): Adaptive counts cell widths along the probe. The pool
      // presets' 6 mm walls cross a 2 mm leaf for 2 mm and a 4 mm leaf for 4 mm (S = 2.0) and are
      // resolved; the 14900k plate's 2 mm wall lies in 2 mm leaves (S = 1.0) and is not. An
      // override of the minimum cell size is its own trial and pins nothing.
      if(argc<=2) {
        if(id=="ln2-pot" || id=="dry-ice-pot" || id=="novec-immersion" || id=="water-vacuum-bath")
          valid=valid&&unresolved==0;
        if(id=="thermetery-2hp-404a-14900k")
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
  // Excluded template compositions must retain an explicit method choice.
  for(const auto& id:{"tec-cold-plate","thermetery-2hp-404a-14900k-jet","sco2-block"}) {
    cryo::app::AppState app;app.loadPlateDesignPreset(id,cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    if(!app.plate.discretization || app.plate.discretization->mode!=cryo::DiscretizationMode::Uniform)++failures;
  }
  return failures?1:0;
}
