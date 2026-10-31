#include "window_startup.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/project_file_io.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
namespace {
int failures=0;
void check(bool ok,const char* message){if(!ok){++failures;std::cerr<<"FAIL: "<<message<<'\n';}}
std::string utf8(const std::filesystem::path& path){const auto bytes=path.u8string();return {bytes.begin(),bytes.end()};}
std::string read(const std::filesystem::path& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
}
int main() {
  namespace fs=std::filesystem;
  const auto file=fs::temp_directory_path()/fs::path(std::u8string(u8"cryo-window-启动.design.json"));
  const auto legacyFile=fs::temp_directory_path()/"cryo-window-startup-legacy.design.json";
  const auto invalidFile=fs::temp_directory_path()/"cryo-window-startup-invalid.design.json";
  cryo::app::AppState seed;seed.loadPlateDesignPreset("waterblock");
  cryo::DiscretizationSpec method;method.mode=cryo::DiscretizationMode::Adaptive;
  method.adaptive=cryo::AdaptiveDiscretizationPolicy{};seed.plate.discretization=method;
  auto authored=nlohmann::json::parse(seed.serializeDesign());
  authored["startupVendorExtension"]={{"opaque",17}};authored["plate"]["unknownStartupSibling"]="preserved";
  std::string error;
  check(cryo::app::writeProjectFileAtomic(utf8(file),authored.dump(),error),"embedded UTF-8 fixture writes atomically");
  auto legacy=authored;legacy["plate"].erase("discretization");
  check(cryo::app::writeProjectFileAtomic(utf8(legacyFile),legacy.dump(),error),"legacy fixture writes");
  check(cryo::app::writeProjectFileAtomic(utf8(invalidFile),"{broken",error),"invalid fixture writes");
  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  cryostudio::WindowDocumentSession session;
  check(cryostudio::openWindowDesign(app,session,utf8(file),error)&&error.empty(),"explicit embedded UTF-8 document opens");
  check(session.activeDocumentPath&&*session.activeDocumentPath==utf8(fs::absolute(file).lexically_normal()),"successful open retains direct-save destination");
  check(app.plate.mesh&&seed.plate.mesh&&app.plate.mesh->positions==seed.plate.mesh->positions&&
        app.plateInput()&&app.plateInput()->discretization&&app.plateInput()->discretization->mode==cryo::DiscretizationMode::Adaptive,
        "embedded geometry and explicit Adaptive survive startup adoption");
  const auto destination=session.activeDocumentPath;
  const auto previous=app.serializeDesign();
  check(!cryostudio::openWindowDesign(app,session,utf8(file)+".missing",error)&&!error.empty()&&
        session.activeDocumentPath==destination&&app.serializeDesign()==previous,"missing explicit open reports failure and preserves prior document/destination");
  check(!cryostudio::openWindowDesign(app,session,utf8(invalidFile),error)&&!error.empty()&&
        session.activeDocumentPath==destination&&app.serializeDesign()==previous,"malformed explicit open reports failure and preserves prior document/destination");
  app.plate.voxelSize=.002;app.markPlateInputChanged();
  check(cryostudio::saveWindowDesign(app,session,*session.activeDocumentPath,error),"Ctrl+S destination uses existing atomic document writer");
  const auto saved=nlohmann::json::parse(read(file));
  check(saved["startupVendorExtension"]["opaque"]==17&&saved["plate"]["unknownStartupSibling"]=="preserved",
        "direct existing-file save preserves unknown root and plate keys");
  check(cryostudio::openWindowDesign(app,session,utf8(legacyFile),error)&&!app.plate.discretization&&
        app.plateInput()&&!app.plateInput()->discretization,"legacy file authoritatively clears prior/startup Adaptive and executes Uniform");
  std::error_code ignored;fs::remove(file,ignored);fs::remove(legacyFile,ignored);fs::remove(invalidFile,ignored);
  return failures?1:0;
}
