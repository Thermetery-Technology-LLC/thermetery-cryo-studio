// ============================================================================================
// run_history_session_test.cpp — spec 2E acceptance test 7, "History session adopt and merge"
// (E18 2E.3), plus the reading and session-state rules of E18 [F] ruling 32.
//
// In a temporary directory: adopt a path whose sidecar holds 2 records, append 1 and persist;
// the same with a sidecar that was never adopted and with no path; the beforeDocumentReplace
// handler during a running sweep and afterDocumentReplaced with no path, both through 1A's
// DocumentSession; afterDocumentSaved with a new path; and the spec's last action, "run 1A's
// autosave writer" ("Autosave creates no *.cryoruns file"), added by E17 1A.4 because 2E.3
// merged first: an autosave of a modified design whose sidecar is adopted, with the history's
// hooks registered, writes the autosave and creates or changes no sidecar anywhere.
// ============================================================================================
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "cryo/app/run_record.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "document_session.hpp"
#include "run_history_session.hpp"
#include "sweep_runner.hpp"
#include "window_async_controller.hpp"

namespace fs = std::filesystem;

namespace {

using cryo::app::AppState;
using cryo::app::RunHistory;
using cryo::app::RunHistoryFileState;
using cryo::app::RunRecord;
using cryostudio::RunHistorySession;

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

std::string readBytes(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeBytes(const fs::path& p, const std::string& bytes) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << bytes;
}

RunRecord plateRecord(const std::string& id, const std::string& createdUtc, double tmax) {
  RunRecord r;
  r.id = id;
  r.kind = cryo::app::RunKind::Plate;
  r.createdUtc = createdUtc;
  r.inputFp = "fnv1a64:00000000000000" + std::to_string(static_cast<int>(tmax) % 100);
  r.engineStamp = "e0";
  r.ok = true;
  r.metrics.push_back({"Tmax", tmax, "K"});
  return r;
}

/// A record as advance() emits it: no id, label, time or backend.
RunRecord emitted(double tmax) {
  RunRecord r = plateRecord("", "", tmax);
  return r;
}

/// A sidecar with records d1 and d2.
void writeTwoRecordSidecar(const std::string& designPath) {
  RunHistory h;
  h.records.push_back(plateRecord("d1", "2026-11-20T10:00:00Z", 330));
  h.records.push_back(plateRecord("d2", "2026-11-20T10:05:00Z", 331));
  writeBytes(cryo::app::runHistorySidecarPath(designPath), cryo::app::runHistoryToJson(h));
}

std::size_t sidecarCount(const fs::path& dir) {
  std::size_t n = 0;
  for (const auto& e : fs::directory_iterator(dir)) {
    if (e.path().extension() == ".cryoruns") ++n;
  }
  return n;
}

cryo::app::RunHistoryLoad readSidecar(const std::string& designPath) {
  return cryo::app::readRunHistoryFile(cryo::app::runHistorySidecarPath(designPath));
}

bool hasId(const RunHistory& h, const std::string& id) {
  return cryo::app::findRunRecord(h, id) != nullptr;
}

// ---- adopt, append, persist -----------------------------------------------------------------

void adoptAppendPersist(const fs::path& dir) {
  const std::string a = (dir / "a.design.json").string();
  writeTwoRecordSidecar(a);
  RunHistorySession session("S");
  session.adopt(a);
  check(session.history().records.size() == 2, "adopt: the sidecar's 2 records are the history");
  check(session.fileState() == RunHistoryFileState::Ok && !session.sidecarBlocked() &&
            session.statusLine().empty(),
        "adopt: a version-1 sidecar is writable and has no status line");
  const std::vector<std::string> ids = session.append({emitted(340)}, "2026-11-21T09:00:00Z");
  check(ids == std::vector<std::string>{"S-1"}, "append: the record gets the session's next id");
  const auto disk = readSidecar(a);
  check(disk.state == RunHistoryFileState::Ok && disk.history.records.size() == 3,
        "adopt + append + persist: the file holds 3 records");
  check(hasId(disk.history, "d1") && hasId(disk.history, "d2") && hasId(disk.history, "S-1"),
        "adopt + append + persist: both adopted records and the new one are on disk");
  const RunRecord* added = cryo::app::findRunRecord(disk.history, "S-1");
  check(added != nullptr && added->createdUtc == "2026-11-21T09:00:00Z",
        "append: createdUtc comes from the shell");
  check(session.history().records.size() == 3, "persist: the session adopts what it wrote");

  // Pin, rename and delete persist; a deleted on-disk record does not come back on the next merge.
  check(session.pin("d2"), "pin: an existing record");
  check(!session.pin("nope"), "pin: an unknown id is refused");
  check(readSidecar(a).history.baselineId == std::optional<std::string>("d2"),
        "pin: the baseline is on disk");
  check(session.rename("S-1", "first run"), "rename: an existing record");
  const auto renamed = readSidecar(a);
  check(cryo::app::findRunRecord(renamed.history, "S-1") != nullptr &&
            cryo::app::findRunRecord(renamed.history, "S-1")->label == "first run",
        "rename: the label is on disk");
  check(session.remove("d2"), "remove: an existing record");
  const auto removed = readSidecar(a);
  check(!hasId(removed.history, "d2") && removed.history.records.size() == 2,
        "remove: the record is gone from disk");
  check(!removed.history.baselineId.has_value(), "remove: deleting the baseline unpins it");
  session.append({emitted(341)}, "2026-11-21T09:01:00Z");
  check(!hasId(readSidecar(a).history, "d2"), "remove: the merge does not bring the record back");
}

// ---- a sidecar the session never adopted ------------------------------------------------------

void unadoptedSidecarKept(const fs::path& dir) {
  // An Untitled design's history lives in memory; its first save merges it into the sidecar
  // already at the chosen path, which the session never adopted.
  const std::string b = (dir / "b.design.json").string();
  RunHistorySession session("U");
  session.adopt(std::nullopt);
  session.append({emitted(350)}, "2026-11-21T10:00:00Z");
  check(session.history().records.size() == 1, "unadopted: the history is kept in memory");
  writeTwoRecordSidecar(b);  // written after the session's last read of any file there
  cryostudio::DocumentSession doc;
  cryostudio::registerRunHistoryHooks(doc, session, {});
  std::optional<std::string> current;
  cryostudio::DocumentPorts ports;
  ports.currentPath = [&current]() { return current; };
  ports.chooseSavePath = [&b](cryostudio::SaveMode) { return std::optional<std::string>(b); };
  ports.writeDesign = [&current](const std::string& path, std::string&) {
    current = path;
    return true;
  };
  check(doc.save(cryostudio::SaveMode::Save, ports) == cryostudio::SaveOutcome::Saved,
        "unadopted: the first save of the Untitled design runs");
  const auto disk = readSidecar(b);
  check(disk.history.records.size() == 3 && hasId(disk.history, "d1") &&
            hasId(disk.history, "d2") && hasId(disk.history, "U-1"),
        "unadopted: the on-disk records are kept and the memory record joins them (3)");

  // The same when the session adopted the path while it had no sidecar and one appeared later.
  const std::string b2 = (dir / "b2.design.json").string();
  RunHistorySession late("L");
  late.adopt(b2);
  check(late.fileState() == RunHistoryFileState::Missing && late.history().records.empty(),
        "unadopted: a path with no sidecar adopts an empty, writable history");
  writeTwoRecordSidecar(b2);
  late.append({emitted(351)}, "2026-11-21T10:01:00Z");
  check(readSidecar(b2).history.records.size() == 3,
        "unadopted: a sidecar written after adoption keeps its records (3)");
}

// ---- no path ----------------------------------------------------------------------------------

void noPathWritesNothing(const fs::path& dir) {
  const std::size_t before = sidecarCount(dir);
  RunHistorySession session("N");
  session.adopt(std::nullopt);
  session.append({emitted(360), emitted(361)}, "2026-11-21T11:00:00Z");
  check(session.history().records.size() == 2, "no path: the records stay in memory");
  check(!session.persist(), "no path: persist writes nothing");
  check(!session.sidecarPath().has_value(), "no path: there is no sidecar path");
  check(sidecarCount(dir) == before, "no path: no file is created");
}

// ---- replace during a running sweep, then Save As ---------------------------------------------

void replaceCancelsSweepAndSaveAs(const fs::path& dir) {
  const std::string a = (dir / "c.design.json").string();
  writeTwoRecordSidecar(a);

  AppState app;
  app.engineReady({});
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  cryostudio::WindowAsyncController controller;

  RunHistorySession session("R");
  cryostudio::DocumentSession doc;
  std::optional<std::string> current = a;
  bool cancelled = false;
  std::optional<cryo::app::EngineJobToken> cancelledToken;
  cryostudio::registerRunHistoryHooks(doc, session, [&]() {
    cancelled = true;
    cancelledToken = controller.cancelSweep(app);
  });
  session.adopt(current);  // as the shell does after startup staging

  cryostudio::SweepPlan plan;
  plan.field = cryostudio::SweepField::HeatLoad;
  plan.from = 200;
  plan.to = 600;
  plan.points = 3;
  cryostudio::WindowSweepBegin begun = controller.beginSweep(app, plan);
  check(begun.refusal.empty() && begun.effects.plateSubmission.has_value(),
        "replace: the sweep starts");
  if (!begun.effects.plateSubmission.has_value()) return;
  // Point 1 completes and is recorded in design c's history.
  auto r1 = std::make_shared<cryo::PlateSimResult>();
  r1->ok = true;
  r1->Tmax = 320;
  cryostudio::WindowAsyncEvents e1;
  e1.plate = cryostudio::WindowPlateCompletion{r1, begun.effects.plateSubmission->token};
  cryostudio::WindowAsyncEffects fx1 = controller.advance(app, std::move(e1));
  check(fx1.recordedRuns.size() == 1, "replace: the first point emits its record");
  session.append(std::move(fx1.recordedRuns), "2026-11-21T12:00:00Z");
  check(session.history().records.size() == 3, "replace: the point joins design c's history");
  check(fx1.plateSubmission.has_value(), "replace: the second point is running");
  if (!fx1.plateSubmission.has_value()) return;
  const cryo::app::EngineJobToken running = fx1.plateSubmission->token;
  const std::string bytesBefore = readBytes(cryo::app::runHistorySidecarPath(a));

  // New, through 1A's document session: the prompt is skipped (clean), beforeDocumentReplace,
  // the replace, afterDocumentReplaced with no path.
  cryostudio::DocumentPorts ports;
  ports.currentPath = [&current]() { return current; };
  ports.replaceDocument = [&](const cryostudio::PendingRequest&, const std::optional<std::string>&,
                              std::string&) {
    check(cancelled, "replace: the sweep is cancelled before the AppState replace");
    current.reset();
    return true;
  };
  check(doc.request(cryostudio::PendingAction::New), "replace: New is queued");
  check(doc.resolve(ports) == cryostudio::ActionOutcome::Completed, "replace: New runs");
  check(cancelled && controller.sweep().has_value() &&
            controller.sweep()->state() == cryostudio::SweepState::Cancelled,
        "replace: beforeDocumentReplace cancelled the running sweep");
  check(cancelledToken == std::optional<cryo::app::EngineJobToken>(running),
        "replace: the cancel names the running plate point for requestPlateCancel");
  check(!session.designPath().has_value() && session.history().records.empty(),
        "replace: afterDocumentReplaced with no path clears the history");

  // The cancelled point's late completion reaches no history.
  auto r2 = std::make_shared<cryo::PlateSimResult>();
  r2->ok = true;
  r2->Tmax = 330;
  cryostudio::WindowAsyncEvents e2;
  e2.plate = cryostudio::WindowPlateCompletion{r2, running};
  cryostudio::WindowAsyncEffects fx2 = controller.advance(app, std::move(e2));
  check(fx2.recordedRuns.empty(), "replace: the cancelled point's completion emits no record");
  session.append(std::move(fx2.recordedRuns), "2026-11-21T12:01:00Z");
  check(session.history().records.empty(), "replace: the new history stays empty");
  check(readBytes(cryo::app::runHistorySidecarPath(a)) == bytesBefore,
        "replace: design c's sidecar is unchanged by the replace");

  // Save As: open c again, then save it as d. The new path gets a sidecar; c's is unchanged.
  ports.chooseOpenPath = [&a]() { return std::optional<std::string>(a); };
  ports.replaceDocument = [&](const cryostudio::PendingRequest&,
                              const std::optional<std::string>& path, std::string&) {
    current = path;
    return true;
  };
  check(doc.request(cryostudio::PendingAction::Open), "save as: Open is queued");
  check(doc.resolve(ports) == cryostudio::ActionOutcome::Completed, "save as: Open runs");
  check(session.designPath() == std::optional<std::string>(a) &&
            session.history().records.size() == 3,
        "save as: afterDocumentReplaced adopts the opened design's sidecar");
  const std::string d = (dir / "d.design.json").string();
  ports.chooseSavePath = [&d](cryostudio::SaveMode) { return std::optional<std::string>(d); };
  ports.writeDesign = [&current](const std::string& path, std::string&) {
    current = path;
    return true;
  };
  check(doc.save(cryostudio::SaveMode::SaveAs, ports) == cryostudio::SaveOutcome::Saved,
        "save as: Save As runs");
  const auto saved = readSidecar(d);
  check(saved.state == RunHistoryFileState::Ok && saved.history.records.size() == 3,
        "save as: afterDocumentSaved writes the history beside the new file");
  check(readBytes(cryo::app::runHistorySidecarPath(a)) == bytesBefore,
        "save as: the old sidecar is unchanged");
  check(session.designPath() == std::optional<std::string>(d),
        "save as: the history follows the new path");
  session.append({emitted(370)}, "2026-11-21T12:02:00Z");
  check(readSidecar(d).history.records.size() == 4 &&
            readBytes(cryo::app::runHistorySidecarPath(a)) == bytesBefore,
        "save as: later runs go to the new sidecar only");
}

// ---- [F] ruling 32: reading and session state --------------------------------------------------

void blockedAndEmptyFiles(const fs::path& dir) {
  // A 0-byte sidecar is no history, not an unreadable file, and the next write replaces it.
  {
    const std::string p = (dir / "zero.design.json").string();
    writeBytes(cryo::app::runHistorySidecarPath(p), "");
    RunHistorySession s("Z");
    s.adopt(p);
    check(s.fileState() == RunHistoryFileState::Ok && s.history().records.empty() &&
              !s.sidecarBlocked() && s.statusLine().empty(),
          "0-byte: no history, writable, no status line");
    s.append({emitted(380)}, "2026-11-21T13:00:00Z");
    const auto disk = readSidecar(p);
    check(disk.state == RunHistoryFileState::Ok && disk.history.records.size() == 1,
          "0-byte: the next write replaces the empty file");
  }
  // A version-1 baseline that names no record is dropped on read.
  {
    const std::string p = (dir / "orphan.design.json").string();
    writeBytes(cryo::app::runHistorySidecarPath(p),
               "{\"baselineId\":\"gone\",\"format\":\"cryo-runs\",\"records\":[],\"version\":1}");
    RunHistorySession s("O");
    s.adopt(p);
    check(s.fileState() == RunHistoryFileState::Ok && !s.history().baselineId.has_value(),
          "orphan baseline: dropped when a version-1 file is read");
  }
  // Unreadable, newer and too large: kept as session state with the move-or-delete text, and
  // never overwritten. The rows recorded meanwhile stay in memory.
  struct Case {
    const char* name;
    RunHistoryFileState state;
  };
  for (const Case c : {Case{"truncated", RunHistoryFileState::Unreadable},
                       Case{"newer", RunHistoryFileState::Newer},
                       Case{"large", RunHistoryFileState::TooLarge}}) {
    const std::string p = (dir / (std::string(c.name) + ".design.json")).string();
    const fs::path side = cryo::app::runHistorySidecarPath(p);
    if (c.state == RunHistoryFileState::Unreadable) {
      writeBytes(side, "{\"format\":\"cryo-runs\",\"version\":1,\"records\":[{\"id\":\"x");
    } else if (c.state == RunHistoryFileState::Newer) {
      RunHistory h;
      h.records.push_back(plateRecord("n1", "2026-11-20T10:00:00Z", 390));
      std::string bytes = cryo::app::runHistoryToJson(h);
      const std::string v1 = "\"version\": 1";
      bytes.replace(bytes.find(v1), v1.size(), "\"version\": 2");
      writeBytes(side, bytes);
    } else {
      writeBytes(side, "");
      fs::resize_file(side, cryo::app::kRunHistoryMaxFileBytes + 1);  // sparse; never read
    }
    const std::string before = c.state == RunHistoryFileState::TooLarge ? "" : readBytes(side);
    const auto sizeBefore = fs::file_size(side);
    RunHistorySession s("B");
    s.adopt(p);
    const std::string what = std::string(c.name) + ": ";
    check(s.fileState() == c.state && s.sidecarBlocked(), what + "the state is kept");
    check(s.statusLine().find("move or delete " + side.string()) != std::string::npos,
          what + "the status line tells the user to move or delete the file: " + s.statusLine());
    if (c.state == RunHistoryFileState::Newer) {
      check(s.history().records.size() == 1, what + "a newer file's version-1 records are shown");
    } else {
      check(s.history().records.empty(), what + "the history is empty");
    }
    const std::size_t shown = s.history().records.size();
    check(!s.persist(), what + "persist refuses");
    s.append({emitted(391)}, "2026-11-21T14:00:00Z");
    check(s.history().records.size() == shown + 1, what + "the new row stays in memory");
    check(s.fileState() == c.state && s.sidecarBlocked() && !s.statusLine().empty(),
          what + "still blocked after a write attempt");
    check(fs::file_size(side) == sizeBefore &&
              (c.state == RunHistoryFileState::TooLarge || readBytes(side) == before),
          what + "the file is never overwritten");
    // Moving the file away lets the next write save the history again.
    fs::remove(side);
    check(s.persist(), what + "after the file is moved, persist writes");
    check(!s.sidecarBlocked() && s.statusLine().empty(), what + "the status line clears");
    check(readSidecar(p).history.records.size() == shown + 1,
          what + "the in-memory rows are saved");
  }
}

void becomesBlockedAfterAdoption(const fs::path& dir) {
  // The file at the path turns into one this build may not write after the session adopted the
  // path (another, newer instance wrote it): the write attempt learns the state and the text.
  const std::string p = (dir / "later-newer.design.json").string();
  RunHistorySession s("W");
  s.adopt(p);
  check(s.fileState() == RunHistoryFileState::Missing && !s.sidecarBlocked(),
        "later newer: the path starts with no sidecar");
  const fs::path side = cryo::app::runHistorySidecarPath(p);
  writeBytes(side, "{\"format\":\"cryo-runs\",\"version\":3,\"records\":[]}");
  const std::string before = readBytes(side);
  s.append({emitted(395)}, "2026-11-21T14:30:00Z");
  check(s.fileState() == RunHistoryFileState::Newer && s.sidecarBlocked(),
        "later newer: the write attempt records the newer-version state");
  check(s.statusLine().find("move or delete " + side.string()) != std::string::npos,
        "later newer: the status line tells the user to move or delete the file");
  check(readBytes(side) == before, "later newer: the file is not overwritten");
  check(s.history().records.size() == 1, "later newer: the row stays in memory");
}

// ---- ids and caps -----------------------------------------------------------------------------

void idsAndSweepIds() {
  check(cryostudio::runRecordIdPrefix("2026-11-24T10:15:00Z", 0x0a1b2c3du) ==
            "20261124T101500Z-0a1b2c3d",
        "ids: the per-session prefix");
  RunHistorySession s("P");
  RunRecord fromSweep = emitted(400);
  fromSweep.sweepId = "sweep-1";
  fromSweep.createdUtc = "2026-11-21T15:00:00Z";
  const std::vector<std::string> ids =
      s.append({emitted(399), fromSweep}, "2026-11-21T15:30:00Z");
  check(ids == std::vector<std::string>({"P-1", "P-2"}), "ids: assigned in order");
  const RunRecord* swept = cryo::app::findRunRecord(s.history(), "P-2");
  check(swept != nullptr && swept->sweepId == std::optional<std::string>("P-sweep-1"),
        "ids: a sweep id is made unique per session");
  check(swept != nullptr && swept->createdUtc == "2026-11-21T15:00:00Z",
        "ids: a record's own createdUtc is kept");
  // In memory, the cap holds too (an Untitled design).
  std::vector<RunRecord> many(cryo::app::kRunHistoryMaxRecords + 5, emitted(1));
  s.append(std::move(many), "2026-11-21T16:00:00Z");
  check(s.history().records.size() == cryo::app::kRunHistoryMaxRecords,
        "cap: the in-memory history keeps 500 records");
}

// ---- spec 2E test 7, the autosave case (E17 1A.4) ----------------------------------------------

std::size_t sidecarCountRecursive(const fs::path& dir) {
  std::size_t n = 0;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() == ".cryoruns") ++n;
  }
  return n;
}

void autosaveWritesNoSidecar(const fs::path& dir) {
  const fs::path root = dir / "autosave-case";
  fs::create_directories(root);
  const std::string design = (root / "z.design.json").string();
  writeTwoRecordSidecar(design);
  RunHistorySession history("Z");
  history.adopt(design);
  history.append({emitted(370)}, "2026-11-25T09:00:00Z");
  const std::string sidecarBytes = readBytes(cryo::app::runHistorySidecarPath(design));
  check(history.history().records.size() == 3 && !sidecarBytes.empty(),
        "autosave case: the adopted sidecar holds 3 records");
  cryostudio::DocumentSession documents;
  cryostudio::registerRunHistoryHooks(documents, history, [] {});

  AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  app.setAmbient(310.0, std::nullopt);
  check(app.documentDirty(), "autosave case: the design is modified");
  cryostudio::AutosaveSession autosave;
  std::string error;
  check(autosave.start(root / "state", 0.0, error), "autosave case: autosave starts: " + error);
  cryostudio::AutosaveTickInputs inputs;
  inputs.now = 61.0;
  inputs.modified = [&app] { return app.documentDirty(); };
  inputs.documentKey = [&app] { return app.documentKey(); };
  inputs.serialize = [&app] { return app.serializeDesignCopy(); };
  inputs.originalPath = design;
  check(autosave.tick(inputs) == cryostudio::AutosaveTickResult::Queued,
        "autosave case: the autosave is queued");
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (autosave.writeInFlight() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  const std::vector<cryostudio::AutosaveWriteReport> reports = autosave.takeReports();
  check(reports.size() == 1 && reports[0].ok, "autosave case: the autosave is written");
  check(fs::exists(autosave.directory() / cryostudio::autosaveFileName(autosave.sessionId())),
        "autosave case: the autosave file exists");
  check(sidecarCountRecursive(root) == 1 && sidecarCountRecursive(root / "state") == 0,
        "Autosave creates no *.cryoruns file");
  check(readBytes(cryo::app::runHistorySidecarPath(design)) == sidecarBytes &&
            history.history().records.size() == 3,
        "autosave case: the adopted sidecar and the history are unchanged");
  autosave.finish();
}

}  // namespace

int main() {
  std::random_device rd;
  const fs::path dir = fs::temp_directory_path() /
                       ("cryo_run_history_session_" + std::to_string(rd()) + "_" +
                        std::to_string(rd()));
  fs::create_directories(dir);
  adoptAppendPersist(dir);
  unadoptedSidecarKept(dir);
  noPathWritesNothing(dir);
  replaceCancelsSweepAndSaveAs(dir);
  blockedAndEmptyFiles(dir);
  becomesBlockedAfterAdoption(dir);
  idsAndSweepIds();
  autosaveWritesNoSidecar(dir);
  std::error_code ec;
  fs::remove_all(dir, ec);
  if (failures != 0) {
    std::fprintf(stderr, "run_history_session: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("run_history_session: all checks passed\n");
  return 0;
}
