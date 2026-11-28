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
namespace draftstep {
// E17 1B.8 ([F] ruling 49: U2, H2): a save with a pending transient draft makes the same one
// "Edit transient settings" step whatever order the shell saves in. The shell's draft is
// emulated here by writeDraft: plate.transient takes the draft, plateInputRevision advances
// (commitTransientDraft). Fixture and frame order as the review's probe5.
namespace fs=std::filesystem;
constexpr double kSavedDuration=12.5;
// Where the save runs against the frame's document transaction (window_app.cpp buildUi).
enum class Order {
  CtrlS,          // queued: after the frame-end commit, no transaction open
  Immediate,      // File > Save, the top-bar Save, Save As, a Run: inside the frame's transaction
  SameFrameMove,  // the move and the immediate save in one frame's transaction
};
const char* name(Order o){
  switch(o){case Order::CtrlS:return "Ctrl+S";case Order::Immediate:return "File > Save";
            case Order::SameFrameMove:return "move and File > Save in one frame";}
  return "?";
}
std::string fixture(){
  return read(fs::path(__FILE__).parent_path()/".."/".."/".."/"tests"/"fixtures"/
              "native-workshop-edited-precision.design.json");
}
void report(bool ok,Order o,const std::string& what){
  if(!ok){++failures;std::cerr<<"FAIL: 1B.8 ["<<name(o)<<"] "<<what<<'\n';}
}
bool hasSavedTransient(const cryo::app::AppState& app){
  return app.plate.transient.has_value()&&app.plate.transient->durationS==kSavedDuration;
}
// The shell's writeDesign with a pending draft: the draft's step, then the write.
bool saveWithDraft(cryo::app::AppState& app,cryostudio::WindowDocumentSession& session,
                   const fs::path& file,bool transactionOpen,int& flushes){
  cryostudio::TransientDraftStep step;
  step.transactionOpen=transactionOpen;
  step.flushBeforeMarkedCommit=[&flushes](){++flushes;};
  step.writeDraft=[&app](){
    cryo::app::PlateTransientConfig draft;
    draft.durationS=kSavedDuration;draft.dtMaxS=0.05;
    app.plate.transient=draft;app.markPlateInputChanged();
  };
  cryostudio::commitTransientDraftStep(app,step);
  std::string error;
  return cryostudio::saveWindowDesign(app,session,utf8(file),error);
}
void saveOrder(Order order){
  const fs::path file=fs::temp_directory_path()/"cryo-window-1b8-draft-step.design.json";
  cryo::app::AppState app;
  const auto loaded=app.loadDesign(fixture());
  report(loaded.ok,order,"the fixture loads");
  if(!loaded.ok) return;
  report(!app.plate.transient.has_value(),order,"the fixture has no transient settings");
  cryostudio::WindowDocumentSession session;
  const std::string movedId=app.nodes.at(0).id;
  const cryo::app::Vec2 from=app.nodes.at(0).position;
  const cryo::app::Vec2 to{from.x+30.0,from.y};
  auto position=[&app,&movedId](){
    for(const auto& n:app.nodes) if(n.id==movedId) return n.position;
    return cryo::app::Vec2{};
  };
  int flushes=0;

  if(order!=Order::SameFrameMove){
    app.beginDocumentEdit();            // frame 1: a Builder move, one step
    app.moveNode(movedId,to);
    report(app.commitDocumentEdit(),order,"the move is one step");
  }
  const std::string moveLabel=order==Order::SameFrameMove?std::string():app.undoLabel();
  app.beginDocumentEdit();              // frame 2: the save
  bool saved=false;
  switch(order){
    case Order::CtrlS:
      (void)app.commitDocumentEdit();   // the frame-end commit runs before the queued save
      saved=saveWithDraft(app,session,file,false,flushes);
      break;
    case Order::Immediate:
      saved=saveWithDraft(app,session,file,true,flushes);
      (void)app.commitDocumentEdit();   // the frame-end commit after the immediate save
      break;
    case Order::SameFrameMove:
      app.moveNode(movedId,to);
      saved=saveWithDraft(app,session,file,true,flushes);
      report(flushes==1,order,"the marked move's commit is flushed first, as at the frame end");
      report(!app.hasPendingUserEdit(),order,"the reopened transaction carries no mark");
      (void)app.commitDocumentEdit();
      break;
  }
  report(saved,order,"the save writes");
  const std::string bytes=read(file);
  report(bytes.find("\"transient\"")!=std::string::npos,order,"the saved file has the transient settings");
  report(app.undoLabel()==cryostudio::kTransientDraftStepLabel,order,
         "the top undo step is 'Edit transient settings', got '"+app.undoLabel()+"'");
  report(app.editHistoryStats().undoDepth==2,order,"two steps: the move and the draft's commit");
  report(!app.documentDirty(),order,"the design reads clean after the save");

  // Undo once: the transient settings step goes, the move stays.
  app.beginDocumentEdit();
  const auto u1=app.undoEdit();
  report(u1.label==cryostudio::kTransientDraftStepLabel,order,"the first undo is the draft's step");
  report(!app.plate.transient.has_value(),order,"the first undo removes the transient settings");
  report(position().x==to.x,order,"the first undo keeps the move");
  report(app.documentDirty(),order,"undone past the save point, the design reads modified");
  report(app.undoLabel()!=cryostudio::kTransientDraftStepLabel&&!app.undoLabel().empty(),order,
         "the move is the next step to undo");
  if(order!=Order::SameFrameMove) report(app.undoLabel()==moveLabel,order,"the move keeps its label");
  // Redo: both back, clean again.
  app.beginDocumentEdit();
  const auto r1=app.redoEdit();
  report(r1.label==cryostudio::kTransientDraftStepLabel&&hasSavedTransient(app)&&position().x==to.x,
         order,"redo puts the transient settings back with the move");
  report(!app.documentDirty(),order,"redo returns to the save point");
  // Two undos: both undone. The move's own undo never touches the transient settings.
  app.beginDocumentEdit();
  (void)app.undoEdit();
  app.beginDocumentEdit();
  const bool transientBeforeMoveUndo=app.plate.transient.has_value();
  const auto u2=app.undoEdit();
  report(!u2.plateChanged,order,"the move's undo is layout only (plateChanged false)");
  report(app.plate.transient.has_value()==transientBeforeMoveUndo&&!app.plate.transient.has_value(),
         order,"two undos remove both, the move's undo leaves transient as it was");
  report(position().x==from.x,order,"the second undo removes the move");
  report(!app.canUndo(),order,"nothing else to undo");
  // Redo the move alone: still no transient settings; redo again: back to the save point.
  app.beginDocumentEdit();
  const auto r2=app.redoEdit();
  report(!r2.plateChanged&&!app.plate.transient.has_value()&&position().x==to.x,order,
         "redoing the move alone brings no transient settings");
  app.beginDocumentEdit();
  (void)app.redoEdit();
  report(hasSavedTransient(app)&&!app.documentDirty(),order,"both redone: the save point again");
  std::error_code ignored;fs::remove(file,ignored);
}
// The review's probe5, with the shell's save now made through commitTransientDraftStep: frame
// 1 moves a part, frame 2 commits empty and then saves (Ctrl+S), frame 3 undoes once. Before
// 1B.8 that undo was the move's and it dropped the saved transient settings (plateChanged=1,
// transient ABSENT, the next save without them).
void probe5Regression(){
  const fs::path file=fs::temp_directory_path()/"cryo-window-1b8-probe5.design.json";
  cryo::app::AppState s;
  if(!s.loadDesign(fixture()).ok){report(false,Order::CtrlS,"probe5: fixture loads");return;}
  cryostudio::WindowDocumentSession session;
  s.beginDocumentEdit();
  s.moveNode(s.nodes[0].id,cryo::app::Vec2{s.nodes[0].position.x+30,s.nodes[0].position.y});
  report(s.commitDocumentEdit(),Order::CtrlS,"probe5: frame 1 move pushed");
  const std::string moveLabel=s.undoLabel();
  s.beginDocumentEdit();
  (void)s.commitDocumentEdit();
  int flushes=0;
  report(saveWithDraft(s,session,file,false,flushes),Order::CtrlS,"probe5: save writes");
  s.beginDocumentEdit();
  const cryo::app::RestoreReport u=s.undoEdit();
  report(u.label!=moveLabel,Order::CtrlS,"probe5: the undo after Ctrl+S is not the move's");
  report(u.label==cryostudio::kTransientDraftStepLabel&&u.plateChanged,Order::CtrlS,
         "probe5: the undo after Ctrl+S is the transient settings step");
  s.beginDocumentEdit();
  (void)s.redoEdit();
  report(hasSavedTransient(s),Order::CtrlS,"probe5: redo restores the saved transient settings");
  report(s.serializeDesign().find("\"transient\"")!=std::string::npos,Order::CtrlS,
         "probe5: a save after redo keeps the transient settings");
  std::error_code ignored;fs::remove(file,ignored);
}
// A draft that writes no change makes no step, in either order.
void unchangedDraftMakesNoStep(){
  for(const bool open:{false,true}){
    cryo::app::AppState app;
    if(!app.loadDesign(fixture()).ok){report(false,Order::Immediate,"no-op: fixture loads");return;}
    app.beginDocumentEdit();
    if(!open) (void)app.commitDocumentEdit();
    cryostudio::TransientDraftStep step;
    step.transactionOpen=open;
    step.writeDraft=[&app](){app.markPlateInputChanged();};
    cryostudio::commitTransientDraftStep(app,step);
    (void)app.commitDocumentEdit();
    report(!app.canUndo(),open?Order::Immediate:Order::CtrlS,"a draft that changes nothing makes no step");
  }
}
void run(){
  saveOrder(Order::CtrlS);
  saveOrder(Order::Immediate);
  saveOrder(Order::SameFrameMove);
  probe5Regression();
  unchangedDraftMakesNoStep();
}
}  // namespace draftstep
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
  draftstep::run();
  fs::remove(file,ignored);fs::remove(legacyFile,ignored);fs::remove(invalidFile,ignored);fs::remove(saveAsFile,ignored);
  return failures?1:0;
}
