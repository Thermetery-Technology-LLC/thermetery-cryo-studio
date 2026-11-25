#include "window_startup.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/app/project_file_io.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <exception>
namespace cryostudio {
namespace {
std::filesystem::path nativePath(const std::string& path) {
  return std::filesystem::path(std::u8string(path.begin(),path.end()));
}
std::string destination(const std::string& path) {
  const auto bytes=std::filesystem::absolute(nativePath(path)).lexically_normal().u8string();
  return std::string(bytes.begin(),bytes.end());
}
}
bool openWindowDesign(cryo::app::AppState& app,WindowDocumentSession& session,
                      const std::string& path,std::string& error) {
  try {
    const auto fullPath=destination(path);
    std::ifstream file(nativePath(fullPath),std::ios::binary);
    if(!file){error="cannot open design file: "+path;return false;}
    std::ostringstream bytes;bytes<<file.rdbuf();
    if(file.bad() || bytes.bad()){error="cannot read design file: "+path;return false;}
    const auto loaded=app.loadDesign(bytes.str());
    if(!loaded.ok){error="design load: "+loaded.error;return false;}
    session.activeDocumentPath=fullPath;error.clear();return true;
  } catch(const std::exception& e) {error="design open: "+std::string(e.what());return false;}
}
bool saveWindowDesign(cryo::app::AppState& app,WindowDocumentSession& session,
                      const std::string& path,std::string& error) {
  try {
    const auto fullPath=destination(path);
    if(!cryo::app::saveDesignFileAtomic(app,fullPath,error))return false;
    app.markDocumentSaved();
    session.activeDocumentPath=fullPath;error.clear();return true;
  } catch(const std::exception& e) {error="design save: "+std::string(e.what());return false;}
}
bool openWindowDemo(cryo::app::AppState& app,WindowDocumentSession& session,
                    const std::string& demoId,std::string& error) {
  const cryo::app::DemoDesign* demo=cryo::app::findDemo(demoId);
  if(demo==nullptr){error="unknown demo id '"+demoId+"'";return false;}
  app.newDesign(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  app.setGraph(demo->nodes,demo->edges);  // copies: the demo designs are canonical singletons
  app.markDocumentSaved();
  session.activeDocumentPath.reset();error.clear();return true;
}
void commitTransientDraftStep(cryo::app::AppState& app, const TransientDraftStep& step) {
  if (app.hasPendingUserEdit() && step.flushBeforeMarkedCommit) step.flushBeforeMarkedCommit();
  (void)app.commitDocumentEdit();  // nothing open (Ctrl+S): does nothing
  app.beginDocumentEdit();
  app.markUserEdit(kTransientDraftStepLabel);
  if (step.writeDraft) step.writeDraft();
  (void)app.commitDocumentEdit();
  if (step.transactionOpen) app.beginDocumentEdit();
}
} // namespace cryostudio
