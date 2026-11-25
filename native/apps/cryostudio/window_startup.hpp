#pragma once
#include <functional>
#include <optional>
#include <string>
namespace cryo::app { class AppState; }
namespace cryostudio {
// Session-only destination. Never persisted into the design document.
struct WindowDocumentSession { std::optional<std::string> activeDocumentPath; };
// UTF-8 paths. Failed reads/loads preserve the prior destination; loadDesign owns document adoption.
bool openWindowDesign(cryo::app::AppState&, WindowDocumentSession&, const std::string& path, std::string& error);
// Uses the app's document-preserving writer and atomic replacement. Destination changes only on success.
// E17 1A.2: a successful write also marks the document saved (AppState::markDocumentSaved), so the
// written bytes become the baseline documentDirty() compares against. A failed write changes neither.
bool saveWindowDesign(cryo::app::AppState&, WindowDocumentSession&, const std::string& path, std::string& error);
// E17 1A.2: replace the document with a clean Untitled demo: AppState::newDesign with the native
// interactive defaults, then the demo graph (setGraph), then markDocumentSaved, then clear the
// destination. Nothing of the previous design (ambient, plate, Workshop, backing document) carries
// over. An unknown id fails with "unknown demo id '<id>'" and changes nothing.
bool openWindowDemo(cryo::app::AppState&, WindowDocumentSession&, const std::string& demoId, std::string& error);

// E17 1B.8 ([F] ruling 49: U2, H2). Writing the transient window's draft into the document is a
// user edit and one undo step of its own, with this label, wherever it happens: a Run, and every
// save (Ctrl+S, File > Save, the top-bar Save, Save As, a save from the unsaved-changes prompt,
// all through DocumentPorts::writeDesign).
inline constexpr const char* kTransientDraftStepLabel = "Edit transient settings";
struct TransientDraftStep {
  // The caller's document transaction is open (the frame's: File > Save, the top-bar Save, a Run,
  // a prompt save on a frame whose frame-end commit was skipped because an item was active).
  // False after the frame-end commit (the queued Ctrl+S save). The transaction is open again on
  // return exactly when this is true.
  bool transactionOpen = false;
  // The flush the shell's frame-end commit makes before a marked commit (commitDocumentEditFlushed:
  // publish debounced Workshop route writes). Run only when the open transaction carries a mark.
  std::function<void()> flushBeforeMarkedCommit;
  // Writes the draft into AppState (plate.transient) and advances plateInputRevision.
  std::function<void()> writeDraft;
};
// Commit whatever transaction is open (flushed as the frame-end commit is), so the frame's own
// edits make their step first and never merge with the draft; then begin, mark
// kTransientDraftStepLabel, write the draft, commit: one step when the draft changes the plate,
// none when it does not. Never absorbed without a step, whichever order the caller saves in.
// Then reopen the caller's transaction when it was open. A save made after this call takes the
// state with the draft committed as its save point.
void commitTransientDraftStep(cryo::app::AppState&, const TransientDraftStep&);
} // namespace cryostudio
