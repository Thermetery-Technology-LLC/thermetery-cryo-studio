// Native document and workspace chrome. The shell owns every document and job operation.
#pragma once

#include <functional>
#include <string>

#include "cryo/app/app_state.hpp"

namespace cryostudio::ui {

struct ChromeState {
  std::string loadError;
  double loadErrorUntil{0.0};
  std::string undoNotice;
  double undoNoticeUntil{0.0};
};

struct WorkspaceRunRequest {
  cryo::app::EngineJobKind kind;
  cryo::app::AppView origin;

  bool keepWorkspaceOnCycleCompletion() const { return origin == cryo::app::AppView::Platelab; }
};

struct ChromeActions {
  std::function<void()> onRunCycle;
  std::function<void()> onRunPlate;
  std::function<void()> onCancelPlate;
  std::function<void()> onSaveDesign;
  std::function<void()> onLoadDesign;
  std::function<void(const std::string& demoId)> onLoadDemo;
  std::function<void()> onNewDesign;
  std::function<void()> onSaveDesignAs;
  std::function<void(const std::string& path)> onOpenRecent;
  std::string documentName;
  bool modified{false};
  bool documentBusy{false};
  bool solverBusy{false};
};

void drawTopBar(cryo::app::AppState& app, const ChromeActions& actions);
void drawStatusBar(cryo::app::AppState& app, ChromeState& chrome);

}  // namespace cryostudio::ui
