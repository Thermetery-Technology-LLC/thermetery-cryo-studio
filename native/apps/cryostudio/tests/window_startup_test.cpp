#include "window_startup.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/project_file_io.hpp"
#include "cryo/plate/sample.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <utility>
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

  // ---- E17 1A.2, spec 1A acceptance test 4: Save, Save As and demo ---------------------------
  const auto saveAsFile=fs::temp_directory_path()/"cryo-window-startup-save-as.design.json";
  const auto missingDir=fs::temp_directory_path()/"cryo-window-startup-missing-dir"/"nested";
  std::error_code ignored;fs::remove(saveAsFile,ignored);fs::remove_all(missingDir.parent_path(),ignored);
  {
    cryo::app::AppState doc(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    cryostudio::WindowDocumentSession docSession;
    check(cryostudio::openWindowDesign(doc,docSession,utf8(file),error)&&!doc.documentDirty(),
          "test 4: an opened file reads clean");
    const std::string firstBytes=read(file);
    doc.setAmbient(305.0,std::nullopt);
    check(doc.documentDirty(),"test 4: an ambient edit reads dirty");
    check(cryostudio::saveWindowDesign(doc,docSession,utf8(saveAsFile),error)&&error.empty(),
          "test 4: Save As to a second path succeeds");
    check(read(file)==firstBytes,"test 4: Save As leaves the first file byte-unchanged");
    check(docSession.activeDocumentPath&&*docSession.activeDocumentPath==utf8(fs::absolute(saveAsFile).lexically_normal()),
          "test 4: after Save As the path is the second file");
    check(!doc.documentDirty(),"test 4: a successful save marks the document saved");
    check(nlohmann::json::parse(read(saveAsFile))["ambient"]["T"]==305.0,"test 4: the second file holds the edit");

    doc.setAmbient(306.0,std::nullopt);
    const auto pathBefore=docSession.activeDocumentPath;
    check(!cryostudio::saveWindowDesign(doc,docSession,utf8(missingDir/"x.design.json"),error)&&!error.empty(),
          "test 4: a save into a missing directory fails with an error");
    check(doc.documentDirty(),"test 4: after the failed save the design stays dirty");
    check(docSession.activeDocumentPath==pathBefore,"test 4: after the failed save the path is unchanged");
    check(!fs::exists(missingDir),"test 4: the failed save creates no directory");
  }
  {
    cryo::app::AppState doc(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    cryostudio::WindowDocumentSession docSession;
    docSession.activeDocumentPath=utf8(saveAsFile);
    doc.setAmbient(310.0,std::nullopt);
    // Separate the mesh and control block allocations to avoid a GCC 16 false positive
    // when it inlines the shared-pointer disposers for the mesh and JSON output adapter.
    std::shared_ptr<const cryo::TriangleMesh> sampleMesh =
        std::make_unique<cryo::TriangleMesh>(cryo::plate::generateSamplePlate());
    doc.setPlateMesh(std::move(sampleMesh),std::string("sample"));
    check(doc.ambient.T==310.0&&doc.plate.mesh!=nullptr&&doc.documentDirty(),"test 4: demo fixture has ambient 310 K and a plate mesh");
    check(!cryostudio::openWindowDemo(doc,docSession,"__no_such_demo__",error)&&
          error=="unknown demo id '__no_such_demo__'"&&doc.ambient.T==310.0&&doc.plate.mesh&&docSession.activeDocumentPath,
          "test 4: an unknown demo id changes nothing");
    check(cryostudio::openWindowDemo(doc,docSession,"r290-chiller-1kw",error)&&error.empty(),"test 4: openWindowDemo succeeds");
    check(!docSession.activeDocumentPath.has_value(),"test 4: after the demo the path is empty");
    check(!doc.documentDirty(),"test 4: after the demo the design is clean");
    check(doc.ambient.T==298.15,"test 4: after the demo ambient.T is 298.15 K");
    check(doc.plate.mesh==nullptr&&doc.plate.rawImport==nullptr,"test 4: after the demo plate.mesh is null");
    check(!doc.nodes.empty()&&!doc.edges.empty(),"test 4: the demo graph is loaded");
    cryo::app::AppState fresh(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    fresh.setGraph(cryo::app::findDemo("r290-chiller-1kw")->nodes,cryo::app::findDemo("r290-chiller-1kw")->edges);
    check(doc.serializeDesign()==fresh.serializeDesign(),"test 4: nothing of the previous design carries over");
  }
  fs::remove(file,ignored);fs::remove(legacyFile,ignored);fs::remove(invalidFile,ignored);fs::remove(saveAsFile,ignored);
  return failures?1:0;
}
