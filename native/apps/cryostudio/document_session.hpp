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
//
// Autosave and recovery (E17 1A.4, spec 1A "Autosave and recovery", D-E17-1, D-E17-12). Also
// ImGui-free and AppState-free: AutosaveSession takes the shell's clock, the exact modified state,
// the document key and the serializer as values and callbacks. See the block above
// AutosaveSession for the files, the lock, the writer and the scan.
//
// The shell's two autosave bindings (E17 1A.8) are the exception: tickWindowAutosave and
// recoverWindowAutosave, at the end of this header, take the AppState and the window's document
// session, so that the document session test runs them with a real AppState. They still need no
// ImGui; the shell passes its clock and its two hold-back reasons in.
// ============================================================================================
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// <windows.h> (winspool.h) defines DocumentEvent as a macro for DocumentEventA/W. A translation
// unit that includes windows.h before this header keeps the name this way; one that includes it
// after must #undef DocumentEvent itself (window_app.cpp does, after glfw3native.h).
#ifdef DocumentEvent
#undef DocumentEvent
#endif

namespace cryo::app {
class AppState;
}

namespace cryostudio {

struct WindowDocumentSession;  // window_startup.hpp

/// Resolve the window session's state root. A frame-limited run needs an explicit override.
/// Empty means disabled. Creates nothing; an override is returned as given. Off Windows the
/// default is an absolute $XDG_STATE_HOME/CryoStudio, else an absolute $HOME/.local/state/CryoStudio
/// (a relative value of either variable is ignored). 1A.4's autosave folder, lock and recovery
/// scan live under this folder.
std::filesystem::path resolveStateDirectory(const std::string& overridePath, bool frameLimited);

// The device UUID is a machine preference outside the design. Empty selects Automatic.
std::string loadComputeDeviceId(const std::filesystem::path& stateDirectory);
bool saveComputeDeviceId(const std::filesystem::path& stateDirectory, const std::string& id,
                         std::string& error);

/// The crash recovery option (E17 1A.9, [F] ruling 61): <state>/crash-recovery.txt holds "off" or
/// "on". An app setting, like the compute device: not in the design file, not in the document
/// key, not undoable, and changing it never makes a design modified. Absent, unreadable, too long
/// or any other content reads as on, which is the default. An empty state directory reads as on
/// and saves nothing (a frame-limited run without --state-dir has no autosave anyway). The save
/// creates a missing state folder (owner-only on POSIX, as the recent list's).
bool loadCrashRecoverySetting(const std::filesystem::path& stateDirectory);
bool saveCrashRecoverySetting(const std::filesystem::path& stateDirectory, bool on,
                              std::string& error);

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

// ============================================================================================
// Autosave and recovery (E17 1A.4).
//
// Files. Everything lives in <state>/autosave, where <state> is resolveStateDirectory(): an empty
// state directory turns autosave and recovery off. A session's id is "<pid>-<start time in ms>",
// and its files are session-<id>.autosave.cryostudio.json (an ordinary v5 design),
// session-<id>.meta.json ({originalPath, savedAt}) and session-<id>.lock.
//
// Lock. A session takes its lock when it starts and holds it for its whole life (D-E17-12): on
// Windows CreateFileW with share mode 0 and a non-inheritable handle, on POSIX an exclusive
// non-blocking flock on a descriptor opened with O_CLOEXEC (so no child process keeps it). If the
// lock cannot be taken, autosave and recovery are off for the session and start() reports why
// (the shell shows one banner). On POSIX a starting session creates and locks its lock file as
// starting-<id>.lock, which the scan never reads as a session file, and once the flock is held
// links it to session-<id>.lock and removes the starting name (E17 1A.8). The link keeps the
// inode and the flock belongs to the open file, so the session name never exists unlocked and a
// scan by another instance cannot take or remove a fresh lock; and link, unlike rename, fails
// when the session name exists, so a held lock of the same id is never replaced (the start then
// reports the lock as held). rename is used only on a filesystem without hard links. A
// starting-<id>.lock left by a crash before its name was removed is deleted by a later scan once
// it is kStartingLeftoverSeconds old and its flock can be taken; a younger one, or one whose
// flock is held, is left alone. Windows creates and locks in one CreateFileW call and uses the
// session name directly.
//
// Scheduler. tick() runs on the UI thread every frame. An autosave fires only when it is due
// (interval max(60 s, 50 x the last serialize time), D-E17-1), no item is active, no write is
// queued or in flight, the design is modified (its document key differs from the key at the last
// save or load) and the key differs from the one the last autosave wrote. A due check that finds
// the design not modified (an undo back to the saved state) while this session has an autosave
// on disk deletes that autosave and then its meta, and forgets the last key, so a crash then
// offers nothing and the next modified state is written again, even one equal to the deleted
// autosave (E17 1A.8). It never runs while a write is queued or in flight (that check is Busy
// first) and never waits for one. A recovered design reads modified until it is saved, so its
// adopted autosave is not deleted this way. The serialize runs on
// the UI thread through the callback (AppState::serializeDesignCopy, never serializeDesign, [F]
// rulings 36, 49, 50) and is timed there; one worker thread writes the autosave and then the meta
// with writeProjectFileAtomic. An autosave calls neither markDocumentSaved nor
// markDocumentUnsaved, fires no lifecycle hook and never touches a .cryoruns sidecar: this class
// knows nothing of DocumentSession or of the history.
//
// Delete order. discardOwnAutosave() (Save, Don't Save, a replace) drops a queued write, waits
// for the one in flight, then deletes the autosave and then the meta. finish() (a clean exit) does
// the same and then releases and deletes the lock. The lock outlives a mid-session delete because
// D-E17-12 holds it for the life of the session ([F] ruling 59 (b)).
//
// The crash recovery option (E17 1A.9, [F] ruling 61). With the option off the session has no
// file in the autosave folder at all, so a crash, a kill or a power cut leaves nothing of it. A
// session started with the option off knows its folder and its id but creates nothing: no folder,
// no lock, no starting lock, no autosave, no meta. It can still scan an existing folder and handle
// what crashed sessions left (Recover, Discard, Later); a missing folder is not created. Its tick
// writes, serializes and keys nothing and returns Off. setCrashRecovery(false) in a running session
// drops the queued write, waits for the one in flight, stops the writer and deletes the autosave,
// then the meta, then the lock (finish()'s order, delete hook steps 1, 2, 3). Held candidates and
// every file of another session are not touched. A delete that fails (on Windows another program
// can hold a file open) is tried again at later ticks, at most once per kRecheckSeconds, and once
// more at finish(); until then ownFilesMayRemain() is true. The lock is released and deleted only
// once the autosave and the meta are gone, so no other instance offers what is left while this
// session runs. setCrashRecovery(true) does what start() does with the option on (the folder, the
// lock under the same id) and the first autosave is due kFloorSeconds after the switch. While the
// option is on the lock means what it meant before.
//
// Scan. scan() looks at every other session in the folder. A session whose lock is held by a live
// process (or cannot be opened for any reason: its state is unknown) is never touched. Otherwise
// this session takes that lock (creating the file when it is missing): a session whose autosave
// and meta both exist becomes a candidate and its lock stays held until Recover, Discard or Later;
// any other files of that session, and the .cryo-tmp-* leftovers of every session whose lock was
// taken, are deleted. Only names this code writes are ever deleted; anything else in the folder,
// and anything that is not a regular file, is left alone. Nothing here throws: a damaged folder
// gives no candidates and never blocks startup, and one entry whose name cannot be converted is
// skipped without hiding the others (E17 1A.8).
// ============================================================================================

/// The file names of one session, inside <state>/autosave.
std::string autosaveFileName(const std::string& sessionId);
std::string autosaveMetaFileName(const std::string& sessionId);
std::string autosaveLockFileName(const std::string& sessionId);
/// starting-<id>.lock: the name a POSIX session creates and locks its lock file under before it
/// links it to autosaveLockFileName (E17 1A.8). Not a session file: the scan never offers it.
std::string autosaveStartingLockFileName(const std::string& sessionId);

/// max(60 s, 50 x serializeSeconds) (D-E17-1, [F] ruling 1).
double autosaveIntervalSeconds(double serializeSeconds);

/// session-<id>.meta.json. originalPath is the UTF-8 path the design was opened from or saved to
/// (or the original of a recovered design); nullopt for an Untitled design. savedAt is UTC,
/// "YYYY-MM-DDTHH:MM:SSZ".
struct AutosaveMeta {
  std::optional<std::string> originalPath;
  std::string savedAt;
};
std::string autosaveMetaJson(const AutosaveMeta& meta);
/// nullopt when the bytes are not a JSON object; a missing or non-string field reads as absent.
std::optional<AutosaveMeta> parseAutosaveMeta(const std::string& bytes);

/// A crashed session the scan offers; its lock is held by the scanning AutosaveSession.
struct RecoveryCandidate {
  std::string sessionId;
  std::optional<std::string> originalPath;  ///< from the meta; nullopt when Untitled or unreadable
  std::string savedAt;                      ///< from the meta; empty when unreadable
};

/// What one tick() did. Only Queued serialized anything.
enum class AutosaveTickResult {
  Disabled,   ///< no state directory, the lock failed, or finish() ran
  Off,        ///< the crash recovery option is off (E17 1A.9): nothing written, serialized or keyed
  NotDue,     ///< the interval (or the 1 s recheck after an idle check) has not elapsed
  Busy,       ///< an item is active, or a write is queued or in flight
  Clean,      ///< the design is not modified
  Unchanged,  ///< modified, but the key is the one the last autosave wrote
  Queued,     ///< serialized on this thread and handed to the writer
  Failed,     ///< the serialize threw; nothing was queued
};

/// The shell's inputs to one tick(). The callbacks run on the calling (UI) thread, and only when
/// they are needed: modified when the tick is due and nothing is busy, documentKey when modified,
/// serialize when the key changed.
struct AutosaveTickInputs {
  double now{0.0};          ///< seconds on the shell's clock (ImGui::GetTime)
  bool itemActive{false};   ///< ImGui::IsAnyItemActive(), or a gesture whose edit is still open
  std::function<bool()> modified;             ///< AppState::documentDirty()
  std::function<std::string()> documentKey;   ///< AppState::documentKey()
  std::function<std::string()> serialize;     ///< AppState::serializeDesignCopy()
  std::optional<std::string> originalPath;    ///< written to the meta
};

/// One finished write, for the shell's log line.
struct AutosaveWriteReport {
  bool ok{false};
  std::size_t bytes{0};
  double serializeMs{0.0};   ///< the UI-thread serializeDesignCopy time
  double writeMs{0.0};       ///< the worker's autosave + meta write time
  double intervalSeconds{0.0};  ///< the interval to the next autosave that this serialize set
  std::string error;
};

class AutosaveSession {
 public:
  static constexpr double kFloorSeconds = 60.0;
  static constexpr double kSerializeFactor = 50.0;
  /// After a due check that found nothing to write, the next check waits this long, so the
  /// document key is not recomputed every frame.
  static constexpr double kRecheckSeconds = 1.0;
  /// A starting-<id>.lock at least this old whose flock can be taken is a crash's leftover, and
  /// the scan deletes it (POSIX). Creating and renaming it takes microseconds.
  static constexpr double kStartingLeftoverSeconds = 60.0;
  /// The steps setDeleteHookForTest reports: this session's autosave, its meta, its lock.
  static constexpr int kDeletedAutosave = 1;
  static constexpr int kDeletedMeta = 2;
  static constexpr int kDeletedLock = 3;

  AutosaveSession();
  /// Stops the writer (a queued write is dropped, one in flight finishes) and closes every lock
  /// handle WITHOUT deleting anything: what a crash leaves, so an unclean exit stays recoverable.
  ~AutosaveSession();
  AutosaveSession(const AutosaveSession&) = delete;
  AutosaveSession& operator=(const AutosaveSession&) = delete;

  /// Start under `stateDirectory`. Empty: autosave and recovery stay off and the call succeeds.
  /// With `crashRecovery` false (E17 1A.9) the session takes its id and knows <state>/autosave,
  /// creates nothing and succeeds; scan() still works on an existing folder. Otherwise creates
  /// <state>/autosave (owner-only on POSIX when created), takes this session's lock and starts the
  /// writer; the first autosave is due kFloorSeconds after `now`. False, with `error`, when the
  /// folder or the lock cannot be made: autosave and recovery are off for the session. Never
  /// throws.
  bool start(const std::filesystem::path& stateDirectory, double now, std::string& error,
             bool crashRecovery = true);
  /// True while the session writes: it holds its lock and autosaves.
  bool enabled() const;
  /// The crash recovery option as this session has it (E17 1A.9). True unless started or
  /// switched off; a failed switch on leaves it true and enabled() false.
  bool crashRecoveryOn() const;
  /// Switch the option in a running session (E17 1A.9; see the block above). Off: drain the
  /// writer, delete the autosave, the meta and the lock, and return true. On: the folder and the
  /// lock as start() makes them; false + `error` (start()'s text) when either cannot be made, and
  /// the session stays without autosave. No state directory, or after finish(): only the option
  /// changes. Never throws.
  bool setCrashRecovery(bool on, double now, std::string& error);
  /// True while a delete made by switching off has failed and is still being retried.
  bool ownFilesMayRemain() const;
  const std::string& sessionId() const;
  /// <state>/autosave: empty when there is no state directory or a start with the option on
  /// failed. Set with the option off too, whether the folder exists or not.
  const std::filesystem::path& directory() const;

  /// The startup scan (see above). Returns the number of candidates now held, newest first by
  /// savedAt. Calling it again adds sessions that have died since. With the option off it scans
  /// an existing folder the same way and creates nothing when there is none.
  std::size_t scan();
  const std::vector<RecoveryCandidate>& candidates() const;
  /// Read a held candidate's autosave. False + error when it is not held or cannot be read.
  bool readCandidate(const std::string& sessionId, std::string& bytes, std::string& error) const;
  /// Discard: delete the candidate's autosave, meta and leftovers, then release and delete its lock.
  void discardCandidate(const std::string& sessionId);
  /// Later: release the lock and leave the files for a later launch.
  void releaseCandidate(const std::string& sessionId);
  void releaseAllCandidates();
  /// After a successful Recover (loadDesign + markDocumentUnsaved): this session's own autosave
  /// is discarded, a meta with the candidate's originalPath and savedAt is written for this
  /// session, the candidate's autosave is renamed to this session's autosave, and then the
  /// candidate's meta, leftovers and lock are deleted. `recoveredKey` is the recovered design's
  /// documentKey(), so the same bytes are not written again. False + error: the candidate is
  /// released with its files in place (offered again at the next launch).
  bool adoptCandidate(const std::string& sessionId, const std::string& recoveredKey,
                      std::string& error);

  AutosaveTickResult tick(const AutosaveTickInputs& inputs);
  /// The current interval, from the last measured serialize.
  double intervalSeconds() const;
  /// True while a write is queued or in flight.
  bool writeInFlight() const;
  /// Writes finished since the last call.
  std::vector<AutosaveWriteReport> takeReports();

  /// Save, Don't Save, a replace: drop the queued write, wait for the in-flight one, then delete
  /// the autosave and then the meta. The lock stays held. The next autosave needs a key change.
  void discardOwnAutosave();
  /// A clean exit: discardOwnAutosave(), then release and delete the lock, release every held
  /// candidate (Later) and stop the writer. Autosave is off afterwards.
  void finish();

  /// Test hook (spec 1A test 8): runs on the writer thread after it takes a write and before it
  /// writes anything, so a test can hold a write in flight.
  void setWriterHookForTest(std::function<void()> hook);
  /// Test hook (E17 1A.8): runs on the calling thread after each delete of this session's own
  /// files, with kDeletedAutosave, kDeletedMeta or kDeletedLock, so a test can see the order.
  void setDeleteHookForTest(std::function<void(int step)> hook);
  /// Test hook (E17 1A.8), POSIX only: runs inside every lock acquire of this session (start and
  /// scan) after the open and before the flock, with the path opened. Never called on Windows.
  void setLockHookForTest(std::function<void(const std::filesystem::path& path)> hook);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// ============================================================================================
// The shell's autosave bindings (E17 1A.8). window_app.cpp keeps only what reads ImGui or prints.
// ============================================================================================

/// One frame's autosave tick. Builds AutosaveTickInputs from the design: modified is
/// app.documentDirty(), the key app.documentKey(), the bytes app.serializeDesignCopy() (never
/// serializeDesign, [F] rulings 36, 49, 50), the meta's original path the active path when there
/// is one and `recoveredFrom` otherwise. An autosave is held back when an ImGui item is active
/// (`itemActive`) or a document edit is still open (`documentEditOpen`, a canvas drag between
/// frames). Then calls autosave.tick() and returns its result. It marks nothing and fires no hook:
/// the AppState is const here and no DocumentSession is reachable.
AutosaveTickResult tickWindowAutosave(AutosaveSession& autosave, const cryo::app::AppState& app,
                                      const WindowDocumentSession& document,
                                      const std::optional<std::string>& recoveredFrom, double now,
                                      bool itemActive, bool documentEditOpen);

/// The Recover replace (spec 1A "Autosave and recovery", D-E17-1). Finds the held candidate,
/// reads its autosave, loadDesign, markDocumentUnsaved, clears the active path and sets
/// `recoveredFrom` to the meta's original path, discards this session's own autosave and adopts
/// the candidate's (so a second crash before the next edit still has it), then releases every
/// other candidate (Later). With the crash recovery option off (E17 1A.9) the candidate is
/// discarded where it would be adopted (its autosave, meta, leftovers and lock are deleted, as
/// Discard does), because this session keeps no file; only after a successful load. False +
/// `error` ("Recover: ...") when the candidate is gone, its autosave cannot be read or does not
/// load: the design, the path, `recoveredFrom` and the candidate are left as they were. A failed
/// adopt still returns true (the design is recovered) and leaves its reason in `adoptError` for
/// the shell's log; the candidate's files stay on disk.
bool recoverWindowAutosave(AutosaveSession& autosave, cryo::app::AppState& app,
                           WindowDocumentSession& document,
                           std::optional<std::string>& recoveredFrom, const std::string& sessionId,
                           std::string& error, std::string& adoptError);

/// What choosing File > Autosave for crash recovery did (E17 1A.9).
struct CrashRecoverySwitch {
  bool settingSaved{true};      ///< crash-recovery.txt was written (or there is no state folder)
  bool switched{true};          ///< the session now has the option as asked
  bool filesMayRemain{false};   ///< switching off left a file that is being retried
  std::string banner;           ///< the file error banner's text; empty: nothing to say
};

/// The menu action: save the setting under `stateDirectory`, then switch the session, whether the
/// save worked or not (the direction that protects data must not depend on a writable folder).
/// The banner names what failed: the setting not saved, switching on failed (the text of a failed
/// start), or a file that could not be deleted yet and the folder that may still hold it.
CrashRecoverySwitch switchWindowCrashRecovery(AutosaveSession& autosave,
                                              const std::filesystem::path& stateDirectory, bool on,
                                              double now);

}  // namespace cryostudio
