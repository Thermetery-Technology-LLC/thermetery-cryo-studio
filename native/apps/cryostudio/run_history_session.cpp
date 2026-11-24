// ============================================================================================
// run_history_session.cpp — see run_history_session.hpp (E18 2E.3).
// ============================================================================================
#include "run_history_session.hpp"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace cryostudio {

using cryo::app::RunHistoryFileState;
using cryo::app::RunHistoryLoad;
using cryo::app::RunRecord;

std::string runHistoryBlockedText(const RunHistoryLoad& load, const std::string& sidecarPath) {
  if (load.writable()) return {};
  std::string text = load.error.empty() ? std::string("Run history file is read-only") : load.error;
  text += ". Runs recorded now are not saved; move or delete " + sidecarPath +
          " to save run history again.";
  return text;
}

std::string runRecordIdPrefix(const std::string& createdUtc, std::uint32_t nonce) {
  std::string compact;
  for (char c : createdUtc) {
    if (c != '-' && c != ':') compact.push_back(c);
  }
  char hex[9] = {0};
  std::snprintf(hex, sizeof(hex), "%08x", static_cast<unsigned>(nonce));
  return compact + "-" + hex;
}

std::optional<std::string> RunHistorySession::sidecarPath() const {
  if (!designPath_.has_value()) return std::nullopt;
  return cryo::app::runHistorySidecarPath(*designPath_);
}

bool RunHistorySession::sidecarBlocked() const {
  return fileState_ == RunHistoryFileState::Unreadable ||
         fileState_ == RunHistoryFileState::TooLarge || fileState_ == RunHistoryFileState::Newer;
}

void RunHistorySession::adopt(const std::optional<std::string>& designPath) {
  history_ = {};
  edits_ = {};
  statusLine_.clear();
  fileState_ = RunHistoryFileState::Missing;
  adoptedSidecar_.reset();
  designPath_ = designPath;
  if (!designPath_.has_value()) return;
  const std::string sidecar = cryo::app::runHistorySidecarPath(*designPath_);
  RunHistoryLoad load = cryo::app::readRunHistoryFile(sidecar);
  history_ = std::move(load.history);
  fileState_ = load.state;
  statusLine_ = runHistoryBlockedText(load, sidecar);
  adoptedSidecar_ = sidecar;
}

std::string RunHistorySession::nextId() {
  for (;;) {
    std::string id = idPrefix_ + "-" + std::to_string(nextSeq_++);
    if (cryo::app::findRunRecord(history_, id) == nullptr) return id;
  }
}

std::vector<std::string> RunHistorySession::append(std::vector<RunRecord> records,
                                                   const std::string& createdUtc) {
  std::vector<std::string> ids;
  if (records.empty()) return ids;
  for (RunRecord& record : records) {
    record.id = nextId();
    if (record.createdUtc.empty()) record.createdUtc = createdUtc;
    if (record.sweepId.has_value()) record.sweepId = idPrefix_ + "-" + *record.sweepId;
    ids.push_back(record.id);
    history_.records.push_back(std::move(record));
  }
  cryo::app::capRunHistory(history_);
  (void)persist();
  return ids;
}

bool RunHistorySession::pin(const std::string& id) {
  if (cryo::app::findRunRecord(history_, id) == nullptr) return false;
  history_.baselineId = id;
  edits_.baselineCleared = false;
  (void)persist();
  return true;
}

void RunHistorySession::unpin() {
  history_.baselineId.reset();
  edits_.baselineCleared = true;
  (void)persist();
}

bool RunHistorySession::rename(const std::string& id, const std::string& label) {
  auto it = std::find_if(history_.records.begin(), history_.records.end(),
                         [&](const RunRecord& r) { return r.id == id; });
  if (it == history_.records.end()) return false;
  it->label = label;
  (void)persist();
  return true;
}

bool RunHistorySession::remove(const std::string& id) {
  auto it = std::find_if(history_.records.begin(), history_.records.end(),
                         [&](const RunRecord& r) { return r.id == id; });
  if (it == history_.records.end()) return false;
  history_.records.erase(it);
  edits_.removedIds.push_back(id);
  if (history_.baselineId == std::optional<std::string>(id)) {
    history_.baselineId.reset();
    edits_.baselineCleared = true;
  }
  (void)persist();
  return true;
}

bool RunHistorySession::persist() {
  const std::optional<std::string> sidecar = sidecarPath();
  if (!sidecar.has_value()) return false;
  // The edits describe changes against the file this history adopted; a sidecar it never
  // adopted (Save As to a new path, or the first save of an Untitled design) is merged whole.
  const cryo::app::RunHistoryEdits edits =
      adoptedSidecar_ == sidecar ? edits_ : cryo::app::RunHistoryEdits{};
  cryo::app::RunHistoryWrite write = cryo::app::writeRunHistoryFile(*sidecar, history_, edits);
  if (write.ok) {
    history_ = std::move(write.merged);
    edits_ = {};
    adoptedSidecar_ = sidecar;
    fileState_ = RunHistoryFileState::Ok;
    statusLine_.clear();
    return true;
  }
  // Refused or failed: the in-memory history stays as it is. Find out whether the file is one
  // that is never overwritten, so the status line can say what to do.
  const RunHistoryLoad disk = cryo::app::readRunHistoryFile(*sidecar);
  if (!disk.writable()) {
    fileState_ = disk.state;
    statusLine_ = runHistoryBlockedText(disk, *sidecar);
  } else {
    // The writer's own messages already name the run history; an I/O error from the atomic
    // file write does not, so only that one gets the prefix.
    statusLine_ = write.error.rfind("Run history", 0) == 0
                      ? write.error
                      : "Run history not saved: " + write.error;
  }
  return false;
}

void RunHistorySession::savedTo(const std::string& designPath) {
  if (designPath_ != std::optional<std::string>(designPath)) {
    // Save As (or the first save): the history follows the design. Its state is the new file's,
    // learned by the write below; the old sidecar is not touched.
    designPath_ = designPath;
    fileState_ = RunHistoryFileState::Missing;
    statusLine_.clear();
  }
  (void)persist();
}

void RunHistorySession::beforeDocumentReplace(const DocumentEvent&) {
  if (cancelSweep_) cancelSweep_();
}

void RunHistorySession::afterDocumentReplaced(const DocumentEvent& event) {
  adopt(event.newPath);
}

void RunHistorySession::afterDocumentSaved(const DocumentEvent& event) {
  if (event.newPath.has_value()) savedTo(*event.newPath);
}

void registerRunHistoryHooks(DocumentSession& session, RunHistorySession& history,
                             std::function<void()> cancelSweep) {
  history.setCancelSweep(std::move(cancelSweep));
  session.beforeDocumentReplace.push_back(
      [&history](const DocumentEvent& event) { history.beforeDocumentReplace(event); });
  session.afterDocumentReplaced.push_back(
      [&history](const DocumentEvent& event) { history.afterDocumentReplaced(event); });
  session.afterDocumentSaved.push_back(
      [&history](const DocumentEvent& event) { history.afterDocumentSaved(event); });
}

}  // namespace cryostudio
