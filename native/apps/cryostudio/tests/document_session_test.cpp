// ============================================================================================
// document_session_test.cpp — spec 1A acceptance tests 6 (prompt, title and recent files),
// 7 (lifecycle hooks, with the autosave part from 1A.4) and 8 (autosave files, orphan rule and
// delete ordering, E17 1A.4). Test 8 runs on Windows and POSIX alike (D-E17-12, [F] ruling 9).
// ============================================================================================
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"
#include "document_session.hpp"
#include "plate_import.hpp"
#include "window_startup.hpp"

namespace {

using cryostudio::ActionOutcome;
using cryostudio::DocumentEvent;
using cryostudio::DocumentEventKind;
using cryostudio::DocumentPorts;
using cryostudio::DocumentSession;
using cryostudio::PendingAction;
using cryostudio::PendingRequest;
using cryostudio::PromptChoice;
using cryostudio::RecentFiles;
using cryostudio::SaveMode;
using cryostudio::SaveOutcome;

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

const char* actionName(PendingAction action) {
  switch (action) {
    case PendingAction::Close: return "Close";
    case PendingAction::Open: return "Open";
    case PendingAction::OpenRecent: return "OpenRecent";
    case PendingAction::New: return "New";
    case PendingAction::LoadDemo: return "LoadDemo";
    case PendingAction::Recover: return "Recover";
  }
  return "?";
}

const char* kindName(DocumentEventKind kind) {
  switch (kind) {
    case DocumentEventKind::Open: return "Open";
    case DocumentEventKind::OpenRecent: return "OpenRecent";
    case DocumentEventKind::New: return "New";
    case DocumentEventKind::LoadDemo: return "LoadDemo";
    case DocumentEventKind::Recover: return "Recover";
    case DocumentEventKind::Save: return "Save";
    case DocumentEventKind::SaveAs: return "SaveAs";
  }
  return "?";
}

// A fake shell: one document with a path and a dirty bit, a scripted save dialog and writer, a
// scripted open dialog and replace, and a log of every effect and hook in call order.
struct FakeShell {
  std::optional<std::string> path;
  bool dirty{false};
  std::optional<std::string> saveDialogAnswer{"/designs/chosen.cryostudio.json"};
  bool writeSucceeds{true};
  std::optional<std::string> openDialogAnswer{"/designs/opened.cryostudio.json"};
  bool replaceSucceeds{true};
  int saveDialogs{0};
  int writes{0};
  int replaces{0};
  int closes{0};
  int errors{0};
  std::vector<std::string> log;

  DocumentPorts ports() {
    DocumentPorts p;
    p.currentPath = [this]() { return path; };
    p.modified = [this]() { return dirty; };
    p.chooseSavePath = [this](SaveMode) {
      ++saveDialogs;
      return saveDialogAnswer;
    };
    p.writeDesign = [this](const std::string& target, std::string& error) {
      ++writes;
      if (!writeSucceeds) {
        error = "cannot write " + target;
        return false;
      }
      path = target;
      dirty = false;  // saveWindowDesign marks the document saved
      log.push_back("write " + target);
      return true;
    };
    p.chooseOpenPath = [this]() { return openDialogAnswer; };
    p.replaceDocument = [this](const PendingRequest& request,
                               const std::optional<std::string>& target, std::string& error) {
      ++replaces;
      if (!replaceSucceeds) {
        error = "replace failed";
        return false;
      }
      log.push_back(std::string("replace ") + actionName(request.action));
      path = target;  // Open/OpenRecent adopt the file; New/demo/Recover are Untitled
      dirty = false;
      return true;
    };
    p.approveClose = [this]() {
      ++closes;
      log.push_back("close");
    };
    p.reportError = [this](const std::string&) { ++errors; };
    return p;
  }

  void record(DocumentSession& session) {
    session.beforeDocumentReplace.push_back([this](const DocumentEvent& e) {
      log.push_back(std::string("before ") + kindName(e.kind));
    });
    session.afterDocumentReplaced.push_back([this](const DocumentEvent& e) {
      log.push_back(std::string("after ") + kindName(e.kind));
    });
    session.afterDocumentSaved.push_back([this](const DocumentEvent& e) {
      log.push_back(std::string("saved ") + kindName(e.kind) + " " +
                    e.previousPath.value_or("-") + " -> " + e.newPath.value_or("-"));
    });
  }

  // Did the requested action's own effect run (replace or close)?
  bool actionRan(PendingAction action) const {
    const std::string want = action == PendingAction::Close
                                 ? std::string("close")
                                 : std::string("replace ") + actionName(action);
    for (const std::string& line : log)
      if (line == want) return true;
    return false;
  }
};

const PendingAction kAllActions[] = {PendingAction::Close, PendingAction::Open,
                                     PendingAction::OpenRecent, PendingAction::New,
                                     PendingAction::LoadDemo, PendingAction::Recover};

std::string argumentFor(PendingAction action) {
  if (action == PendingAction::OpenRecent) return "/designs/recent.cryostudio.json";
  if (action == PendingAction::LoadDemo) return "r290-chiller-1kw";
  return {};
}

// Test 6: the prompt policy for every PendingAction.
void promptPolicy() {
  for (PendingAction action : kAllActions) {
    const std::string name = actionName(action);

    {  // clean: runs at once, no prompt
      FakeShell shell;
      shell.path = "/designs/current.cryostudio.json";
      DocumentSession session;
      check(session.request(action, argumentFor(action)), name + ": a request is accepted");
      check(session.busy() && !session.promptOpen(), name + ": a request waits for resolve");
      const ActionOutcome outcome = session.resolve(shell.ports());
      check(outcome == ActionOutcome::Completed && shell.actionRan(action),
            name + ": clean runs the action");
      check(!session.busy() && shell.writes == 0, name + ": clean runs without a save");
    }

    {  // modified, Save to the existing path: saves, then runs
      FakeShell shell;
      shell.path = "/designs/current.cryostudio.json";
      shell.dirty = true;
      DocumentSession session;
      session.request(action, argumentFor(action));
      check(session.resolve(shell.ports()) == ActionOutcome::Prompted && session.promptOpen() &&
                !shell.actionRan(action),
            name + ": modified opens the prompt and waits");
      check(session.resolve(shell.ports()) == ActionOutcome::Idle && !shell.actionRan(action),
            name + ": resolve does nothing while the prompt is open");
      const ActionOutcome outcome = session.answer(PromptChoice::Save, shell.ports());
      check(outcome == ActionOutcome::Completed && shell.writes == 1 && shell.saveDialogs == 0 &&
                shell.actionRan(action),
            name + ": Save writes the existing path, then runs the action");
      check(!session.busy() && !session.promptOpen(), name + ": Save leaves nothing queued");
    }

    {  // modified, Untitled, Save with the dialog cancelled: cancels
      FakeShell shell;
      shell.dirty = true;
      shell.saveDialogAnswer.reset();
      DocumentSession session;
      session.request(action, argumentFor(action));
      session.resolve(shell.ports());
      const ActionOutcome outcome = session.answer(PromptChoice::Save, shell.ports());
      check(outcome == ActionOutcome::Cancelled && shell.saveDialogs == 1 && shell.writes == 0 &&
                !shell.actionRan(action) && shell.dirty && !shell.path.has_value(),
            name + ": Save on Untitled with the dialog cancelled cancels the action");
      check(!session.busy(), name + ": a cancelled save drops the request");
    }

    {  // modified, Untitled, Save through the dialog: saves to the chosen path, then runs
      FakeShell shell;
      shell.dirty = true;
      DocumentSession session;
      session.request(action, argumentFor(action));
      session.resolve(shell.ports());
      const ActionOutcome outcome = session.answer(PromptChoice::Save, shell.ports());
      check(outcome == ActionOutcome::Completed && shell.saveDialogs == 1 && shell.writes == 1 &&
                shell.actionRan(action),
            name + ": Save on Untitled asks for a path, writes, then runs the action");
    }

    {  // modified, Save whose write fails: cancels
      FakeShell shell;
      shell.path = "/designs/current.cryostudio.json";
      shell.dirty = true;
      shell.writeSucceeds = false;
      DocumentSession session;
      session.request(action, argumentFor(action));
      session.resolve(shell.ports());
      const ActionOutcome outcome = session.answer(PromptChoice::Save, shell.ports());
      check(outcome == ActionOutcome::Cancelled && !shell.actionRan(action) && shell.dirty &&
                shell.errors == 1,
            name + ": a failed save cancels the action and reports the error");
    }

    {  // modified, Don't Save: runs without a write
      FakeShell shell;
      shell.path = "/designs/current.cryostudio.json";
      shell.dirty = true;
      DocumentSession session;
      session.request(action, argumentFor(action));
      session.resolve(shell.ports());
      const ActionOutcome outcome = session.answer(PromptChoice::DontSave, shell.ports());
      check(outcome == ActionOutcome::Completed && shell.writes == 0 && shell.actionRan(action),
            name + ": Don't Save runs the action without writing");
    }

    {  // modified, Cancel: nothing changes
      FakeShell shell;
      shell.path = "/designs/current.cryostudio.json";
      shell.dirty = true;
      DocumentSession session;
      session.request(action, argumentFor(action));
      session.resolve(shell.ports());
      const ActionOutcome outcome = session.answer(PromptChoice::Cancel, shell.ports());
      check(outcome == ActionOutcome::Cancelled && shell.writes == 0 && shell.replaces == 0 &&
                shell.closes == 0 && shell.dirty &&
                shell.path == std::optional<std::string>{"/designs/current.cryostudio.json"},
            name + ": Cancel leaves the design and path unchanged");
      check(!session.busy() && !session.promptOpen(), name + ": Cancel drops the request");
    }
  }

  {  // a second request while one is pending or prompting is ignored
    FakeShell shell;
    shell.dirty = true;
    DocumentSession session;
    check(session.request(PendingAction::New), "first request accepted");
    check(!session.request(PendingAction::Close), "a second request while queued is ignored");
    session.resolve(shell.ports());
    check(session.promptOpen() && !session.request(PendingAction::Close),
          "a second close request while the prompt is open is ignored");
    check(session.pending().has_value() && session.pending()->action == PendingAction::New,
          "the first request is the one kept");
    check(session.answer(PromptChoice::Cancel, shell.ports()) == ActionOutcome::Cancelled &&
              session.request(PendingAction::Close),
          "a request is accepted again once the prompt is answered");
  }

  {  // answer without an open prompt is a no-op
    FakeShell shell;
    DocumentSession session;
    check(session.answer(PromptChoice::DontSave, shell.ports()) == ActionOutcome::Idle &&
              shell.replaces == 0,
          "answer with no prompt does nothing");
    check(session.resolve(shell.ports()) == ActionOutcome::Idle, "resolve with no request is idle");
  }
}

// Test 6: the three title formats.
void titles() {
  using cryostudio::formatWindowTitle;
  check(formatWindowTitle(std::nullopt, false) == "Untitled - Cryo Studio",
        "clean Untitled title");
  check(formatWindowTitle(std::nullopt, true) == "Untitled* - Cryo Studio",
        "modified Untitled title");
  const std::optional<std::string> path{"/home/user/designs/test-a.cryostudio.json"};
  check(formatWindowTitle(path, false) == "test-a.cryostudio.json - Cryo Studio",
        "clean file title shows the file name only");
  check(formatWindowTitle(path, true) == "test-a.cryostudio.json* - Cryo Studio",
        "modified file title");
  check(formatWindowTitle(std::nullopt, true, path) ==
            "test-a.cryostudio.json (recovered)* - Cryo Studio",
        "recovered title shows the original file name");
  check(formatWindowTitle(std::optional<std::string>{"/x/b.json"}, true, path) ==
            "b.json* - Cryo Studio",
        "a real path wins over the recovered origin");
  const std::optional<std::string> utf8{"/tmp/\xE5\x90\xAF\xE5\x8A\xA8.cryostudio.json"};
  check(formatWindowTitle(utf8, false) == "\xE5\x90\xAF\xE5\x8A\xA8.cryostudio.json - Cryo Studio",
        "a UTF-8 file name is kept byte for byte");
  check(cryostudio::documentDisplayName(std::nullopt) == "Untitled", "display name of no path");
}

// Test 7: each hook fires once per completed replace and save.
void lifecycleHooks() {
  FakeShell shell;
  shell.path = "/designs/start.cryostudio.json";
  DocumentSession session;
  shell.record(session);
  const DocumentPorts ports = shell.ports();

  const PendingAction replaces[] = {PendingAction::Open, PendingAction::OpenRecent,
                                    PendingAction::New, PendingAction::LoadDemo,
                                    PendingAction::Recover};
  for (PendingAction action : replaces) {
    shell.log.clear();
    session.request(action, argumentFor(action));
    check(session.resolve(ports) == ActionOutcome::Completed,
          std::string(actionName(action)) + ": completes");
    const std::string kind = kindName(*cryostudio::documentEventKind(action));
    const std::vector<std::string> want = {"before " + kind,
                                           std::string("replace ") + actionName(action),
                                           "after " + kind};
    check(shell.log == want, std::string(actionName(action)) +
                                 ": logs before, the replace, then after, once each, with its kind");
  }

  {  // event paths: Open carries the old path and the opened file
    FakeShell paths;
    paths.path = "/designs/old.cryostudio.json";
    DocumentSession pathSession;
    std::vector<DocumentEvent> before, after;
    pathSession.beforeDocumentReplace.push_back([&](const DocumentEvent& e) { before.push_back(e); });
    pathSession.afterDocumentReplaced.push_back([&](const DocumentEvent& e) { after.push_back(e); });
    pathSession.request(PendingAction::Open);
    pathSession.resolve(paths.ports());
    check(before.size() == 1 && after.size() == 1 &&
              before[0].previousPath == std::optional<std::string>{"/designs/old.cryostudio.json"} &&
              before[0].newPath == std::optional<std::string>{"/designs/opened.cryostudio.json"} &&
              after[0].newPath == std::optional<std::string>{"/designs/opened.cryostudio.json"},
          "Open's events carry the previous and the opened path");
    before.clear();
    after.clear();
    pathSession.request(PendingAction::New);
    pathSession.resolve(paths.ports());
    check(before.size() == 1 && after.size() == 1 && !before[0].newPath.has_value() &&
              !after[0].newPath.has_value() &&
              after[0].previousPath == std::optional<std::string>{"/designs/opened.cryostudio.json"},
          "New's events go to Untitled");
  }

  {  // a failed Open logs before only
    shell.log.clear();
    shell.replaceSucceeds = false;
    session.request(PendingAction::Open);
    check(session.resolve(ports) == ActionOutcome::Failed, "a failed Open reports failure");
    check(shell.log == std::vector<std::string>{"before Open"}, "a failed Open logs before only");
    shell.replaceSucceeds = true;
  }

  {  // an Open whose dialog is cancelled logs nothing
    shell.log.clear();
    shell.openDialogAnswer.reset();
    session.request(PendingAction::Open);
    check(session.resolve(ports) == ActionOutcome::Cancelled && shell.log.empty(),
          "a cancelled Open dialog logs nothing");
    shell.openDialogAnswer = "/designs/opened.cryostudio.json";
  }

  {  // a Cancel logs nothing
    shell.log.clear();
    shell.dirty = true;
    session.request(PendingAction::New);
    session.resolve(ports);
    session.answer(PromptChoice::Cancel, ports);
    check(shell.log.empty(), "a cancelled prompt logs nothing");
  }

  {  // Close and Exit run no replace hook
    shell.log.clear();
    shell.dirty = false;
    session.request(PendingAction::Close);
    session.resolve(ports);
    check(shell.log == std::vector<std::string>{"close"}, "Close runs no lifecycle hook");
  }

  {  // Save logs afterDocumentSaved once; Save As carries both paths
    shell.path = "/designs/a.cryostudio.json";
    shell.dirty = true;
    shell.log.clear();
    check(session.save(SaveMode::Save, ports) == SaveOutcome::Saved, "Save succeeds");
    check(shell.log == std::vector<std::string>{"write /designs/a.cryostudio.json",
                                                "saved Save /designs/a.cryostudio.json -> "
                                                "/designs/a.cryostudio.json"},
          "Save logs afterDocumentSaved once, after the write");

    shell.log.clear();
    shell.saveDialogAnswer = "/designs/b.cryostudio.json";
    check(session.save(SaveMode::SaveAs, ports) == SaveOutcome::Saved && shell.saveDialogs == 1,
          "Save As always asks for a path");
    check(shell.log == std::vector<std::string>{"write /designs/b.cryostudio.json",
                                                "saved SaveAs /designs/a.cryostudio.json -> "
                                                "/designs/b.cryostudio.json"},
          "Save As logs afterDocumentSaved once and carries both paths");
  }

  {  // a failed save and a cancelled Save As log nothing
    shell.log.clear();
    shell.writeSucceeds = false;
    check(session.save(SaveMode::Save, ports) == SaveOutcome::Failed && shell.log.empty(),
          "a failed save logs nothing");
    shell.writeSucceeds = true;
    shell.saveDialogAnswer.reset();
    check(session.save(SaveMode::SaveAs, ports) == SaveOutcome::Cancelled && shell.log.empty(),
          "a cancelled Save As logs nothing");
  }

  {  // the prompt's Save fires afterDocumentSaved, then the replace hooks
    FakeShell order;
    order.path = "/designs/p.cryostudio.json";
    order.dirty = true;
    DocumentSession orderSession;
    order.record(orderSession);
    orderSession.request(PendingAction::New);
    orderSession.resolve(order.ports());
    orderSession.answer(PromptChoice::Save, order.ports());
    const std::vector<std::string> want = {
        "write /designs/p.cryostudio.json",
        "saved Save /designs/p.cryostudio.json -> /designs/p.cryostudio.json", "before New",
        "replace New", "after New"};
    check(order.log == want, "prompt Save: saved hook, then before, replace and after");
  }

  {  // hooks run in registration order
    DocumentSession ordered;
    std::vector<int> calls;
    ordered.beforeDocumentReplace.push_back([&](const DocumentEvent&) { calls.push_back(1); });
    ordered.beforeDocumentReplace.push_back([&](const DocumentEvent&) { calls.push_back(2); });
    FakeShell quiet;
    ordered.request(PendingAction::New);
    ordered.resolve(quiet.ports());
    check(calls == std::vector<int>{1, 2}, "before hooks run in registration order");
  }

  {  // a hook that registers another hook in the same list: the new one runs from the next event
    DocumentSession growing;
    std::vector<int> calls;
    growing.afterDocumentReplaced.push_back([&](const DocumentEvent&) {
      calls.push_back(1);
      for (int i = 0; i < 8; ++i)  // enough to force the vector to reallocate
        growing.afterDocumentReplaced.push_back([&](const DocumentEvent&) { calls.push_back(2); });
    });
    FakeShell quiet;
    growing.request(PendingAction::New);
    growing.resolve(quiet.ports());
    check(calls == std::vector<int>{1}, "a hook registered while hooks run waits for the next event");
    calls.clear();
    growing.request(PendingAction::New);
    growing.resolve(quiet.ports());
    check(calls.size() == 9 && calls.front() == 1, "the registered hooks run on the next event");
  }
}

std::string utf8(const std::filesystem::path& path) {
  const auto text = path.u8string();
  return std::string(text.begin(), text.end());
}

void stateDirectory(const std::filesystem::path& root) {
  const auto override = root / u8"\u00c9tat local";
  check(cryostudio::resolveStateDirectory(utf8(override), false) == override &&
            cryostudio::resolveStateDirectory(utf8(override), true) == override,
        "an explicit UTF-8 state directory overrides ambient and frame-limited modes");
  check(cryostudio::resolveStateDirectory({}, true).empty(),
        "frame-limited mode ignores ambient recent state without an override");
#ifdef _WIN32
  const wchar_t* previous = _wgetenv(L"APPDATA");
  const std::wstring saved = previous ? previous : L"";
  check(_wputenv_s(L"APPDATA", override.c_str()) == 0, "set wide APPDATA fixture");
  check(cryostudio::resolveStateDirectory({}, false) == override / "CryoStudio",
        "default state directory reads the wide APPDATA value");
  check(_wputenv_s(L"APPDATA", saved.c_str()) == 0, "restore APPDATA fixture");
#else
  // Environment changes are local to this test process; restore both on the way out anyway.
  struct EnvGuard {
    std::optional<std::string> xdg, home;
    EnvGuard() {
      if (const char* v = std::getenv("XDG_STATE_HOME")) xdg = v;
      if (const char* v = std::getenv("HOME")) home = v;
    }
    ~EnvGuard() {
      if (xdg) setenv("XDG_STATE_HOME", xdg->c_str(), 1); else unsetenv("XDG_STATE_HOME");
      if (home) setenv("HOME", home->c_str(), 1); else unsetenv("HOME");
    }
  } guard;
  check(setenv("XDG_STATE_HOME", override.c_str(), 1) == 0, "set XDG state fixture");
  check(cryostudio::resolveStateDirectory({}, false) == override / "CryoStudio",
        "default state directory prefers XDG_STATE_HOME");
  check(unsetenv("XDG_STATE_HOME") == 0 && setenv("HOME", root.c_str(), 1) == 0,
        "set HOME state fallback fixture");
  check(cryostudio::resolveStateDirectory({}, false) == root / ".local/state/CryoStudio",
        "default state directory falls back to HOME");
  const auto homeState = root / ".local/state/CryoStudio";
  for (const char* bad : {"", "relative/state", "./state", "state"}) {
    setenv("XDG_STATE_HOME", bad, 1);
    check(cryostudio::resolveStateDirectory({}, false) == homeState,
          std::string("a relative or empty XDG_STATE_HOME ('") + bad + "') is ignored for HOME");
  }
  setenv("XDG_STATE_HOME", (root / "xdg/").c_str(), 1);
  check(cryostudio::resolveStateDirectory({}, false) == root / "xdg" / "CryoStudio",
        "an absolute XDG_STATE_HOME with a trailing slash does not double");
  unsetenv("XDG_STATE_HOME");
  for (const char* bad : {"", "relative-home", "./home"}) {
    setenv("HOME", bad, 1);
    check(cryostudio::resolveStateDirectory({}, false).empty(),
          std::string("a relative or empty HOME ('") + bad + "') gives no default state folder");
  }
  setenv("XDG_STATE_HOME", "relative/state", 1);
  check(cryostudio::resolveStateDirectory({}, false).empty(),
        "relative XDG_STATE_HOME and relative HOME give no default state folder");
  unsetenv("HOME");
  check(cryostudio::resolveStateDirectory({}, false).empty(), "no HOME gives no default");
  check(cryostudio::resolveStateDirectory(utf8(override), false) == override,
        "an explicit override needs no environment");
#endif
}

#ifndef _WIN32
std::string readAll(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
#endif

// Ruling 28: reading the list never stops or blocks startup, and a recent.json that is not a
// regular file is left alone. Negative control: against the old load() body the directory case
// terminates the process with std::ios_base::failure and the FIFO case hangs.
void damagedRecentFiles(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  std::string error;
  const auto first = root / "keep-1.json";
  const auto second = root / "keep-2.json";

  {  // recent.json is a directory
    const auto state = root / "dir-state";
    fs::create_directories(state / "recent.json");
    RecentFiles recent;
    bool threw = false;
    try { recent.load(state); } catch (...) { threw = true; }
    check(!threw && recent.paths().empty(), "recent.json as a directory loads as empty, no throw");
    check(recent.record(utf8(first), error) && error.empty() &&
              recent.record(utf8(second), error) && error.empty(),
          "recording with a directory at recent.json reports no error");
    check(recent.paths() == std::vector<std::string>{utf8(second), utf8(first)},
          "the list lives in memory when recent.json is a directory");
    check(fs::is_directory(state / "recent.json") && fs::is_empty(state / "recent.json") &&
              std::distance(fs::directory_iterator(state), fs::directory_iterator()) == 1,
          "a directory at recent.json is not replaced and leaves no temporary file");
    std::string removeError;
    check(recent.removeMissing(utf8(root / "gone.json"), removeError) && removeError.empty(),
          "removing a missing entry with a directory at recent.json reports no error");
  }

#ifndef _WIN32
  {  // recent.json is a FIFO: opening it for reading would block forever
    const auto state = root / "fifo-state";
    fs::create_directories(state);
    const auto fifo = state / "recent.json";
    if (mkfifo(fifo.c_str(), 0600) != 0) {
      check(false, "create a FIFO fixture");
    } else {
      alarm(15);  // a regression kills this test with SIGALRM instead of hanging the battery
      RecentFiles recent;
      bool threw = false;
      try { recent.load(state); } catch (...) { threw = true; }
      alarm(0);
      check(!threw && recent.paths().empty(), "recent.json as a FIFO loads as empty, no throw");
      alarm(15);
      const bool recorded = recent.record(utf8(first), error);
      alarm(0);
      struct stat info {};
      check(recorded && error.empty() && recent.paths().size() == 1,
            "recording with a FIFO at recent.json reports no error");
      check(::stat(fifo.c_str(), &info) == 0 && S_ISFIFO(info.st_mode),
            "a FIFO at recent.json is not replaced");
    }
  }
  {  // a regular file the process cannot read is not replaced by a shorter list
    const auto state = root / "unreadable-state";
    fs::create_directories(state);
    const auto file = state / "recent.json";
    const std::string content = nlohmann::json::array({utf8(first), utf8(second)}).dump();
    std::ofstream(file, std::ios::binary) << content;
    ::chmod(file.c_str(), 0);
    if (std::ifstream(file, std::ios::binary)) {
      ::chmod(file.c_str(), 0600);  // running as root: permissions do not apply, nothing to test
    } else {
      RecentFiles recent;
      recent.load(state);
      check(recent.paths().empty() && recent.record(utf8(root / "new.json"), error) && error.empty(),
            "an unreadable recent.json loads as empty and recording does not fail");
      ::chmod(file.c_str(), 0600);
      check(readAll(file) == content, "an unreadable recent.json is not replaced");
    }
  }
#endif

  {  // a partly valid list keeps its valid entries
    const auto state = root / "partial-state";
    fs::create_directories(state);
    // The folder goes in as JSON text (escaped: on Windows it holds backslashes), without its closing
    // quote; the rest of the entry, with a raw 0xff byte that dump() would refuse, is appended by hand.
    std::string openEntry = nlohmann::json(utf8(root)).dump();
    openEntry.pop_back();
    std::string text = "[" + nlohmann::json(utf8(first)).dump() + "," + openEntry +
                       "/bad\xff.json\",7,null,\"relative.json\"," +
                       nlohmann::json(utf8(second)).dump() + "]";
    std::ofstream(state / "recent.json", std::ios::binary) << text;
    RecentFiles recent;
    recent.load(state);
    check(recent.paths() == std::vector<std::string>{utf8(first), utf8(second)},
          "one invalid UTF-8 entry, a number, null and a relative path drop only themselves");
    std::ofstream(state / "recent.json", std::ios::binary)
        << "[" << nlohmann::json(utf8(first)).dump() << ",\"\xc0\xaf\"]";
    recent.load(state);
    check(recent.paths() == std::vector<std::string>{utf8(first)}, "an overlong UTF-8 entry is dropped");
    // A genuine U+FFFD in a valid UTF-8 file is a real path character and survives a round trip.
    // The file holds the path with a forward slash; the loader returns it through lexically_normal and
    // make_preferred, so the expectation is the same path built by std::filesystem (the platform's
    // separator), through the same utf8() helper as the other cases.
    const std::string withReplacement = utf8(root) + "/odd-\xEF\xBF\xBD.json";
    const std::string expectedReplacement = utf8(root / u8"odd-\uFFFD.json");
    std::ofstream(state / "recent.json", std::ios::binary)
        << nlohmann::json::array({withReplacement}).dump();
    recent.load(state);
    check(recent.paths() == std::vector<std::string>{expectedReplacement},
          "a genuine U+FFFD in valid UTF-8 is kept, not dropped as repair debris");
  }

  {  // an unparseable file gives an empty list, and the next record replaces it
    const auto state = root / "garbage-state";
    fs::create_directories(state);
    for (const char* garbage : {"{broken", "", "[\"/a\"] trailing", "{\"recent\": []}", "\x01\x02"}) {
      std::ofstream(state / "recent.json", std::ios::binary) << garbage;
      RecentFiles recent;
      recent.load(state);
      check(recent.paths().empty(), std::string("unparseable or foreign recent.json is empty: ") + garbage);
      check(recent.record(utf8(first), error) && error.empty(), "record after an unparseable file");
      RecentFiles again;
      again.load(state);
      check(again.paths() == std::vector<std::string>{utf8(first)},
            "the next record replaces an unparseable recent.json with a valid list");
    }
  }

  {  // a long list is capped at ten, an exact duplicate moves to the front, no temp file remains
    const auto state = root / "long-state";
    fs::create_directories(state);
    nlohmann::json many = nlohmann::json::array();
    for (int i = 0; i < 15; ++i) many.push_back(utf8(root / ("long-" + std::to_string(i) + ".json")));
    std::ofstream(state / "recent.json", std::ios::binary) << many.dump();
    RecentFiles recent;
    recent.load(state);
    check(recent.paths().size() == 10 && recent.paths().front() == many[0].get<std::string>(),
          "a 15-entry file loads capped at ten, newest first");
    const std::string again = recent.paths()[3];
    check(recent.record(again, error), "re-record an existing entry");
    check(recent.paths().front() == again && recent.paths().size() == 10 &&
              std::count(recent.paths().begin(), recent.paths().end(), again) == 1,
          "an exact duplicate moves to the front without a second copy");
    int leftovers = 0;
    for (const auto& entry : fs::directory_iterator(state)) {
      if (entry.path().filename().string() != "recent.json") ++leftovers;
    }
    check(leftovers == 0, "a save leaves no temporary file beside recent.json");
  }
}

// Spec test 6: a case-only twin of an entry that survives the cut. Off Windows the two paths are
// two entries; on Windows (CompareStringOrdinal) they are one.
void asciiCaseTwin(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const auto state = root / "case-state";
  RecentFiles recent;
  recent.load(state);
  std::string error;
  const auto lowerDir = root / "d";
  const auto upperDir = root / "D";
  for (int i = 1; i <= 11; ++i) {
    check(recent.record(utf8(lowerDir / ("file" + std::to_string(i) + ".json")), error), error);
  }
  check(recent.record(utf8(upperDir / "File5.json"), error), error);
  const auto has = [&](const fs::path& path) {
    return std::count(recent.paths().begin(), recent.paths().end(), utf8(path)) == 1;
  };
  check(recent.paths().size() == 10 && recent.paths().front() == utf8(upperDir / "File5.json"),
        "the case twin is newest and the list stays at ten");
#ifdef _WIN32
  check(!has(lowerDir / "file5.json"), "Windows: ASCII case twins are one entry");
  check(recent.paths().back() == utf8(lowerDir / "file2.json"),
        "Windows: the merged twin freed a slot, so file2 is last");
#else
  check(has(lowerDir / "file5.json") && has(upperDir / "File5.json"),
        "off Windows ASCII case twins are two entries");
  check(recent.paths().back() == utf8(lowerDir / "file3.json"),
        "off Windows file1 and file2 fell off the list, so file3 is last");
#endif
}

// Ruling 28: a recent entry whose file is gone is reported and dropped before the save prompt and
// before any before-replace hook, so a modified design is never asked "Save changes?" for it.
void staleEntryBeforePrompt(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const auto state = root / "stale-state";
  const auto alive = root / "alive.json";
  const auto gone = root / "gone.json";
  std::ofstream(alive) << "design";
  RecentFiles recent;
  recent.load(state);
  std::string error;
  check(recent.record(utf8(alive), error) && recent.record(utf8(gone), error), "record stale fixture");

  DocumentSession session;
  FakeShell shell;
  shell.dirty = true;
  shell.record(session);
  std::vector<std::string> reported;
  auto ports = shell.ports();
  ports.reportError = [&](const std::string& text) { reported.push_back(text); };

  check(!session.requestOpenRecent(utf8(gone), recent, ports), "a stale entry is not queued");
  check(!session.busy() && !session.promptOpen() && session.resolve(ports) == ActionOutcome::Idle,
        "a stale entry opens no save prompt for a modified design");
  check(shell.log.empty() && shell.replaces == 0 && shell.saveDialogs == 0,
        "a stale entry runs no before-replace hook and no replace");
  check(reported.size() == 1 && reported[0].find("gone.json") != std::string::npos,
        "a stale entry is reported once");
  check(recent.paths() == std::vector<std::string>{utf8(alive)}, "a stale entry is dropped");
  RecentFiles reloaded;
  reloaded.load(state);
  check(reloaded.paths() == recent.paths(), "dropping a stale entry is persisted");

  // The window menu used to hand in a reference into recent.paths(). A stale entry that is not
  // the last row must be dropped without reading the vector it erases from (ASan container-overflow
  // when this was a const reference and the caller kept iterating).
  {
    const auto goneA = root / "gone-a.json";
    const auto goneB = root / "gone-b.json";
    RecentFiles aliased;
    aliased.load(root / "alias-state");
    check(aliased.record(utf8(alive), error) && aliased.record(utf8(goneB), error) &&
              aliased.record(utf8(goneA), error),
          "record alias fixture");
    check(aliased.paths().front() == utf8(goneA), "the stale entry is the first row");
    std::vector<std::string> aliasReports;
    auto aliasPorts = shell.ports();
    aliasPorts.reportError = [&](const std::string& text) { aliasReports.push_back(text); };
    check(!session.requestOpenRecent(aliased.paths()[0], aliased, aliasPorts),
          "a stale entry passed by reference into the list is not queued");
    check(aliased.paths() == std::vector<std::string>{utf8(goneB), utf8(alive)} &&
              aliasReports.size() == 1 && aliasReports[0].find("gone-a.json") != std::string::npos &&
              !session.busy(),
          "dropping the aliased first row leaves the other rows intact and names the right file");
    std::string removeError;
    check(aliased.removeMissing(aliased.paths()[0], removeError) &&
              aliased.paths() == std::vector<std::string>{utf8(alive)},
          "removeMissing given a reference into the list erases that entry only");
  }

  // A live entry still goes through the prompt and the hooks, in order.
  check(session.requestOpenRecent(utf8(alive), recent, ports), "a live entry is queued");
  check(session.resolve(ports) == ActionOutcome::Prompted && shell.log.empty(),
        "a live entry on a modified design prompts first");
  check(session.answer(PromptChoice::DontSave, ports) == ActionOutcome::Completed &&
            shell.log == std::vector<std::string>{"before OpenRecent", "replace OpenRecent",
                                                  "after OpenRecent"},
        "a live entry runs before hook, replace, after hook");
}

void recentFiles() {
  namespace fs = std::filesystem;
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto root = fs::temp_directory_path() / ("cryostudio-recent-test-" + std::to_string(suffix));
  if (!fs::create_directory(root)) {
    check(false, "create a fresh temporary recent-file test root");
    return;
  }
  struct Cleanup {
    const fs::path& root;
    ~Cleanup() { std::error_code ignored; fs::remove_all(root, ignored); }
  } cleanup{root};

  stateDirectory(root);
  const auto state = root / u8"\u00c9tat local";
  RecentFiles recent;
  recent.load(state);
  check(recent.paths().empty() && !fs::exists(state), "loading absent auxiliary state is read-only");
  std::string error;
  for (int i = 0; i < 11; ++i) {
    const auto path = root / ("design-" + std::to_string(i) + ".json");
    check(recent.record(utf8(path), error), "record recent path: " + error);
  }
  check(recent.paths().size() == 10 && recent.paths().front() == utf8(root / "design-10.json") &&
            recent.paths().back() == utf8(root / "design-1.json"), "newest ten paths kept in order");

  const auto upper = root / u8"\u00c9preuve.json";
  const auto lower = root / u8"\u00e9preuve.json";
  std::ofstream(lower) << "malformed design";
  check(recent.record(utf8(upper), error) && recent.record(utf8(lower), error),
        "record two case-related UTF-8 paths");
  check(recent.paths().size() == 10 && recent.paths().front() == utf8(lower),
        "newest Unicode path remains first");
#ifdef _WIN32
  check(recent.paths()[1] == utf8(root / "design-10.json"),
        "Windows ordinal case comparison deduplicates a non-ASCII spelling");
#else
  check(recent.paths()[1] == utf8(upper), "POSIX compares Unicode paths case-sensitively");
#endif

  RecentFiles reopened;
  reopened.load(state);
  check(reopened.paths() == recent.paths(), "recent.json reloads exact UTF-8 paths in order");
  check(reopened.removeMissing(utf8(lower), error) && reopened.paths() == recent.paths(),
        "a failed open of an existing malformed design retains its entry");
  fs::remove(lower);
  check(reopened.removeMissing(utf8(lower), error) && reopened.paths().size() == 9,
        "a confirmed missing design is removed");
  recent.load(state);
  check(recent.paths() == reopened.paths(), "removal is persisted");

  const auto alias = root / "folder" / ".." / upper.filename();
  const auto last = root / "last.json";
  std::string nulPath = utf8(root / "invalid.json");
  nulPath.append("\0suffix", 7);
  std::ofstream(state / "recent.json") << nlohmann::json::array({
      utf8(alias), "relative.json", 4, nulPath, utf8(upper), utf8(lower), utf8(last)}).dump();
  recent.load(state);
  std::vector<std::string> expected{utf8(upper)};
#ifndef _WIN32
  expected.push_back(utf8(lower));
#endif
  expected.push_back(utf8(last));
  check(recent.paths() == expected,
        "mixed recent.json skips invalid paths, normalizes aliases, and keeps the newest spelling");

  std::ofstream(state / "recent.json") << "{broken";
  recent.load(state);
  check(recent.paths().empty(), "a malformed recent.json starts with an empty list");
  const auto blocked = root / "state-file";
  std::ofstream(blocked) << "occupied";
  recent.load(blocked);
  check(!recent.record(utf8(lower), error) && !error.empty() &&
            recent.paths() == std::vector<std::string>{utf8(lower)} && fs::is_regular_file(blocked),
        "persistence failure retains the in-memory entry and reports the file error");
  recent.load({});
  check(recent.record(utf8(lower), error) && recent.paths().empty(),
        "disabled recent state ignores path updates");

  damagedRecentFiles(root);
  asciiCaseTwin(root);
  staleEntryBeforePrompt(root);
}

// ---- E17 1A.4: autosave and recovery (spec 1A test 8, and the autosave part of test 7) ---------
//
// Everything here runs on Windows (CreateFileW share 0) and on POSIX (flock) alike, as D-E17-12
// and [F] ruling 9 require: one process holds two sessions, and both locks are exclusive between
// two opens in the same process (a share-0 handle; a flock on a second open file description).

using cryostudio::AutosaveSession;
using cryostudio::AutosaveTickInputs;
using cryostudio::AutosaveTickResult;

std::string readFileBytes(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeFileBytes(const std::filesystem::path& path, const std::string& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << bytes;
}

std::vector<std::string> fileNames(const std::filesystem::path& dir) {
  std::vector<std::string> names;
  std::error_code error;
  for (std::filesystem::directory_iterator it(dir, error), end; !error && it != end;
       it.increment(error)) {
    names.push_back(utf8(it->path().filename()));
  }
  std::sort(names.begin(), names.end());
  return names;
}

bool anyNameContains(const std::filesystem::path& dir, const std::string& part) {
  for (const std::string& name : fileNames(dir))
    if (name.find(part) != std::string::npos) return true;
  return false;
}

bool waitUntil(const std::function<bool()>& done, int timeoutMs = 10000) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  while (!done()) {
    if (std::chrono::steady_clock::now() > deadline) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return true;
}

bool waitIdle(const AutosaveSession& session) {
  return waitUntil([&] { return !session.writeInFlight(); });
}

// A scripted document: the dirty bit, the key and the bytes, with call counts.
struct FakeDocument {
  bool dirty{false};
  std::string key{"k0"};
  std::string bytes{"{\"version\":5}\n"};
  int serializes{0};
  int keys{0};
  std::optional<std::string> originalPath{"/designs/a.cryostudio.json"};

  AutosaveTickInputs at(double now, bool itemActive = false) {
    AutosaveTickInputs in;
    in.now = now;
    in.itemActive = itemActive;
    in.modified = [this] { return dirty; };
    in.documentKey = [this] {
      ++keys;
      return key;
    };
    in.serialize = [this] {
      ++serializes;
      return bytes;
    };
    in.originalPath = originalPath;
    return in;
  }
};

// Test 8, scheduler and writer half: the interval, the four conditions, the write order, a delete
// during a write, and the clean-exit delete order.
void autosaveScheduler(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  using namespace std::chrono_literals;
  check(cryostudio::autosaveIntervalSeconds(0.0) == 60.0 &&
            cryostudio::autosaveIntervalSeconds(1.2) == 60.0 &&
            cryostudio::autosaveIntervalSeconds(2.0) == 100.0 &&
            cryostudio::autosaveIntervalSeconds(-1.0) == 60.0 &&
            cryostudio::autosaveIntervalSeconds(std::nan("")) == 60.0,
        "interval is max(60 s, 50 x serialize time) (D-E17-1)");

  const fs::path state = root / u8"autosave état 状態";
  {
    AutosaveSession off;
    std::string error;
    FakeDocument doc;
    doc.dirty = true;
    check(off.start({}, 0.0, error) && !off.enabled() && error.empty(),
          "an empty state directory turns autosave off without an error");
    check(off.tick(doc.at(1000.0)) == AutosaveTickResult::Disabled && doc.serializes == 0 &&
              off.scan() == 0,
          "a disabled session neither serializes nor scans");
  }
  check(!fs::exists(state), "a disabled session creates nothing");

  AutosaveSession session;
  std::string error;
  check(session.start(state, 10.0, error) && session.enabled(), "autosave starts: " + error);
  const fs::path dir = state / "autosave";
  check(session.directory() == dir, "the autosave folder is <state>/autosave");
  const std::string id = session.sessionId();
  check(!id.empty() && id.find('-') != std::string::npos, "the session id is <pid>-<start time>");
  const fs::path autosaveFile = dir / cryostudio::autosaveFileName(id);
  const fs::path metaFile = dir / cryostudio::autosaveMetaFileName(id);
  const fs::path lockFile = dir / cryostudio::autosaveLockFileName(id);
  check(cryostudio::autosaveFileName(id) == "session-" + id + ".autosave.cryostudio.json" &&
            cryostudio::autosaveMetaFileName(id) == "session-" + id + ".meta.json" &&
            cryostudio::autosaveLockFileName(id) == "session-" + id + ".lock",
        "the spec's file names");
  check(fileNames(dir) == std::vector<std::string>{utf8(lockFile.filename())},
        "a new session holds its lock and nothing else");
#ifndef _WIN32
  check((fs::status(dir).permissions() & fs::perms::all) == fs::perms::owner_all &&
            (fs::status(state).permissions() & fs::perms::all) == fs::perms::owner_all,
        "the state and autosave folders this app creates are private to their owner");
#endif

  FakeDocument doc;
  check(session.tick(doc.at(30.0)) == AutosaveTickResult::NotDue && doc.keys == 0,
        "nothing is due before the 60 s floor");
  // E17 ruling 12: a plain launch is clean and never autosaves.
  check(session.tick(doc.at(1000.0)) == AutosaveTickResult::Clean && doc.serializes == 0 &&
            doc.keys == 0 && !fs::exists(autosaveFile),
        "a clean design is never autosaved");
  check(session.tick(doc.at(1000.5)) == AutosaveTickResult::NotDue,
        "after an idle check the next waits kRecheckSeconds");
  doc.dirty = true;
  check(session.tick(doc.at(1001.5, true)) == AutosaveTickResult::Busy && doc.serializes == 0,
        "no autosave while an item is active");
  check(session.tick(doc.at(1001.5)) == AutosaveTickResult::Queued && doc.serializes == 1,
        "a due, modified design with a new key is serialized once and queued");
  check(waitIdle(session), "the writer finishes");
  std::vector<cryostudio::AutosaveWriteReport> reports = session.takeReports();
  check(reports.size() == 1 && reports[0].ok && reports[0].bytes == doc.bytes.size() &&
            reports[0].intervalSeconds == 60.0,
        "one report per autosave, with its bytes and interval");
  check(readFileBytes(autosaveFile) == doc.bytes, "the autosave holds the serialized bytes");
  const std::optional<cryostudio::AutosaveMeta> meta =
      cryostudio::parseAutosaveMeta(readFileBytes(metaFile));
  check(meta.has_value() && meta->originalPath == doc.originalPath && meta->savedAt.size() == 20 &&
            meta->savedAt.back() == 'Z',
        "the meta holds {originalPath, savedAt}");
  check(!anyNameContains(dir, ".cryo-tmp-"), "a finished write leaves no temporary file");

  check(session.tick(doc.at(1001.5 + 59.0)) == AutosaveTickResult::NotDue,
        "the next autosave waits the interval");
  check(session.tick(doc.at(1001.5 + 61.0)) == AutosaveTickResult::Unchanged &&
            doc.serializes == 1,
        "an unchanged key is not written again");
  doc.key = "k1";
  doc.bytes = "{\"version\":5,\"x\":1}\n";
  check(session.tick(doc.at(1063.5)) == AutosaveTickResult::Queued && waitIdle(session) &&
            readFileBytes(autosaveFile) == doc.bytes,
        "a changed key is written at the next due tick");

  // The interval follows the serialize time measured on this thread: 1.3 s gives at least 65 s.
  doc.key = "k2";
  AutosaveTickInputs slow = doc.at(2000.0);
  slow.serialize = [&doc] {
    std::this_thread::sleep_for(1300ms);
    return doc.bytes;
  };
  check(session.tick(slow) == AutosaveTickResult::Queued && session.intervalSeconds() >= 65.0,
        "a 1.3 s serialize sets an interval of at least 65 s");
  check(waitIdle(session), "the writer finishes the slow autosave");
  doc.key = "k3";
  check(session.tick(doc.at(2064.0)) == AutosaveTickResult::NotDue,
        "the adaptive interval delays the next autosave beyond 60 s");
  check(session.tick(doc.at(2400.0)) == AutosaveTickResult::Queued && waitIdle(session),
        "the next autosave fires once the adaptive interval has passed");
  (void)session.takeReports();

  // No autosave while a write is in flight.
  std::atomic<bool> entered{false};
  session.setWriterHookForTest([&entered] {
    entered = true;
    std::this_thread::sleep_for(500ms);
  });
  doc.key = "k4";
  check(session.tick(doc.at(3000.0)) == AutosaveTickResult::Queued, "a held write is queued");
  check(waitUntil([&] { return entered.load(); }), "the writer takes the held write");
  doc.key = "k5";
  const int before = doc.serializes;
  check(session.writeInFlight() && session.tick(doc.at(5000.0)) == AutosaveTickResult::Busy &&
            doc.serializes == before,
        "no autosave while a write is in flight");
  check(waitIdle(session), "the held write finishes");

  // Test 8: delete during the write (500 ms writer delay). The delete waits for the write in
  // flight, then deletes the autosave and the meta.
  entered = false;
  doc.key = "k6";
  check(session.tick(doc.at(6000.0)) == AutosaveTickResult::Queued, "a second held write");
  check(waitUntil([&] { return entered.load(); }), "the writer takes the second held write");
  session.discardOwnAutosave();
  check(!session.writeInFlight() && !fs::exists(autosaveFile) && !fs::exists(metaFile),
        "no autosave file exists after the delete returns");
  check(!anyNameContains(dir, ".cryo-tmp-"), "the delete leaves no .cryo-tmp-* file");
  std::this_thread::sleep_for(700ms);
  check(!fs::exists(autosaveFile) && !fs::exists(metaFile),
        "the write that was in flight does not reappear after the delete");
  check(fs::exists(lockFile), "the lock is held for the life of the session (D-E17-12)");
  session.setWriterHookForTest({});
  check(session.tick(doc.at(6200.0)) == AutosaveTickResult::Queued && waitIdle(session) &&
            fs::exists(autosaveFile),
        "after a delete the same key is written again at the next due tick");

  // A serializer that throws queues nothing and reports the failure.
  doc.key = "k7";
  AutosaveTickInputs throwing = doc.at(7000.0);
  throwing.serialize = []() -> std::string { throw std::runtime_error("encode failed"); };
  (void)session.takeReports();
  check(session.tick(throwing) == AutosaveTickResult::Failed && !session.writeInFlight(),
        "a failed serialize queues nothing");
  reports = session.takeReports();
  check(reports.size() == 1 && !reports[0].ok &&
            reports[0].error.find("encode failed") != std::string::npos,
        "a failed serialize is reported");

  // A clean exit deletes autosave, meta and lock.
  session.finish();
  check(fileNames(dir).empty(), "a clean exit deletes this session's autosave, meta and lock");
  check(!session.enabled() && session.tick(doc.at(9000.0)) == AutosaveTickResult::Disabled,
        "autosave is off after finish()");
}

// Test 7, the autosave part: an autosave runs no lifecycle hook and no save.
void autosaveFiresNoHook(const std::filesystem::path& root) {
  DocumentSession session;
  FakeShell shell;
  shell.record(session);
  shell.path = "/designs/a.cryostudio.json";
  shell.dirty = true;
  AutosaveSession autosave;
  std::string error;
  check(autosave.start(root / "hook-state", 0.0, error), "hook test: autosave starts: " + error);
  FakeDocument doc;
  doc.dirty = true;
  check(autosave.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(autosave),
        "hook test: the autosave is written");
  check(shell.log.empty() && shell.writes == 0 && shell.saveDialogs == 0 && shell.replaces == 0 &&
            shell.dirty && shell.path == std::optional<std::string>("/designs/a.cryostudio.json"),
        "an autosave logs no hook, writes no save and leaves the document as it was");
  autosave.finish();
}

// One crashed session left in `state`: start, autosave `bytes`, then destroy (a crash leaves the
// lock released and every file in place). Returns its id.
std::string crashedSession(const std::filesystem::path& state, const std::string& bytes,
                           const std::optional<std::string>& originalPath) {
  // Two sessions started in the same millisecond of one process would share an id.
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  auto session = std::make_unique<AutosaveSession>();
  std::string error;
  if (!session->start(state, 0.0, error)) {
    check(false, "crashed session: start: " + error);
    return {};
  }
  FakeDocument doc;
  doc.dirty = true;
  doc.bytes = bytes;
  doc.originalPath = originalPath;
  check(session->tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(*session),
        "crashed session: its autosave is written");
  const std::string id = session->sessionId();
  session.reset();
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  return id;
}

bool sessionFilesExist(const std::filesystem::path& dir, const std::string& id) {
  return std::filesystem::exists(dir / cryostudio::autosaveFileName(id)) &&
         std::filesystem::exists(dir / cryostudio::autosaveMetaFileName(id)) &&
         std::filesystem::exists(dir / cryostudio::autosaveLockFileName(id));
}

bool anySessionFile(const std::filesystem::path& dir, const std::string& id) {
  return anyNameContains(dir, "session-" + id + ".");
}

// Test 8, recovery half: the orphan rule with the lock held and released, Recover (a real design
// with its imported mesh, which also gives the serialize timing), Discard, Later, unpaired files
// and their leftovers, and a lock that cannot be made.
void autosaveRecovery(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const char* validation = std::getenv("CRYO_VALIDATION_DIR");
  if (validation == nullptr || *validation == '\0') {
    check(false, "CRYO_VALIDATION_DIR is set (ctest sets it for this test)");
    return;
  }
  const fs::path designPath = fs::path(validation) / "designs" / "cpu-evap-import.design.json";
  const fs::path meshPath = fs::path(validation) / "meshes" / "cpu-evap.stl";

  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  cryostudio::WindowDocumentSession document;
  std::string error;
  check(cryostudio::openWindowDesign(app, document, utf8(designPath), error),
        "recovery: open the validation design: " + error);
  check(cryostudio::importStlIntoApp(app, utf8(meshPath), error),
        "recovery: import the validation mesh: " + error);
  check(app.documentDirty(), "recovery: the imported mesh makes the design modified");

  // The serialize timing the step records (spec 1A step 4; handoff B17): serializeDesignCopy on
  // the UI thread with the mesh imported, the median of five runs.
  {
    std::vector<double> ms;
    std::size_t bytes = 0;
    for (int i = 0; i < 5; ++i) {
      const auto started = std::chrono::steady_clock::now();
      bytes = app.serializeDesignCopy().size();
      ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                             started)
                       .count());
    }
    std::sort(ms.begin(), ms.end());
    std::printf("autosave timing: cpu-evap-import.design.json + cpu-evap.stl: %zu bytes, "
                "serializeDesignCopy median %.2f ms (min %.2f, max %.2f), interval %.0f s\n",
                bytes, ms[2], ms.front(), ms.back(),
                cryostudio::autosaveIntervalSeconds(ms[2] / 1000.0));
  }

  const fs::path state = root / "recovery-state";
  const fs::path dir = state / "autosave";
  const std::string keyBefore = app.documentKey();
  auto sessionA = std::make_unique<AutosaveSession>();
  check(sessionA->start(state, 0.0, error), "recovery: session A starts: " + error);
  AutosaveTickInputs inputs;
  inputs.now = 61.0;
  inputs.modified = [&app] { return app.documentDirty(); };
  inputs.documentKey = [&app] { return app.documentKey(); };
  inputs.serialize = [&app] { return app.serializeDesignCopy(); };
  inputs.originalPath = document.activeDocumentPath;
  check(sessionA->tick(inputs) == AutosaveTickResult::Queued && waitIdle(*sessionA),
        "recovery: session A autosaves the design with its mesh");
  check(app.documentDirty() && app.documentKey() == keyBefore,
        "an autosave leaves documentDirty() and the document key as they were (E17 ruling 13)");
  const std::string idA = sessionA->sessionId();
  const std::string autosaveBytes = readFileBytes(dir / cryostudio::autosaveFileName(idA));
  check(!autosaveBytes.empty() && autosaveBytes == app.serializeDesignCopy(),
        "the autosave holds serializeDesignCopy()'s bytes");
  check(autosaveBytes.find("\"geometry\"") != std::string::npos,
        "the autosave embeds the imported mesh");

  // Scan from a second session while A holds its lock: 0 candidates, nothing touched.
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  AutosaveSession sessionB;
  check(sessionB.start(state, 0.0, error), "recovery: session B starts: " + error);
  check(sessionB.scan() == 0 && sessionFilesExist(dir, idA),
        "0 candidates while the session's lock is held, and its files are untouched");

  // A crashes: the lock is released and the files stay.
  sessionA.reset();
  check(sessionFilesExist(dir, idA), "a crash leaves autosave, meta and lock");
  check(sessionB.scan() == 1 && sessionB.candidates().size() == 1 &&
            sessionB.candidates()[0].sessionId == idA &&
            sessionB.candidates()[0].originalPath == document.activeDocumentPath &&
            !sessionB.candidates()[0].savedAt.empty(),
        "1 candidate once the lock is released, with the meta's original path");
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession sessionC;
    check(sessionC.start(state, 0.0, error) && sessionC.scan() == 0,
          "a second new instance cannot take an orphan the first holds");
    sessionC.finish();
  }
  check(sessionFilesExist(dir, idA), "the held candidate is untouched by another scan");

  // Recover.
  std::string recoveredBytes;
  check(sessionB.readCandidate(idA, recoveredBytes, error) && recoveredBytes == autosaveBytes,
        "Recover reads the candidate's autosave: " + error);
  cryo::app::AppState recovered(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  const cryo::app::AppState::LoadResult loaded = recovered.loadDesign(recoveredBytes);
  check(loaded.ok, "the recovered bytes load: " + loaded.error);
  recovered.markDocumentUnsaved();
  check(recovered.serializeDesignCopy() == recoveredBytes, "recovered bytes reserialize equal");
  check(recovered.documentDirty(), "a recovered design reads modified until it is saved");
  check(sessionB.adoptCandidate(idA, recovered.documentKey(), error),
        "the recovered autosave becomes this session's: " + error);
  check(!anySessionFile(dir, idA) && sessionB.candidates().empty(),
        "after Recover no file of the crashed session remains");
  const std::string idB = sessionB.sessionId();
  const auto adoptedMeta =
      cryostudio::parseAutosaveMeta(readFileBytes(dir / cryostudio::autosaveMetaFileName(idB)));
  check(readFileBytes(dir / cryostudio::autosaveFileName(idB)) == recoveredBytes &&
            adoptedMeta.has_value() && adoptedMeta->originalPath == document.activeDocumentPath,
        "this session's autosave and meta now hold the recovered design and its original path");
  AutosaveTickInputs recoveredInputs = inputs;
  recoveredInputs.now = 61.0;
  recoveredInputs.modified = [&recovered] { return recovered.documentDirty(); };
  recoveredInputs.documentKey = [&recovered] { return recovered.documentKey(); };
  recoveredInputs.serialize = [&recovered] { return recovered.serializeDesignCopy(); };
  check(sessionB.tick(recoveredInputs) == AutosaveTickResult::Unchanged,
        "the adopted autosave is not written again until the design changes");
  sessionB.finish();
  check(fileNames(dir).empty(), "a clean exit after Recover leaves nothing behind");

  // Discard, with leftovers of an interrupted write.
  const std::string idD = crashedSession(state, "{\"version\":5,\"d\":1}\n", std::nullopt);
  const fs::path leftoverAutosave = dir / (cryostudio::autosaveFileName(idD) + ".cryo-tmp-123-4");
  const fs::path leftoverMeta = dir / (cryostudio::autosaveMetaFileName(idD) + ".cryo-tmp-123-5");
  writeFileBytes(leftoverAutosave, "partial");
  writeFileBytes(leftoverMeta, "partial");
  AutosaveSession sessionE;
  check(sessionE.start(state, 0.0, error), "recovery: session E starts: " + error);
  check(sessionE.scan() == 1 && sessionE.candidates()[0].sessionId == idD &&
            !sessionE.candidates()[0].originalPath.has_value(),
        "an Untitled crashed session is a candidate with no original path");
  check(!fs::exists(leftoverAutosave) && !fs::exists(leftoverMeta),
        "the scan deletes the .cryo-tmp-* leftovers of a session whose lock it took");
  sessionE.discardCandidate(idD);
  check(!anySessionFile(dir, idD) && !anyNameContains(dir, ".cryo-tmp-") &&
            sessionE.candidates().empty(),
        "Discard leaves no session files and no .cryo-tmp-* file");

  // Later: the lock is released and the files stay for the next launch.
  const std::string idF = crashedSession(state, "{\"version\":5,\"f\":1}\n", std::nullopt);
  check(sessionE.scan() == 1, "a session that died after the first scan is found by a later one");
  sessionE.releaseAllCandidates();
  check(sessionE.candidates().empty() && sessionFilesExist(dir, idF),
        "Later releases the candidate and leaves its files");
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession sessionG;
    check(sessionG.start(state, 0.0, error) && sessionG.scan() == 1,
          "a candidate left for later is offered to the next session");
    sessionG.finish();
    check(sessionFilesExist(dir, idF), "finish() releases a held candidate without deleting it");
  }

  // Unpaired files of dead sessions and their leftovers are deleted; anything else is left alone.
  writeFileBytes(dir / "session-777-1.autosave.cryostudio.json", "{}");
  writeFileBytes(dir / "session-777-1.autosave.cryostudio.json.cryo-tmp-9-9", "{}");
  writeFileBytes(dir / "session-778-2.meta.json", "{}");
  writeFileBytes(dir / "session-779-3.lock", "");
  writeFileBytes(dir / "notes.txt", "keep");
  writeFileBytes(dir / "session-abc.lock", "keep");
  writeFileBytes(dir / "session-780-4.meta.json", "{}");
  fs::create_directory(dir / "session-780-4.autosave.cryostudio.json");
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession sessionH;
    check(sessionH.start(state, 0.0, error), "recovery: session H starts: " + error);
    check(sessionH.scan() == 1 && sessionH.candidates()[0].sessionId == idF,
          "unpaired sessions are not offered");
    check(!anySessionFile(dir, "777-1") && !anySessionFile(dir, "778-2") &&
              !anySessionFile(dir, "779-3"),
          "unpaired files, their leftovers and lone locks are deleted");
    check(fs::exists(dir / "notes.txt") && fs::exists(dir / "session-abc.lock"),
          "files whose names are not session files are left alone");
    check(fs::is_directory(dir / "session-780-4.autosave.cryostudio.json") &&
              fs::exists(dir / "session-780-4.meta.json") &&
              !fs::exists(dir / "session-780-4.lock"),
          "a session with a non-file entry is left untouched (a damaged folder never blocks)");
    sessionH.discardCandidate(idF);
    sessionH.finish();
  }

  // A lock that cannot be made turns autosave and recovery off for the session.
  const fs::path fileAsState = root / "state-is-a-file";
  writeFileBytes(fileAsState, "occupied");
  AutosaveSession blocked;
  check(!blocked.start(fileAsState, 0.0, error) && !error.empty() && !blocked.enabled() &&
            blocked.scan() == 0,
        "a state folder that cannot be made disables autosave with an error");
  const fs::path fileAsAutosave = root / "autosave-is-a-file";
  fs::create_directories(fileAsAutosave);
  writeFileBytes(fileAsAutosave / "autosave", "occupied");
  AutosaveSession blocked2;
  check(!blocked2.start(fileAsAutosave, 0.0, error) && !error.empty() && !blocked2.enabled(),
        "an autosave entry that is not a folder disables autosave with an error");
}

void autosave() {
  namespace fs = std::filesystem;
  const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto root = fs::temp_directory_path() / ("cryostudio-autosave-test-" + std::to_string(suffix));
  if (!fs::create_directory(root)) {
    check(false, "create a fresh temporary autosave test root");
    return;
  }
  struct Cleanup {
    const fs::path& root;
    ~Cleanup() { std::error_code ignored; fs::remove_all(root, ignored); }
  } cleanup{root};
  autosaveScheduler(root);
  autosaveFiresNoHook(root);
  autosaveRecovery(root);
}

}  // namespace

int main() {
  promptPolicy();
  titles();
  lifecycleHooks();
  recentFiles();
  autosave();
  if (failures == 0) {
    std::printf("document_session: prompt policy, titles, hooks, recent files and autosave pass\n");
  }
  return failures == 0 ? 0 : 1;
}
