// ============================================================================================
// document_session.cpp — see document_session.hpp for the policy.
// ============================================================================================
#include "document_session.hpp"

#include <filesystem>
#include <utility>

namespace cryostudio {

namespace {

std::optional<std::string> currentPathOf(const DocumentPorts& ports) {
  return ports.currentPath ? ports.currentPath() : std::nullopt;
}

void report(const DocumentPorts& ports, const std::string& error, const char* fallback) {
  if (ports.reportError) ports.reportError(error.empty() ? std::string(fallback) : error);
}

}  // namespace

bool DocumentSession::request(PendingAction action, std::string argument) {
  if (pending_.has_value()) return false;
  pending_ = PendingRequest{action, std::move(argument)};
  prompting_ = false;
  return true;
}

ActionOutcome DocumentSession::resolve(const DocumentPorts& ports) {
  if (!pending_.has_value() || prompting_) return ActionOutcome::Idle;
  if (ports.modified && ports.modified()) {
    prompting_ = true;
    return ActionOutcome::Prompted;
  }
  return run(ports);
}

ActionOutcome DocumentSession::answer(PromptChoice choice, const DocumentPorts& ports) {
  if (!pending_.has_value() || !prompting_) return ActionOutcome::Idle;
  prompting_ = false;
  switch (choice) {
    case PromptChoice::Cancel:
      pending_.reset();
      return ActionOutcome::Cancelled;
    case PromptChoice::DontSave:
      return run(ports);
    case PromptChoice::Save:
      if (save(SaveMode::Save, ports) != SaveOutcome::Saved) {
        pending_.reset();
        return ActionOutcome::Cancelled;
      }
      return run(ports);
  }
  pending_.reset();
  return ActionOutcome::Cancelled;
}

SaveOutcome DocumentSession::save(SaveMode mode, const DocumentPorts& ports) {
  const std::optional<std::string> previous = currentPathOf(ports);
  std::optional<std::string> target = previous;
  if (mode == SaveMode::SaveAs || !target.has_value()) {
    target = ports.chooseSavePath ? ports.chooseSavePath(mode) : std::nullopt;
    if (!target.has_value()) return SaveOutcome::Cancelled;
  }
  std::string error;
  if (!ports.writeDesign || !ports.writeDesign(*target, error)) {
    report(ports, error, "design save failed");
    return SaveOutcome::Failed;
  }
  std::optional<std::string> saved = currentPathOf(ports);
  if (!saved.has_value()) saved = target;
  fire(afterDocumentSaved,
       DocumentEvent{mode == SaveMode::SaveAs ? DocumentEventKind::SaveAs : DocumentEventKind::Save,
                     previous, saved});
  return SaveOutcome::Saved;
}

ActionOutcome DocumentSession::run(const DocumentPorts& ports) {
  const PendingRequest request = *pending_;
  pending_.reset();
  prompting_ = false;

  const std::optional<DocumentEventKind> kind = documentEventKind(request.action);
  if (!kind.has_value()) {  // Close: no replace hook
    if (ports.approveClose) ports.approveClose();
    return ActionOutcome::Completed;
  }

  const std::optional<std::string> previous = currentPathOf(ports);
  std::optional<std::string> target;
  if (request.action == PendingAction::Open) {
    target = ports.chooseOpenPath ? ports.chooseOpenPath() : std::nullopt;
    if (!target.has_value()) return ActionOutcome::Cancelled;
  } else if (request.action == PendingAction::OpenRecent) {
    target = request.argument;
  }

  fire(beforeDocumentReplace, DocumentEvent{*kind, previous, target});
  std::string error;
  if (!ports.replaceDocument || !ports.replaceDocument(request, target, error)) {
    report(ports, error, "the design could not be replaced");
    return ActionOutcome::Failed;
  }
  fire(afterDocumentReplaced, DocumentEvent{*kind, previous, currentPathOf(ports)});
  return ActionOutcome::Completed;
}

void DocumentSession::fire(const std::vector<DocumentHook>& hooks,
                           const DocumentEvent& event) const {
  // Iterate a copy: a hook may register another hook in the same list while it runs (the new
  // hook runs from the next event on).
  const std::vector<DocumentHook> snapshot = hooks;
  for (const DocumentHook& hook : snapshot) {
    if (hook) hook(event);
  }
}

std::optional<DocumentEventKind> documentEventKind(PendingAction action) {
  switch (action) {
    case PendingAction::Open: return DocumentEventKind::Open;
    case PendingAction::OpenRecent: return DocumentEventKind::OpenRecent;
    case PendingAction::New: return DocumentEventKind::New;
    case PendingAction::LoadDemo: return DocumentEventKind::LoadDemo;
    case PendingAction::Recover: return DocumentEventKind::Recover;
    case PendingAction::Close: break;
  }
  return std::nullopt;
}

std::string documentDisplayName(const std::optional<std::string>& path) {
  if (!path.has_value() || path->empty()) return "Untitled";
  const std::filesystem::path native(std::u8string(path->begin(), path->end()));
  const std::u8string name = native.filename().u8string();
  if (name.empty()) return "Untitled";
  return std::string(name.begin(), name.end());
}

std::string formatWindowTitle(const std::optional<std::string>& documentPath, bool modified,
                              const std::optional<std::string>& recoveredFrom) {
  std::string title;
  if (documentPath.has_value() && !documentPath->empty()) {
    title = documentDisplayName(documentPath);
  } else if (recoveredFrom.has_value() && !recoveredFrom->empty()) {
    title = documentDisplayName(recoveredFrom) + " (recovered)";
  } else {
    title = "Untitled";
  }
  if (modified) title += '*';
  title += " - Cryo Studio";
  return title;
}

}  // namespace cryostudio
