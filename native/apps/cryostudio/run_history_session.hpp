// ============================================================================================
// run_history_session.hpp — the window's run history and its '<design>.cryoruns' sidecar
// (E18 2E.3, spec 2E "Storage: sidecar file" and "Recording and UI").
//
// No ImGui, no clock, no AppState: the shell passes the time and the records, so the whole policy
// runs in a plain ctest (cryostudio::run_history_session). File I/O goes through 2E.1's
// readRunHistoryFile / writeRunHistoryFile (libs/app run_record.hpp), which merge by record id
// and never overwrite a file that is unreadable, over 64 MiB or written by a newer version.
//
// Lifecycle. The session follows the active design path:
//  - adopt(path) reads '<path>.cryoruns' and makes it the history; adopt(nullopt) clears it (New,
//    demo, an Untitled Recover). The shell calls adopt directly after startup staging, which is not
//    a hook path, and afterDocumentReplaced calls it for every replace.
//  - append() adds the records advance() returned (WindowAsyncEffects::recordedRuns) and persists.
//    pin, unpin, rename and remove persist too. A design with no path keeps its history in memory.
//  - afterDocumentSaved persists to the saved path: Save merges into the sidecar there, Save As
//    writes the history beside the new file and leaves the old sidecar as it was.
//  - beforeDocumentReplace calls the shell's sweep cancel, so no point of a running sweep lands in
//    the next design's history.
// Every write first reads the file on disk and merges by record id, so records written by another
// instance, or a sidecar this session never adopted, are kept. Only edits made since the file
// was adopted (removals, an unpinned baseline) are applied to it. 1A's autosave writer never
// touches a sidecar, and no headless path constructs this class.
//
// A sidecar that cannot be written (Unreadable, TooLarge, Newer) is never overwritten. The
// session keeps that state (fileState(), sidecarBlocked()) and the status-line text that tells
// the user to move or delete the file (statusLine()); 2E.4 draws it. A 0-byte file is no history
// and is written over, and a version-1 file's baseline that names no record is dropped (both in
// readRunHistoryFile, [F] ruling 32).
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/run_record.hpp"
#include "document_session.hpp"

namespace cryostudio {

/// The status line for a sidecar this session will not write: the reader's error, then that runs
/// recorded now are not saved and that moving or deleting the file resumes saving. Empty for
/// Missing and Ok.
std::string runHistoryBlockedText(const cryo::app::RunHistoryLoad& load,
                                  const std::string& sidecarPath);

/// A per-session record id prefix: the compact UTC time and 8 hex digits of `nonce`, for example
/// "20261124T101500Z-0a1b2c3d". `createdUtc` is YYYY-MM-DDTHH:MM:SSZ.
std::string runRecordIdPrefix(const std::string& createdUtc, std::uint32_t nonce);

class RunHistorySession {
 public:
  explicit RunHistorySession(std::string idPrefix = "run") : idPrefix_(std::move(idPrefix)) {}

  /// Record ids are "<prefix>-<n>" (n counts this session's records from 1, skipping an id the
  /// history already holds); a record's sweepId "sweep-<k>" becomes "<prefix>-sweep-<k>".
  void setIdPrefix(std::string prefix) { idPrefix_ = std::move(prefix); }

  const cryo::app::RunHistory& history() const { return history_; }
  /// The design path the history follows; nullopt for an Untitled design.
  const std::optional<std::string>& designPath() const { return designPath_; }
  /// '<designPath>.cryoruns', or nullopt.
  std::optional<std::string> sidecarPath() const;
  /// The state of the sidecar as last read or written (Missing when there is no path).
  cryo::app::RunHistoryFileState fileState() const { return fileState_; }
  /// The sidecar is unreadable, over 64 MiB or from a newer version: it is never overwritten,
  /// and runs recorded now stay in memory only.
  bool sidecarBlocked() const;
  /// Text for 2E.4's status line: the blocked-file text, or the last write error. Empty when the
  /// history is being saved (or there is no path).
  const std::string& statusLine() const { return statusLine_; }

  /// Make the sidecar of `designPath` the history (nullopt: clear it). Never writes.
  void adopt(const std::optional<std::string>& designPath);

  /// Append records (WindowAsyncEffects::recordedRuns): each gets the next id, `createdUtc` when
  /// it has none, and its sweepId made unique per session; the in-memory history is capped
  /// (500, never the baseline); then persist(). Returns the new ids in order.
  std::vector<std::string> append(std::vector<cryo::app::RunRecord> records,
                                  const std::string& createdUtc);

  /// Pin `id` as the baseline. false when no record has that id. Persists.
  bool pin(const std::string& id);
  /// Clear the baseline. Persists.
  void unpin();
  /// Set a record's label. false when no record has that id. Persists.
  bool rename(const std::string& id, const std::string& label);
  /// Delete a record (and the baseline when it is that record). false when absent. Persists.
  bool remove(const std::string& id);

  /// Merge the history into the sidecar of designPath() and adopt what was written. false, with
  /// nothing written, when there is no path or the file is blocked; false with statusLine() set
  /// when the write failed. A failed write never fails anything else (a design save).
  bool persist();

  /// A design save to `designPath` (Save, or Save As to a new path): follow it and persist.
  void savedTo(const std::string& designPath);

  // ---- 1A document_session hook handlers ----------------------------------------------------
  /// Calls the shell's sweep cancel (set by registerRunHistoryHooks).
  void beforeDocumentReplace(const DocumentEvent& event);
  /// adopt(event.newPath).
  void afterDocumentReplaced(const DocumentEvent& event);
  /// savedTo(*event.newPath).
  void afterDocumentSaved(const DocumentEvent& event);

  void setCancelSweep(std::function<void()> cancelSweep) { cancelSweep_ = std::move(cancelSweep); }

 private:
  std::string nextId();

  std::string idPrefix_;
  std::size_t nextSeq_{1};
  cryo::app::RunHistory history_;
  std::optional<std::string> designPath_;
  cryo::app::RunHistoryFileState fileState_{cryo::app::RunHistoryFileState::Missing};
  std::string statusLine_;
  /// The sidecar whose content history_ last adopted (read or written), and what history_
  /// changed since then. The edits apply to that file only.
  std::optional<std::string> adoptedSidecar_;
  cryo::app::RunHistoryEdits edits_;
  std::function<void()> cancelSweep_;
};

/// Register the session's three handlers with 1A's lifecycle hooks: beforeDocumentReplace (which
/// runs `cancelSweep`), afterDocumentReplaced and afterDocumentSaved. `history` must outlive
/// `session`'s use of the hooks.
void registerRunHistoryHooks(DocumentSession& session, RunHistorySession& history,
                             std::function<void()> cancelSweep);

}  // namespace cryostudio
