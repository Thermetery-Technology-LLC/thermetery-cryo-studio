// ============================================================================================
// document_session.hpp — the native shell's document policy (E17 1A, spec 1A "Shell control
// flow" and "Document lifecycle hooks"). No ImGui, no Vulkan, no AppState: the shell supplies
// every effect through DocumentPorts, so the whole policy runs in a plain ctest
// (cryostudio::document_session).
//
// Deferred actions. Every replace or close is queued with request() and acted on a later frame
// by resolve(), the Ctrl+S deferral (ClearActiveID, then act next frame) applied to all of them.
// A clean design runs the action at once; a modified one opens the "Save changes?" prompt, and
// answer() takes the user's Save / Don't Save / Cancel. Save on an Untitled design asks for a
// path; a cancelled dialog or a failed write cancels the action. Only one request is held at a
// time: a second request (a second click on X, say) while one is pending or the prompt is open
// is ignored.
//
// Lifecycle hooks (owned by 1A; other specs register here instead of adding their own paths).
// Every replace (Open, Open Recent, New, demo, Recover) runs, in order: the prompt,
// beforeDocumentReplace, the AppState replace (DocumentPorts::replaceDocument), then
// afterDocumentReplaced. Every successful Save or Save As runs afterDocumentSaved after the write,
// which marks the document saved. A cancelled prompt or dialog runs no hook. A failed replace runs
// the before hooks only, so before hooks must leave the current design valid. A failed save runs
// none. Close and Exit run no replace hook. A hook may register further hooks while it runs; they
// take effect from the next event. Hooks run in registration order; the shell registers
// flushWorkshopWrites as the first before hook. 1B clears its history in the replace path, 2E
// registers its sweep cancel and sidecar handlers, 2F resets its Plate Lab UI fields, 1C may
// register too.
//
// The shell also owns a list of recently opened and saved paths, persisted separately from designs.
// ============================================================================================
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// <windows.h> (winspool.h) defines DocumentEvent as a macro for DocumentEventA/W. A translation
// unit that includes windows.h before this header keeps the name this way; one that includes it
// after must #undef DocumentEvent itself (window_app.cpp does, after glfw3native.h).
#ifdef DocumentEvent
#undef DocumentEvent
#endif

namespace cryostudio {

/// Resolve the window session's state root. A frame-limited run needs an explicit override.
/// Empty means disabled. Creates nothing; an override is returned as given. Off Windows the
/// default is an absolute $XDG_STATE_HOME/CryoStudio, else an absolute $HOME/.local/state/CryoStudio
/// (a relative value of either variable is ignored). 1A.4's autosave folder, lock and recovery
/// scan live under this folder.
std::filesystem::path resolveStateDirectory(const std::string& overridePath, bool frameLimited);

/// The ten newest interactive document paths. An empty state directory disables the list.
/// recent.json is a bare JSON array of absolute UTF-8 paths, newest first. Reading it never
/// throws and never blocks: only a regular file is opened, a partly valid list keeps its valid
/// entries, and an unparseable file gives an empty list that the next record replaces. recent.json
/// is written only when the path is absent or a regular file; a directory, FIFO or other object
/// there is left alone and the list lives in memory for the session.
class RecentFiles {
 public:
  void load(const std::filesystem::path& stateDirectory);
  const std::vector<std::string>& paths() const { return paths_; }
  bool record(const std::string& path, std::string& error);
  /// Forget a case-matched entry only when its target is confirmed missing.
  bool removeMissing(const std::string& path, std::string& error);
  /// True only when a status check confirms `path` is absent (not on a permission error).
  static bool targetMissing(const std::string& path);

 private:
  bool persist(std::string& error) const;

  std::filesystem::path file_;
  std::vector<std::string> paths_;
  // load() found recent.json unreadable (or not a regular file): never replace it this session.
  bool keepFile_{false};
};

/// A deferred document action. Close covers the window's X, Alt+F4 and File > Exit.
enum class PendingAction { Close, Open, OpenRecent, New, LoadDemo, Recover };

/// What a lifecycle hook is told happened. The replace kinds mirror PendingAction (Close fires no
/// hook); Save and SaveAs are the two save commands.
enum class DocumentEventKind { Open, OpenRecent, New, LoadDemo, Recover, Save, SaveAs };

/// Passed to every lifecycle hook. Paths are the shell's UTF-8 destination paths; nullopt means
/// Untitled. In beforeDocumentReplace, newPath is the file about to be opened (Open and Open
/// Recent) or nullopt (New, demo, Recover). In afterDocumentReplaced and afterDocumentSaved it is
/// the destination after the operation. Save As carries both the old and the new path.
struct DocumentEvent {
  DocumentEventKind kind{DocumentEventKind::Open};
  std::optional<std::string> previousPath;
  std::optional<std::string> newPath;
};

using DocumentHook = std::function<void(const DocumentEvent&)>;

/// One queued action. `argument` is the path for OpenRecent, the demo id for LoadDemo, the
/// recovery session for Recover (1A.4), and empty otherwise.
struct PendingRequest {
  PendingAction action{PendingAction::Close};
  std::string argument;
};

enum class PromptChoice { Save, DontSave, Cancel };
enum class SaveMode { Save, SaveAs };
enum class SaveOutcome { Saved, Cancelled, Failed };

enum class ActionOutcome {
  Idle,       ///< nothing to act on: no request, or the prompt is still waiting for an answer
  Prompted,   ///< the design is modified; the prompt is now open
  Completed,  ///< the action ran: the replace succeeded, or Close was approved
  Cancelled,  ///< prompt Cancel, a cancelled dialog, or a save that did not complete
  Failed,     ///< the replace itself failed (before hooks ran, after hooks did not)
};

/// The shell's effects. Every member may be empty in a test; an empty port behaves as the
/// "nothing happened" answer (no path, not modified, a failed write or replace).
struct DocumentPorts {
  /// The current destination (WindowDocumentSession::activeDocumentPath).
  std::function<std::optional<std::string>()> currentPath;
  /// The exact modified state: AppState::documentDirty() or a pending transient draft.
  std::function<bool()> modified;
  /// The save dialog. Called for Save As, and for Save on an Untitled design. nullopt = cancelled.
  std::function<std::optional<std::string>(SaveMode)> chooseSavePath;
  /// Write the design to `path` (and mark it saved). false + `error` on failure.
  std::function<bool(const std::string& path, std::string& error)> writeDesign;
  /// Open's file dialog, run after the prompt. nullopt = cancelled (no hook runs).
  std::function<std::optional<std::string>()> chooseOpenPath;
  /// The AppState replace for Open, OpenRecent (`path` set), New, LoadDemo and Recover (`path`
  /// nullopt). false + `error` on failure, with the current design left in place.
  std::function<bool(const PendingRequest& request, const std::optional<std::string>& path,
                     std::string& error)>
      replaceDocument;
  /// Close was approved (clean, saved, or Don't Save): the shell leaves its main loop.
  std::function<void()> approveClose;
  /// Show a failed save or replace to the user.
  std::function<void(const std::string& error)> reportError;
};

class DocumentSession {
 public:
  /// The three lifecycle hook lists, run in registration order.
  std::vector<DocumentHook> beforeDocumentReplace;
  std::vector<DocumentHook> afterDocumentReplaced;
  std::vector<DocumentHook> afterDocumentSaved;

  /// Queue an action. Returns false, and changes nothing, while another request is pending or
  /// the prompt is open.
  bool request(PendingAction action, std::string argument = {});
  /// Queue Open Recent for `path`, unless its file is gone: then the entry is dropped from
  /// `recent`, the error goes to ports.reportError, nothing is queued, no prompt opens and no
  /// hook runs. Returns true only when the request was queued. `path` is a copy on purpose: the
  /// caller may hand in a reference into recent.paths(), which this call can erase from.
  bool requestOpenRecent(std::string path, RecentFiles& recent, const DocumentPorts& ports);

  /// True while a request is queued or the prompt is open.
  bool busy() const { return pending_.has_value(); }
  bool promptOpen() const { return prompting_; }
  const std::optional<PendingRequest>& pending() const { return pending_; }

  /// Act on the queued request: run it when the design is clean, else open the prompt.
  ActionOutcome resolve(const DocumentPorts& ports);
  /// The prompt's answer. Save runs save(SaveMode::Save) first and runs the action only when
  /// it saved; Don't Save runs the action; Cancel drops it.
  ActionOutcome answer(PromptChoice choice, const DocumentPorts& ports);
  /// Save or Save As. Fires afterDocumentSaved once on success. Also used by Ctrl+S, the menu
  /// and the top bar, so every save reaches the hooks.
  SaveOutcome save(SaveMode mode, const DocumentPorts& ports);

 private:
  ActionOutcome run(const DocumentPorts& ports);
  void fire(const std::vector<DocumentHook>& hooks, const DocumentEvent& event) const;

  std::optional<PendingRequest> pending_;
  bool prompting_{false};
};

/// The hook kind of a replace action; nullopt for Close.
std::optional<DocumentEventKind> documentEventKind(PendingAction action);

/// The file name of a UTF-8 path, or "Untitled" when there is none.
std::string documentDisplayName(const std::optional<std::string>& path);

/// The window title: '<file>', 'Untitled' or '<file> (recovered)', then '*' while modified, then
/// ' - Cryo Studio'. `recoveredFrom` (1A.4) is the original path of a recovered, still Untitled
/// design; it is used only when `documentPath` is empty.
std::string formatWindowTitle(const std::optional<std::string>& documentPath, bool modified,
                              const std::optional<std::string>& recoveredFrom = std::nullopt);

}  // namespace cryostudio
