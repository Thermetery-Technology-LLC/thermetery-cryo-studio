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
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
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
  {
    const auto preferenceDir = root / u8"GPU-préférence";
    const std::string id = "abcdef00000000001234567890abcdef";
    std::string error;
    check(cryostudio::loadComputeDeviceId(preferenceDir).empty() && !fs::exists(preferenceDir),
          "a new session defaults to automatic without writing");
    check(cryostudio::saveComputeDeviceId(preferenceDir, id, error) &&
              cryostudio::loadComputeDeviceId(preferenceDir) == id,
          "a device preference survives restart in a Unicode state directory");
    check(cryostudio::saveComputeDeviceId(preferenceDir, {}, error) &&
              cryostudio::loadComputeDeviceId(preferenceDir).empty(),
          "choosing automatic clears a previous selection");
    std::ofstream(preferenceDir / "plate-device.txt") << "malformed";
    check(cryostudio::loadComputeDeviceId(preferenceDir).empty(),
          "an invalid preference uses automatic");
  }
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

// ---- E17 1A.8: the shell's bindings with a real AppState, the delete order, the POSIX lock -----

// A design whose plate.transient block carries a key this build does not model (the probe of
// edit_history_test's K1 cases): serializeDesign patches the backing document and drops it when
// the block is removed; serializeDesignCopy leaves the backing document alone.
std::string transientVendorDesign() {
  cryo::app::AppState t(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  t.plate.transient = cryo::app::PlateTransientConfig{};
  t.plate.transient->durationS = 10;
  t.plate.transient->dtMaxS = 1;
  nlohmann::ordered_json d = nlohmann::ordered_json::parse(t.serializeDesign());
  nlohmann::ordered_json& block = d["plate"]["transient"];
  nlohmann::ordered_json tagged = nlohmann::ordered_json::object();
  tagged["vendorNote"] = "keep me";
  for (auto it = block.begin(); it != block.end(); ++it) tagged[it.key()] = it.value();
  block = tagged;
  return d.dump(2);
}

// One user edit: the plate's transient block set to `block` (removed when nullopt).
void setTransientBlock(cryo::app::AppState& app,
                       const std::optional<cryo::app::PlateTransientConfig>& block) {
  app.beginDocumentEdit();
  app.markUserEdit(block.has_value() ? "Add transient" : "Remove transient");
  app.plate.transient = block;
  app.markPlateInputChanged();
  (void)app.commitDocumentEdit();
}

bool anyFileEndsWith(const std::filesystem::path& root, const std::string& suffix) {
  std::error_code error;
  for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end;
       it.increment(error)) {
    const std::string name = utf8(it->path().filename());
    if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(),
                                                     suffix) == 0) {
      return true;
    }
  }
  return false;
}

std::optional<std::string> metaOriginalPath(const std::filesystem::path& dir, const std::string& id) {
  const auto meta =
      cryostudio::parseAutosaveMeta(readFileBytes(dir / cryostudio::autosaveMetaFileName(id)));
  return meta.has_value() ? meta->originalPath : std::optional<std::string>("<no meta>");
}

// A1/A2: cryostudio::tickWindowAutosave, the shell's tick, with a real AppState.
void autosaveTickBinding(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  using cryostudio::tickWindowAutosave;
  const fs::path base = root / "tick-binding";
  const fs::path designs = base / "designs";
  fs::create_directories(designs);
  const fs::path state = base / "state";
  const fs::path dir = state / "autosave";

  const std::string file = transientVendorDesign();
  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  check(app.loadDesign(file).ok && !app.documentDirty(), "binding: the design loads clean");
  const std::string opened = app.serializeDesignCopy();
  check(opened.find("vendorNote") != std::string::npos, "binding: the opened bytes keep the key");
  const std::optional<cryo::app::PlateTransientConfig> block = app.plate.transient;
  setTransientBlock(app, std::nullopt);
  check(app.documentDirty(), "binding: removing the transient block makes the design modified");

  cryostudio::WindowDocumentSession document;
  document.activeDocumentPath = utf8(designs / "a.cryostudio.json");
  DocumentSession session;
  FakeShell shell;
  shell.record(session);
  AutosaveSession autosave;
  std::string error;
  check(autosave.start(state, 0.0, error), "binding: autosave starts: " + error);
  const std::string id = autosave.sessionId();
  const fs::path autosaveFile = dir / cryostudio::autosaveFileName(id);

  // Each hold-back reason alone keeps an autosave that is otherwise due from firing.
  check(tickWindowAutosave(autosave, app, document, std::nullopt, 61.0, true, false) ==
                AutosaveTickResult::Busy &&
            !fs::exists(autosaveFile),
        "binding: an active ImGui item alone holds a due autosave back");
  check(tickWindowAutosave(autosave, app, document, std::nullopt, 61.0, false, true) ==
                AutosaveTickResult::Busy &&
            !fs::exists(autosaveFile),
        "binding: an open document edit alone holds a due autosave back");

  const bool dirtyBefore = app.documentDirty();
  const std::string keyBefore = app.documentKey();
  check(tickWindowAutosave(autosave, app, document, std::nullopt, 61.0, false, false) ==
                AutosaveTickResult::Queued &&
            waitIdle(autosave),
        "binding: with neither reason a due autosave fires");
  check(fs::exists(autosaveFile) && readFileBytes(autosaveFile) == app.serializeDesignCopy(),
        "binding: the autosave holds the edited design's bytes");
  check(shell.log.empty() && shell.writes == 0,
        "binding: an autosave calls no lifecycle hook (spec 1A test 7)");
  check(app.documentDirty() == dirtyBefore && app.documentKey() == keyBefore,
        "binding: an autosave leaves documentDirty() and the document key as they were");
  check(!anyFileEndsWith(base, ".cryoruns"), "binding: an autosave writes no .cryoruns file");
  check(metaOriginalPath(dir, id) == document.activeDocumentPath,
        "binding: the meta's original path is the active path");

  // The edit back to the saved value reads clean: the saved state is still the opened one.
  setTransientBlock(app, block);
  check(!app.documentDirty(),
        "binding: an edit back to the saved value reads clean after an autosave (no "
        "markDocumentSaved)");
  // serializeDesign would have patched the backing document with the block removed, and the
  // unknown key would be gone now; serializeDesignCopy leaves it ([F] rulings 36, 49, 50).
  check(app.serializeDesignCopy() == opened,
        "binding: the autosave serialized with serializeDesignCopy, not serializeDesign (the "
        "backing document still holds the unknown key)");

  // E17 1A.8 B2 on the real path: a due check back at the saved state deletes the autosave.
  check(tickWindowAutosave(autosave, app, document, std::nullopt, 200.0, false, false) ==
                AutosaveTickResult::Clean &&
            !fs::exists(autosaveFile) && !fs::exists(dir / cryostudio::autosaveMetaFileName(id)) &&
            fs::exists(dir / cryostudio::autosaveLockFileName(id)),
        "binding: an undo back to the saved state deletes the autosave and its meta at the next due "
        "check; the lock stays");

  // The original path in the meta: the active path when there is one, else the recovered one.
  setTransientBlock(app, std::nullopt);
  const std::optional<std::string> recoveredFrom = utf8(designs / u8"recovered ü.cryostudio.json");
  check(tickWindowAutosave(autosave, app, document, recoveredFrom, 300.0, false, false) ==
                AutosaveTickResult::Queued &&
            waitIdle(autosave) && metaOriginalPath(dir, id) == document.activeDocumentPath,
        "binding: with an active path and a recovered one, the meta holds the active path");
  autosave.discardOwnAutosave();
  document.activeDocumentPath.reset();
  check(tickWindowAutosave(autosave, app, document, recoveredFrom, 400.0, false, false) ==
                AutosaveTickResult::Queued &&
            waitIdle(autosave) && metaOriginalPath(dir, id) == recoveredFrom,
        "binding: with no active path, the meta holds the recovered-from path");
  autosave.discardOwnAutosave();
  check(tickWindowAutosave(autosave, app, document, std::nullopt, 500.0, false, false) ==
                AutosaveTickResult::Queued &&
            waitIdle(autosave) && metaOriginalPath(dir, id) == std::nullopt,
        "binding: an Untitled design that was not recovered has no original path");
  check(shell.log.empty(), "binding: no autosave called a lifecycle hook");
  autosave.finish();
}

// A1/A2: cryostudio::recoverWindowAutosave, the shell's Recover, with a real AppState.
void autosaveRecoverBinding(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const fs::path state = root / "recover-binding";
  const fs::path dir = state / "autosave";
  const std::string goodBytes = transientVendorDesign();
  const std::string otherBytes = [] {
    cryo::app::AppState other(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    return other.serializeDesignCopy();
  }();
  const std::optional<std::string> original{"/designs/orig \xC3\xBC.cryostudio.json"};
  const std::string idGood = crashedSession(state, goodBytes, original);
  const std::string idOther = crashedSession(state, otherBytes, std::nullopt);
  const std::string idUnreadable = crashedSession(state, otherBytes, std::nullopt);
  const std::string idGarbage = crashedSession(state, "not a design", std::nullopt);

  // The recovering session R has an autosave of its own design.
  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  cryo::app::PlateTransientConfig ownBlock;
  ownBlock.durationS = 1.0;
  ownBlock.dtMaxS = 1.0;
  setTransientBlock(app, ownBlock);
  check(app.documentDirty(), "recover binding: R's design is modified");
  cryostudio::WindowDocumentSession document;
  document.activeDocumentPath = "/designs/current.cryostudio.json";
  std::optional<std::string> recoveredFrom;
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  auto sessionR = std::make_unique<AutosaveSession>();
  std::string error;
  check(sessionR->start(state, 0.0, error), "recover binding: R starts: " + error);
  const std::string idR = sessionR->sessionId();
  check(cryostudio::tickWindowAutosave(*sessionR, app, document, recoveredFrom, 61.0, false,
                                       false) == AutosaveTickResult::Queued &&
            waitIdle(*sessionR),
        "recover binding: R autosaves its own design");
  const std::string ownBytes = readFileBytes(dir / cryostudio::autosaveFileName(idR));
  check(!ownBytes.empty(), "recover binding: R's own autosave exists");
  check(sessionR->scan() == 4, "recover binding: R holds the four crashed sessions");
  fs::remove(dir / cryostudio::autosaveFileName(idUnreadable));

  // Failures leave the design, the path, the recovered-from path and the candidate as they were.
  const std::string bytesBefore = app.serializeDesignCopy();
  const auto unchanged = [&](const std::string& id) {
    const auto& c = sessionR->candidates();
    return app.serializeDesignCopy() == bytesBefore && app.documentDirty() &&
           document.activeDocumentPath == std::optional<std::string>("/designs/current.cryostudio.json") &&
           !recoveredFrom.has_value() && c.size() == 4 &&
           std::any_of(c.begin(), c.end(), [&](const auto& x) { return x.sessionId == id; }) &&
           fs::exists(dir / cryostudio::autosaveMetaFileName(id)) &&
           fs::exists(dir / cryostudio::autosaveLockFileName(id)) &&
           readFileBytes(dir / cryostudio::autosaveFileName(idR)) == ownBytes;
  };
  std::string adoptError;
  check(!cryostudio::recoverWindowAutosave(*sessionR, app, document, recoveredFrom, "999-1", error,
                                           adoptError) &&
            error == "Recover: the autosave is no longer available" && unchanged(idGood),
        "recover binding: an unknown candidate fails with today's text and changes nothing: " +
            error);
  check(!cryostudio::recoverWindowAutosave(*sessionR, app, document, recoveredFrom, idUnreadable,
                                           error, adoptError) &&
            error.rfind("Recover: cannot read the autosave ", 0) == 0 && unchanged(idUnreadable),
        "recover binding: an unreadable autosave fails with today's text and changes nothing: " +
            error);
  check(!cryostudio::recoverWindowAutosave(*sessionR, app, document, recoveredFrom, idGarbage,
                                           error, adoptError) &&
            error.rfind("Recover: the autosave cannot be opened: ", 0) == 0 &&
            unchanged(idGarbage) && fs::exists(dir / cryostudio::autosaveFileName(idGarbage)),
        "recover binding: an autosave that does not load fails with today's text and changes "
        "nothing: " + error);

  // Recover.
  check(cryostudio::recoverWindowAutosave(*sessionR, app, document, recoveredFrom, idGood, error,
                                          adoptError) &&
            error.empty() && adoptError.empty(),
        "recover binding: Recover succeeds: " + error + adoptError);
  check(app.documentDirty(), "recover binding: the recovered design reads modified");
  check(app.serializeDesignCopy().find("vendorNote") != std::string::npos,
        "recover binding: the candidate's design was loaded");
  check(!document.activeDocumentPath.has_value(), "recover binding: the active path is empty");
  check(recoveredFrom == original,
        "recover binding: the recovered-from path is the meta's originalPath (Save As default)");
  check(readFileBytes(dir / cryostudio::autosaveFileName(idR)) == goodBytes &&
            metaOriginalPath(dir, idR) == original,
        "recover binding: R's autosave is now the candidate's, and R's previous autosave is gone");
  check(!anySessionFile(dir, idGood) && sessionR->candidates().empty(),
        "recover binding: the candidate's own files are gone and nothing is held");
  check(sessionFilesExist(dir, idOther) &&
            fs::exists(dir / cryostudio::autosaveFileName(idGarbage)) &&
            fs::exists(dir / cryostudio::autosaveMetaFileName(idUnreadable)),
        "recover binding: the other candidates are still on disk");
  // The adopted autosave is modified by definition: a due check neither rewrites nor deletes it.
  check(cryostudio::tickWindowAutosave(*sessionR, app, document, recoveredFrom, 1000.0, false,
                                       false) == AutosaveTickResult::Unchanged &&
            readFileBytes(dir / cryostudio::autosaveFileName(idR)) == goodBytes,
        "recover binding: the adopted autosave is not deleted by the clean-check rule");
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession sessionS;
    check(sessionS.start(state, 0.0, error), "recover binding: S starts: " + error);
    sessionS.scan();
    const auto& c = sessionS.candidates();
    const auto has = [&](const std::string& id) {
      return std::any_of(c.begin(), c.end(), [&](const auto& x) { return x.sessionId == id; });
    };
    check(has(idOther) && has(idGarbage),
          "recover binding: the other candidates were released (another session is offered them)");
    check(!has(idR) && sessionFilesExist(dir, idR),
          "recover binding: another session sees R's adopted autosave as live and leaves it");
    sessionS.releaseAllCandidates();
    sessionS.finish();
  }
  // A second crash still has the recovered design.
  sessionR.reset();
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession sessionT;
    check(sessionT.start(state, 0.0, error), "recover binding: T starts: " + error);
    sessionT.scan();
    const auto& c = sessionT.candidates();
    const auto it = std::find_if(c.begin(), c.end(), [&](const auto& x) { return x.sessionId == idR; });
    std::string bytes;
    check(it != c.end() && it->originalPath == original &&
              sessionT.readCandidate(idR, bytes, error) && bytes == goodBytes,
          "recover binding: after a second crash the recovered design is offered again");
    for (const auto& x : std::vector<cryostudio::RecoveryCandidate>(c)) {
      sessionT.discardCandidate(x.sessionId);
    }
    sessionT.finish();
  }
}

// A3: the order of the deletes, seen from inside each step.
void autosaveDeleteOrder(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const fs::path state = root / "delete-order";
  const fs::path dir = state / "autosave";
  AutosaveSession session;
  std::string error;
  check(session.start(state, 0.0, error), "delete order: autosave starts: " + error);
  const std::string id = session.sessionId();
  const fs::path autosaveFile = dir / cryostudio::autosaveFileName(id);
  const fs::path metaFile = dir / cryostudio::autosaveMetaFileName(id);
  const fs::path lockFile = dir / cryostudio::autosaveLockFileName(id);
  std::vector<int> steps;
  session.setDeleteHookForTest([&](int step) {
    steps.push_back(step);
    if (step == AutosaveSession::kDeletedAutosave) {
      check(!fs::exists(autosaveFile) && fs::exists(metaFile) && fs::exists(lockFile),
            "delete order: after the autosave is deleted, the meta and the lock still exist");
    } else if (step == AutosaveSession::kDeletedMeta) {
      check(!fs::exists(autosaveFile) && !fs::exists(metaFile) && fs::exists(lockFile),
            "delete order: after the meta is deleted, the lock still exists");
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      AutosaveSession other;
      std::string otherError;
      check(other.start(state, 0.0, otherError) && other.scan() == 0 && fs::exists(lockFile),
            "delete order: after the meta is deleted the lock is still held (another scan takes "
            "nothing and deletes nothing)");
      other.finish();
    } else if (step == AutosaveSession::kDeletedLock) {
      check(!fs::exists(lockFile) && !fs::exists(autosaveFile) && !fs::exists(metaFile),
            "delete order: the lock goes last");
    }
  });
  FakeDocument doc;
  doc.dirty = true;
  check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
        "delete order: an autosave is written");
  session.discardOwnAutosave();
  check(steps == std::vector<int>{AutosaveSession::kDeletedAutosave, AutosaveSession::kDeletedMeta},
        "delete order: discardOwnAutosave deletes the autosave, then the meta, and keeps the lock");
  steps.clear();
  check(session.tick(doc.at(200.0)) == AutosaveTickResult::Queued && waitIdle(session),
        "delete order: a second autosave is written");
  session.finish();
  check(steps == std::vector<int>{AutosaveSession::kDeletedAutosave, AutosaveSession::kDeletedMeta,
                                  AutosaveSession::kDeletedLock},
        "delete order: finish deletes the autosave, the meta, then the lock");
}

// B2: an autosave of an edited state goes when a due check finds the design back at its saved
// state, and the next modified state is written again, even one equal to the deleted autosave.
void autosaveStaleAfterUndo(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const fs::path state = root / "stale-undo";
  const fs::path dir = state / "autosave";
  AutosaveSession session;
  std::string error;
  check(session.start(state, 0.0, error), "stale: autosave starts: " + error);
  const std::string id = session.sessionId();
  const fs::path autosaveFile = dir / cryostudio::autosaveFileName(id);
  const fs::path metaFile = dir / cryostudio::autosaveMetaFileName(id);
  const fs::path lockFile = dir / cryostudio::autosaveLockFileName(id);
  FakeDocument doc;
  doc.dirty = true;
  doc.key = "edited";
  doc.bytes = "{\"version\":5,\"edited\":1}\n";
  check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session) &&
            fs::exists(autosaveFile) && fs::exists(metaFile),
        "stale: the edited state is autosaved");
  doc.dirty = false;  // an undo back to the saved state
  check(session.tick(doc.at(130.0)) == AutosaveTickResult::Clean && !fs::exists(autosaveFile) &&
            !fs::exists(metaFile) && fs::exists(lockFile),
        "stale: a due check back at the saved state deletes the autosave and its meta; the lock "
        "stays");
  doc.dirty = true;  // a redo to exactly the deleted autosave's state
  check(session.tick(doc.at(131.5)) == AutosaveTickResult::Queued && waitIdle(session) &&
            readFileBytes(autosaveFile) == doc.bytes,
        "stale: the same state as the deleted autosave is written again (the last key is "
        "forgotten)");

  // Never while a write is in flight, and never waiting for one.
  std::atomic<bool> entered{false};
  std::atomic<bool> release{false};
  session.setWriterHookForTest([&] {
    entered = true;
    (void)waitUntil([&] { return release.load(); }, 5000);
  });
  doc.key = "edited again";
  doc.bytes = "{\"version\":5,\"edited\":2}\n";
  check(session.tick(doc.at(200.0)) == AutosaveTickResult::Queued &&
            waitUntil([&] { return entered.load(); }),
        "stale: a write is held in flight");
  doc.dirty = false;
  const AutosaveTickResult held = session.tick(doc.at(300.0));
  const bool stillInFlight = session.writeInFlight();
  check(held == AutosaveTickResult::Busy && stillInFlight,
        "stale: a due check during a write in flight neither deletes nor waits for the write");
  release = true;
  check(waitIdle(session) && readFileBytes(autosaveFile) == doc.bytes && fs::exists(metaFile),
        "stale: the write in flight lands");
  session.setWriterHookForTest({});
  check(session.tick(doc.at(400.0)) == AutosaveTickResult::Clean && !fs::exists(autosaveFile) &&
            !fs::exists(metaFile) && fs::exists(lockFile),
        "stale: the next due check after the write deletes it");
  session.finish();
}

#ifndef _WIN32
// A4 and B1: the POSIX lock. Each case fails when its detail is removed.
void posixLockDetails(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  std::string error;
#ifdef __linux__
  // O_CLOEXEC on the descriptors that hold a lock: this session's own and a held candidate's.
  {
    const fs::path state = root / "cloexec";
    const fs::path dir = state / "autosave";
    const std::string crashed = crashedSession(state, "{\"version\":5}\n", std::nullopt);
    AutosaveSession session;
    check(session.start(state, 0.0, error) && session.scan() == 1, "cloexec: start and scan: " + error);
    // Found by device and inode: a lock linked into place from its starting name is still
    // reported by /proc under the name it was opened with.
    const auto flagsOf = [](const fs::path& file) {
      std::vector<int> flags;
      struct stat want {};
      if (::stat(file.c_str(), &want) != 0) return flags;
      std::error_code iterationError;
      for (fs::directory_iterator it("/proc/self/fd", iterationError), end;
           !iterationError && it != end; it.increment(iterationError)) {
        const int fd = std::stoi(utf8(it->path().filename()));
        struct stat got {};
        if (::fstat(fd, &got) != 0 || got.st_dev != want.st_dev || got.st_ino != want.st_ino) continue;
        flags.push_back(::fcntl(fd, F_GETFD));
      }
      return flags;
    };
    const std::vector<int> own = flagsOf(dir / cryostudio::autosaveLockFileName(session.sessionId()));
    check(own.size() == 1 && own[0] >= 0 && (own[0] & FD_CLOEXEC) != 0,
          "cloexec: the descriptor holding this session's lock has FD_CLOEXEC");
    const std::vector<int> held = flagsOf(dir / cryostudio::autosaveLockFileName(crashed));
    check(held.size() == 1 && held[0] >= 0 && (held[0] & FD_CLOEXEC) != 0,
          "cloexec: the descriptor holding a candidate's lock has FD_CLOEXEC");
    session.discardCandidate(crashed);
    session.finish();
  }
#endif

  // The inode check, on the start path: the starting lock file is replaced between the open and
  // the flock (a scan removed it, another instance made one under the name). The session must not
  // run on the unlinked file.
  {
    const fs::path state = root / "inode-start";
    const fs::path dir = state / "autosave";
    fs::create_directories(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    int calls = 0;
    session.setLockHookForTest([&](const fs::path& path) {
      if (calls++ != 0) return;
      ::unlink(path.c_str());
      writeFileBytes(path, "");
    });
    const bool started = session.start(state, 0.0, error);
    check(calls == 1, "inode, start: the lock hook ran once");
    check(!started && !session.enabled() && error.find("held by another process") != std::string::npos,
          "inode, start: a lock file replaced before the flock is not reported as taken; the "
          "session does not run on the unlinked file");
    if (session.enabled()) session.finish();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession next;
    check(next.start(state, 0.0, error) && next.enabled(), "inode, start: a later start works: " + error);
    next.finish();
  }

  // The inode check, on the scan path: a dead session's lock is replaced between the scan's open
  // and its flock, and the new file is held by another instance. The scan must take nothing and
  // delete nothing.
  {
    const fs::path state = root / "inode-scan";
    const fs::path dir = state / "autosave";
    const std::string paired = crashedSession(state, "{\"version\":5,\"p\":1}\n", std::nullopt);
    const std::string unpaired = crashedSession(state, "{\"version\":5,\"u\":1}\n", std::nullopt);
    fs::remove(dir / cryostudio::autosaveMetaFileName(unpaired));
    std::vector<int> holders;
    AutosaveSession scanner;
    check(scanner.start(state, 0.0, error), "inode, scan: the scanner starts: " + error);
    scanner.setLockHookForTest([&](const fs::path& path) {
      const std::string name = utf8(path.filename());
      if (name != cryostudio::autosaveLockFileName(paired) &&
          name != cryostudio::autosaveLockFileName(unpaired)) {
        return;
      }
      ::unlink(path.c_str());
      const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
      if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0) holders.push_back(fd);
    });
    check(scanner.scan() == 0 && holders.size() == 2,
          "inode, scan: a lock replaced before the flock and held elsewhere is not taken");
    check(sessionFilesExist(dir, paired) &&
              fs::exists(dir / cryostudio::autosaveFileName(unpaired)) &&
              fs::exists(dir / cryostudio::autosaveLockFileName(unpaired)),
          "inode, scan: nothing of another session is deleted");
    for (const int fd : holders) ::close(fd);
    scanner.setLockHookForTest({});
    check(scanner.scan() == 1 && scanner.candidates()[0].sessionId == paired,
          "inode, scan: once the other holder is gone the same session is a candidate");
    scanner.discardCandidate(paired);
    scanner.finish();
  }

  // B1: a scan that runs while a session starts (between its create and its flock) cannot take or
  // remove the fresh lock, so the start succeeds.
  {
    const fs::path state = root / "start-race";
    const fs::path dir = state / "autosave";
    fs::create_directories(dir);
    AutosaveSession starter;
    int scans = 0;
    std::size_t offered = 1;
    starter.setLockHookForTest([&](const fs::path&) {
      if (scans++ != 0) return;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      AutosaveSession scanning;
      std::string scanError;
      if (scanning.start(state, 0.0, scanError)) offered = scanning.scan();
      scanning.finish();
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    check(starter.start(state, 0.0, error) && starter.enabled() && scans == 1 && offered == 0,
          "start race: a scan between a session's create and its flock leaves the fresh lock alone "
          "and the start succeeds: " + error);
    check(fileNames(dir) == std::vector<std::string>{cryostudio::autosaveLockFileName(starter.sessionId())},
          "start race: the started session holds its lock under the session name, and no "
          "starting-* file remains");
    starter.finish();
  }

  // B1: the name is put into place without replacing one that exists. A session of the same id
  // already holds session-<id>.lock (planted from the hook, between the starting file's open and
  // its flock): the start is Busy and the held file keeps its inode and its lock.
  {
    const fs::path state = root / "name-taken";
    const fs::path dir = state / "autosave";
    fs::create_directories(dir);
    AutosaveSession starter;
    int holder = -1;
    fs::path taken;
    ino_t inodeBefore = 0;
    starter.setLockHookForTest([&](const fs::path& startingPath) {
      if (holder >= 0) return;
      std::string name = utf8(startingPath.filename());
      name.replace(0, std::string("starting-").size(), "session-");
      taken = dir / name;
      writeFileBytes(taken, "");
      holder = ::open(taken.c_str(), O_RDWR | O_CLOEXEC);
      struct stat st {};
      if (holder >= 0 && ::flock(holder, LOCK_EX | LOCK_NB) == 0 && ::fstat(holder, &st) == 0)
        inodeBefore = st.st_ino;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    const bool started = starter.start(state, 0.0, error);
    struct stat after {};
    const bool statted = !taken.empty() && ::stat(taken.c_str(), &after) == 0;
    check(holder >= 0 && inodeBefore != 0, "name taken: a session of the same id holds its lock");
    check(!started && !starter.enabled() && error.find("held by another process") != std::string::npos,
          "name taken: the start fails with Busy: " + error);
    check(statted && after.st_ino == inodeBefore,
          "name taken: the held session's lock file was not replaced (same inode)");
    check(fileNames(dir) == std::vector<std::string>{utf8(taken.filename())},
          "name taken: no starting-* file remains");
    if (holder >= 0) ::close(holder);
    if (starter.enabled()) starter.finish();
  }

  // B1: leftovers of the starting name after a crash between the create and the rename.
  {
    const fs::path state = root / "starting-leftovers";
    const fs::path dir = state / "autosave";
    const std::string crashed = crashedSession(state, "{\"version\":5,\"c\":1}\n", std::nullopt);
    const auto plant = [&](const std::string& id, bool old) {
      const fs::path path = dir / cryostudio::autosaveStartingLockFileName(id);
      writeFileBytes(path, "");
      if (old) fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(2));
      return path;
    };
    const fs::path oldFree = plant("900-1", true);
    const fs::path youngFree = plant("901-2", false);
    const fs::path oldHeld = plant("902-3", true);
    const fs::path sameId = plant(crashed, true);
    const int holder = ::open(oldHeld.c_str(), O_RDWR | O_CLOEXEC);
    check(holder >= 0 && ::flock(holder, LOCK_EX | LOCK_NB) == 0, "leftovers: hold one leftover");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession scanner;
    check(scanner.start(state, 0.0, error), "leftovers: the scanner starts: " + error);
    check(scanner.scan() == 1 && scanner.candidates()[0].sessionId == crashed,
          "leftovers: a starting-* file is never offered and does not hide the real session of "
          "the same id");
    check(!fs::exists(oldFree) && !fs::exists(sameId),
          "leftovers: an old starting-* file whose flock is free is deleted");
    check(fs::exists(youngFree), "leftovers: a young starting-* file is left alone (a start in progress)");
    check(fs::exists(oldHeld), "leftovers: a starting-* file whose flock is held is left alone");
    if (holder >= 0) ::close(holder);
    scanner.discardCandidate(crashed);
    check(scanner.scan() == 0 && !fs::exists(oldHeld) && fs::exists(youngFree),
          "leftovers: once released the old one goes at the next scan");
    scanner.finish();
    fs::remove(youngFree);
  }
}
#endif

// ---- E17 1A.9: crash recovery is an option ([F] ruling 61) ----------------------------------

// Every file of session `id` in `dir`, by name, with its bytes.
std::map<std::string, std::string> sessionSnapshot(const std::filesystem::path& dir,
                                                   const std::string& id) {
  std::map<std::string, std::string> files;
  std::error_code error;
  for (std::filesystem::directory_iterator it(dir, error), end; !error && it != end;
       it.increment(error)) {
    const std::string name = utf8(it->path().filename());
    if (name.find("session-" + id + ".") != std::string::npos) {
      files[name] = readFileBytes(it->path());
    }
  }
  return files;
}

bool anyStartingLock(const std::filesystem::path& dir) { return anyNameContains(dir, "starting-"); }

// Whether another instance could take `id`'s lock now: a scan from a second session (option off,
// so it creates nothing of its own) offers the session only when its lock is free. The probe lets
// go of what it took, so the files stay for the caller.
bool lockFreeToAnotherInstance(const std::filesystem::path& state, const std::string& id) {
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  AutosaveSession probe;
  std::string error;
  if (!probe.start(state, 0.0, error, false)) return false;
  probe.scan();
  const auto& c = probe.candidates();
  const bool offered =
      std::any_of(c.begin(), c.end(), [&](const auto& x) { return x.sessionId == id; });
  probe.releaseAllCandidates();
  probe.finish();
  return offered;
}

// (a) The setting file.
void crashRecoverySetting(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  using cryostudio::loadCrashRecoverySetting;
  using cryostudio::saveCrashRecoverySetting;
  const fs::path state = root / "setting";
  const fs::path file = state / "crash-recovery.txt";
  check(loadCrashRecoverySetting(state) && !fs::exists(state),
        "setting: an absent file (and folder) reads as on, and the load creates nothing");
  fs::create_directories(state);
  check(loadCrashRecoverySetting(state), "setting: an absent file reads as on");
  writeFileBytes(file, "off");
  check(!loadCrashRecoverySetting(state), "setting: \"off\" reads as off");
  writeFileBytes(file, "on");
  check(loadCrashRecoverySetting(state), "setting: \"on\" reads as on");
  writeFileBytes(file, "");
  check(loadCrashRecoverySetting(state), "setting: an empty file reads as on");
  writeFileBytes(file, "no thanks");
  check(loadCrashRecoverySetting(state), "setting: other content reads as on");
  writeFileBytes(file, "OFF");
  check(loadCrashRecoverySetting(state), "setting: \"OFF\" is other content and reads as on");
  writeFileBytes(file, "off\n");
  check(loadCrashRecoverySetting(state), "setting: \"off\" with a newline is other content (on)");
  writeFileBytes(file, "offline");
  check(loadCrashRecoverySetting(state), "setting: \"offline\" is other content and reads as on");
  writeFileBytes(file, "off" + std::string(4096, ' '));
  check(loadCrashRecoverySetting(state), "setting: an oversized file reads as on");
  fs::remove(file);
  fs::create_directory(file);
  check(loadCrashRecoverySetting(state), "setting: a folder at the name (unreadable) reads as on");
  fs::remove(file);

  std::string error;
  check(saveCrashRecoverySetting(state, false, error) && error.empty() &&
            readFileBytes(file) == "off" && !loadCrashRecoverySetting(state),
        "setting: save(off) then load is off: " + error);
  check(saveCrashRecoverySetting(state, true, error) && readFileBytes(file) == "on" &&
            loadCrashRecoverySetting(state),
        "setting: save(on) then load is on: " + error);
  check(!anyNameContains(state, ".cryo-tmp-"), "setting: a save leaves no temporary file");

  check(loadCrashRecoverySetting({}), "setting: an empty state folder path reads as on");
  error = "stale";
  check(saveCrashRecoverySetting({}, false, error) && error.empty() &&
            !fs::exists("crash-recovery.txt"),
        "setting: an empty state folder path saves nothing and succeeds");

  const fs::path fresh = root / "setting-new" / u8"état";
  check(saveCrashRecoverySetting(fresh, false, error) &&
            readFileBytes(fresh / "crash-recovery.txt") == "off",
        "setting: the save creates a missing state folder: " + error);
#ifndef _WIN32
  check((fs::status(fresh).permissions() & fs::perms::all) == fs::perms::owner_all,
        "setting: a state folder the save creates is private to its owner");
#endif
}

// (b) A session started with the option off.
void crashRecoveryStartedOff(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  std::string error;
  // No autosave folder: nothing is ever created, and no tick computes anything.
  {
    const fs::path state = root / "off-no-folder";
    fs::create_directories(state);
    cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    cryo::app::PlateTransientConfig block;
    block.durationS = 1.0;
    block.dtMaxS = 1.0;
    setTransientBlock(app, block);
    check(app.documentDirty(), "started off: the design is modified");
    cryostudio::WindowDocumentSession document;
    document.activeDocumentPath = "/designs/off.cryostudio.json";
    AutosaveSession session;
    check(session.start(state, 0.0, error, false) && error.empty(),
          "started off: the start succeeds: " + error);
    check(!session.enabled() && !session.crashRecoveryOn() && !session.sessionId().empty() &&
              session.directory() == state / "autosave" && !session.ownFilesMayRemain(),
          "started off: the session has an id and knows its folder, and does not write");
    check(!fs::exists(state / "autosave"), "started off: no autosave folder is created");
    for (const double now : {61.0, 200.0, 1000.0, 5000.0}) {
      check(cryostudio::tickWindowAutosave(session, app, document, std::nullopt, now, false,
                                           false) == AutosaveTickResult::Off,
            "started off: a due tick on a modified design says Off");
    }
    int modifiedCalls = 0;
    FakeDocument doc;
    doc.dirty = true;
    AutosaveTickInputs inputs = doc.at(9000.0);
    inputs.modified = [&modifiedCalls] {
      ++modifiedCalls;
      return true;
    };
    check(session.tick(inputs) == AutosaveTickResult::Off && modifiedCalls == 0 && doc.keys == 0 &&
              doc.serializes == 0 && !session.writeInFlight(),
          "started off: a tick reads no modified state, computes no key and serializes nothing");
    check(session.scan() == 0 && !fs::exists(state / "autosave"),
          "started off: with no folder there is nothing to scan, and the scan creates nothing");
    check(fileNames(state).empty(), "started off: the state folder is still empty");
    std::vector<int> steps;
    session.setDeleteHookForTest([&](int step) { steps.push_back(step); });
    check(session.setCrashRecovery(false, 9001.0, error) && steps.empty() &&
              fileNames(state).empty(),
          "started off: switching off again deletes nothing (nothing was written)");
    session.finish();
    check(fileNames(state).empty(), "started off: finish leaves nothing");
    check(session.setCrashRecovery(true, 9002.0, error) && !session.enabled() &&
              fileNames(state).empty() &&
              session.tick(doc.at(9100.0)) == AutosaveTickResult::Disabled,
          "started off: after finish() switching on creates nothing");
  }
  // No state folder at all: switching on has nowhere to go and creates nothing.
  {
    const bool existedBefore = fs::exists("autosave");
    AutosaveSession session;
    check(session.start({}, 0.0, error, false) && session.directory().empty() &&
              session.setCrashRecovery(true, 10.0, error) && !session.enabled() &&
              fs::exists("autosave") == existedBefore,
          "no state folder: switching on creates nothing (no relative autosave folder)");
    FakeDocument doc;
    doc.dirty = true;
    check(session.tick(doc.at(100.0)) == AutosaveTickResult::Disabled && doc.serializes == 0,
          "no state folder: the tick says Disabled");
  }
  // An existing folder with a crashed session: nothing of this session appears, and the scan
  // offers the crashed one and holds its lock.
  {
    const fs::path state = root / "off-existing";
    const fs::path dir = state / "autosave";
    const std::string crashed =
        crashedSession(state, "{\"version\":5}\n", std::string("/d/x.json"));
    const std::vector<std::string> before = fileNames(dir);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    check(session.start(state, 0.0, error, false), "started off, folder: start: " + error);
    const std::string own = session.sessionId();
    FakeDocument doc;
    doc.dirty = true;
    check(session.tick(doc.at(61.0)) == AutosaveTickResult::Off &&
              session.tick(doc.at(500.0)) == AutosaveTickResult::Off && doc.serializes == 0,
          "started off, folder: due ticks write nothing");
    check(session.scan() == 1 && session.candidates()[0].sessionId == crashed &&
              session.candidates()[0].originalPath == std::optional<std::string>("/d/x.json"),
          "started off, folder: the scan offers the crashed session");
    check(fileNames(dir) == before && !anySessionFile(dir, own) && !anyStartingLock(dir),
          "started off, folder: nothing of this session appears (no lock, no starting lock, no "
          "autosave, no meta)");
    check(!lockFreeToAnotherInstance(state, crashed) && sessionFilesExist(dir, crashed),
          "started off, folder: the scan holds the candidate's lock");
    std::string bytes;
    check(session.readCandidate(crashed, bytes, error) && bytes == "{\"version\":5}\n",
          "started off, folder: readCandidate works");
    session.releaseCandidate(crashed);
    check(lockFreeToAnotherInstance(state, crashed) && sessionFilesExist(dir, crashed),
          "started off, folder: Later releases the lock and leaves the files");
    check(session.scan() == 1, "started off, folder: a second scan takes it again");
    session.discardCandidate(crashed);
    check(!anySessionFile(dir, crashed) && fileNames(dir).empty(),
          "started off, folder: Discard deletes the crashed session's files");
    session.finish();
    check(fileNames(dir).empty(), "started off, folder: finish leaves nothing of this session");
  }
}

// (c) and (g): switching off in a running session, and finish() after it.
void crashRecoverySwitchOff(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  using namespace std::chrono_literals;
  const fs::path state = root / "switch-off";
  const fs::path dir = state / "autosave";
  std::string error;
  // Another session's files: a crashed one (held by S as a candidate) and a live one.
  const std::string crashed = crashedSession(state, "{\"crashed\":1}\n", std::string("/d/c.json"));
  std::this_thread::sleep_for(5ms);
  AutosaveSession live;
  check(live.start(state, 0.0, error), "switch off: the live session starts: " + error);
  {
    FakeDocument doc;
    doc.dirty = true;
    doc.bytes = "{\"live\":1}\n";
    check(live.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(live),
          "switch off: the live session autosaves");
  }
  const auto crashedBefore = sessionSnapshot(dir, crashed);
  const auto liveBefore = sessionSnapshot(dir, live.sessionId());
  check(crashedBefore.size() == 3 && liveBefore.size() == 3,
        "switch off: the other sessions have their three files");

  std::this_thread::sleep_for(5ms);
  AutosaveSession session;
  check(session.start(state, 0.0, error) && session.enabled() && session.crashRecoveryOn(),
        "switch off: the session starts with the option on: " + error);
  const std::string id = session.sessionId();
  const fs::path autosaveFile = dir / cryostudio::autosaveFileName(id);
  const fs::path metaFile = dir / cryostudio::autosaveMetaFileName(id);
  const fs::path lockFile = dir / cryostudio::autosaveLockFileName(id);
  check(session.scan() == 1 && session.candidates()[0].sessionId == crashed,
        "switch off: the crashed session is held as a candidate");
  FakeDocument doc;
  doc.dirty = true;
  check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session) &&
            fs::exists(autosaveFile) && fs::exists(metaFile) && fs::exists(lockFile),
        "switch off: an autosave is on disk");

  std::vector<int> steps;
  session.setDeleteHookForTest([&](int step) {
    steps.push_back(step);
    if (step == AutosaveSession::kDeletedAutosave) {
      check(!fs::exists(autosaveFile) && fs::exists(metaFile) && fs::exists(lockFile),
            "switch off: after the autosave is deleted, the meta and the lock still exist");
    } else if (step == AutosaveSession::kDeletedMeta) {
      check(!fs::exists(metaFile) && fs::exists(lockFile) &&
                !lockFreeToAnotherInstance(state, id) && fs::exists(lockFile),
            "switch off: after the meta is deleted, the lock still exists and is held");
    } else if (step == AutosaveSession::kDeletedLock) {
      check(!fs::exists(lockFile) && !fs::exists(autosaveFile) && !fs::exists(metaFile),
            "switch off: the lock goes last");
    }
  });
  check(session.setCrashRecovery(false, 100.0, error) && error.empty(),
        "switch off: the switch succeeds: " + error);
  check(steps == std::vector<int>{AutosaveSession::kDeletedAutosave, AutosaveSession::kDeletedMeta,
                                  AutosaveSession::kDeletedLock},
        "switch off: the delete hook reports the autosave, the meta, the lock, in that order");
  session.setDeleteHookForTest({});
  check(!session.enabled() && !session.crashRecoveryOn() && !session.ownFilesMayRemain() &&
            !anySessionFile(dir, id) && !anyStartingLock(dir),
        "switch off: no file of this session is left (no starting lock either)");
  const int serializes = doc.serializes;
  const int keys = doc.keys;
  doc.key = "k-after";
  for (const double now : {161.0, 300.0, 1000.0}) {
    check(session.tick(doc.at(now)) == AutosaveTickResult::Off,
          "switch off: a later due tick on a modified design says Off");
  }
  check(doc.serializes == serializes && doc.keys == keys && !anySessionFile(dir, id),
        "switch off: later due ticks write, serialize and key nothing");
  check(session.candidates().size() == 1 && session.candidates()[0].sessionId == crashed &&
            sessionSnapshot(dir, crashed) == crashedBefore &&
            !lockFreeToAnotherInstance(state, crashed),
        "switch off: the held candidate is byte-for-byte untouched and still held");
  check(sessionSnapshot(dir, live.sessionId()) == liveBefore,
        "switch off: the live session's files are byte-for-byte untouched");

  // (g) finish() after switching off: nothing of another session is deleted, nothing of this one
  // is left, and the candidate is released (Later).
  session.finish();
  check(!anySessionFile(dir, id) && sessionSnapshot(dir, crashed) == crashedBefore &&
            sessionSnapshot(dir, live.sessionId()) == liveBefore,
        "finish after off: no file of this session, every file of the others byte-for-byte");
  check(lockFreeToAnotherInstance(state, crashed),
        "finish after off: the candidate is released for a later launch");
  check(session.tick(doc.at(5000.0)) == AutosaveTickResult::Disabled,
        "finish after off: the session is finished (Disabled, not Off)");
  check(session.scan() == 0 && lockFreeToAnotherInstance(state, crashed),
        "finish after off: a finished session scans nothing and holds nothing");
  check(session.setCrashRecovery(true, 6000.0, error) && !session.enabled() &&
            !anySessionFile(dir, id),
        "finish after off: switching on after finish() creates nothing");

  // A write held in flight at the moment of the switch: the switch waits for it, and no autosave
  // or meta exists afterwards.
  {
    std::this_thread::sleep_for(5ms);
    AutosaveSession held;
    check(held.start(state, 0.0, error), "switch off, in flight: start: " + error);
    const fs::path heldAutosave = dir / cryostudio::autosaveFileName(held.sessionId());
    const fs::path heldMeta = dir / cryostudio::autosaveMetaFileName(held.sessionId());
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    held.setWriterHookForTest([&] {
      entered = true;
      (void)waitUntil([&] { return release.load(); }, 5000);
    });
    FakeDocument heldDoc;
    heldDoc.dirty = true;
    check(held.tick(heldDoc.at(61.0)) == AutosaveTickResult::Queued &&
              waitUntil([&] { return entered.load(); }),
          "switch off, in flight: a write is held in flight");
    std::thread releaser([&] {
      std::this_thread::sleep_for(300ms);
      release = true;
    });
    check(held.setCrashRecovery(false, 100.0, error), "switch off, in flight: switch: " + error);
    const bool waited = release.load();
    releaser.join();
    check(waited, "switch off, in flight: the switch waited for the write in flight");
    check(!held.writeInFlight() && !fs::exists(heldAutosave) && !fs::exists(heldMeta),
          "switch off, in flight: no autosave or meta exists after the switch");
    std::this_thread::sleep_for(300ms);
    check(!anySessionFile(dir, held.sessionId()),
          "switch off, in flight: nothing of the session reappears");
    held.finish();
  }
  // A queued write is dropped or, if the writer took it first, waited for: either way nothing of
  // the session is on disk when the switch returns. Repeated, because which of the two happens is
  // the writer thread's timing.
  {
    std::this_thread::sleep_for(5ms);
    AutosaveSession queued;
    check(queued.start(state, 0.0, error), "switch off, queued: start: " + error);
    FakeDocument queuedDoc;
    queuedDoc.dirty = true;
    bool clean = true;
    double now = 61.0;
    for (int i = 0; i < 20; ++i) {
      queuedDoc.key = "q" + std::to_string(i);
      clean = clean && queued.tick(queuedDoc.at(now)) == AutosaveTickResult::Queued;
      clean = clean && queued.setCrashRecovery(false, now, error);
      clean = clean && !queued.writeInFlight() && !anySessionFile(dir, queued.sessionId());
      clean = clean && queued.setCrashRecovery(true, now, error);
      now += 100.0;
    }
    std::this_thread::sleep_for(100ms);
    check(clean,
          "switch off, queued: after each switch nothing of the session is on disk: " + error);
    queued.finish();
    check(!anySessionFile(dir, queued.sessionId()), "switch off, queued: finish leaves nothing");
  }
  live.finish();
  AutosaveSession cleanup;
  check(cleanup.start(state, 0.0, error, false) && cleanup.scan() == 1, "switch off: cleanup scan");
  cleanup.discardCandidate(crashed);
  cleanup.finish();
  check(fileNames(dir).empty(), "switch off: the folder is empty at the end");
}

// (d) Switching on in a running session.
void crashRecoverySwitchOn(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const fs::path state = root / "switch-on";
  const fs::path dir = state / "autosave";
  std::string error;
  AutosaveSession session;
  check(session.start(state, 0.0, error, false) && !fs::exists(state),
        "switch on: started off, nothing exists: " + error);
  const std::string id = session.sessionId();
  const fs::path autosaveFile = dir / cryostudio::autosaveFileName(id);
  const fs::path metaFile = dir / cryostudio::autosaveMetaFileName(id);
  const fs::path lockFile = dir / cryostudio::autosaveLockFileName(id);

  check(session.setCrashRecovery(true, 100.0, error) && error.empty(),
        "switch on: the switch succeeds: " + error);
  check(session.enabled() && session.crashRecoveryOn() && session.sessionId() == id &&
            session.directory() == dir,
        "switch on: the session writes, under the same id");
  check(fileNames(dir) == std::vector<std::string>{utf8(lockFile.filename())},
        "switch on: the folder is created and holds the lock and nothing else");
#ifndef _WIN32
  check((fs::status(dir).permissions() & fs::perms::all) == fs::perms::owner_all &&
            (fs::status(state).permissions() & fs::perms::all) == fs::perms::owner_all,
        "switch on: the folders it creates are private to their owner");
  {
    const int fd = ::open(lockFile.c_str(), O_RDWR | O_CLOEXEC);
    const bool busy = fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    if (fd >= 0) ::close(fd);
    check(busy, "switch on: a second attempt to take the lock is Busy");
  }
#endif

  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  cryo::app::PlateTransientConfig block;
  block.durationS = 2.0;
  block.dtMaxS = 1.0;
  setTransientBlock(app, block);
  cryostudio::WindowDocumentSession document;
  check(cryostudio::tickWindowAutosave(session, app, document, std::nullopt, 159.9, false, false) ==
                AutosaveTickResult::NotDue &&
            !fs::exists(autosaveFile),
        "switch on: no autosave before kFloorSeconds after the switch");
  check(cryostudio::tickWindowAutosave(session, app, document, std::nullopt, 160.0, false, false) ==
                AutosaveTickResult::Queued &&
            waitIdle(session) && readFileBytes(autosaveFile) == app.serializeDesignCopy() &&
            fs::exists(metaFile),
        "switch on: the modified design is written kFloorSeconds after the switch");
  check(!lockFreeToAnotherInstance(state, id) && sessionFilesExist(dir, id),
        "switch on: another instance does not offer the live session (its lock is held)");
  {
    const auto before = sessionSnapshot(dir, id);
    check(session.setCrashRecovery(true, 170.0, error) && session.enabled() &&
              sessionSnapshot(dir, id) == before && !session.writeInFlight(),
          "switch on: switching on a session that is on changes nothing");
  }

  // Off and on again, twice.
  double now = 200.0;
  for (int round = 0; round < 2; ++round) {
    check(session.setCrashRecovery(false, now, error) && !anySessionFile(dir, id),
          "switch on: off again deletes everything: " + error);
    check(session.setCrashRecovery(true, now, error) && session.enabled(),
          "switch on: on again: " + error);
    block.durationS = 3.0 + round;  // a new modified state each round
    setTransientBlock(app, block);
    check(cryostudio::tickWindowAutosave(session, app, document, std::nullopt,
                                         now + AutosaveSession::kFloorSeconds, false,
                                         false) == AutosaveTickResult::Queued &&
              waitIdle(session),
          "switch on: written again after on");
    now += 200.0;
  }
  check(fileNames(dir) == std::vector<std::string>{utf8(autosaveFile.filename()),
                                                   utf8(lockFile.filename()),
                                                   utf8(metaFile.filename())},
        "switch on: off and on twice leaves exactly one lock, one autosave and one meta");
  check(session.sessionId() == id, "switch on: the id stays for the session's life");
  session.finish();
  check(fileNames(dir).empty(), "switch on: a clean exit leaves nothing");
}

// (e) Recover with the option off, with a real AppState.
void crashRecoveryRecoverOff(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const fs::path state = root / "recover-off";
  const fs::path dir = state / "autosave";
  const std::string goodBytes = transientVendorDesign();
  const std::string otherBytes = [] {
    cryo::app::AppState other(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
    return other.serializeDesignCopy();
  }();
  const std::optional<std::string> original{"/designs/orig off \xC3\xBC.cryostudio.json"};
  const std::string idGood = crashedSession(state, goodBytes, original);
  const std::string idOther = crashedSession(state, otherBytes, std::nullopt);
  const std::string idGarbage = crashedSession(state, "not a design", std::nullopt);
  const auto otherBefore = sessionSnapshot(dir, idOther);
  const auto garbageBefore = sessionSnapshot(dir, idGarbage);

  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  cryostudio::WindowDocumentSession document;
  document.activeDocumentPath = "/designs/current.cryostudio.json";
  std::optional<std::string> recoveredFrom;
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  AutosaveSession session;
  std::string error;
  check(session.start(state, 0.0, error, false) && session.scan() == 3,
        "recover off: started off, the scan holds the three crashed sessions: " + error);
  const std::string own = session.sessionId();

  std::string adoptError;
  check(!cryostudio::recoverWindowAutosave(session, app, document, recoveredFrom, idGarbage, error,
                                           adoptError) &&
            error.rfind("Recover: the autosave cannot be opened: ", 0) == 0 &&
            sessionSnapshot(dir, idGarbage) == garbageBefore && session.candidates().size() == 3,
        "recover off: an autosave that cannot be loaded keeps its files and stays held: " + error);

  check(cryostudio::recoverWindowAutosave(session, app, document, recoveredFrom, idGood, error,
                                          adoptError) &&
            error.empty() && adoptError.empty(),
        "recover off: Recover succeeds: " + error + adoptError);
  check(app.documentDirty() && app.serializeDesignCopy().find("vendorNote") != std::string::npos,
        "recover off: the candidate's design is loaded and reads unsaved");
  check(!document.activeDocumentPath.has_value() && recoveredFrom == original,
        "recover off: the path is cleared and recoveredFrom is the original path");
  check(!anySessionFile(dir, idGood), "recover off: the candidate's files are gone (discarded)");
  check(!anySessionFile(dir, own) && !anyStartingLock(dir),
        "recover off: no file of this session exists");
  check(session.candidates().empty() && sessionSnapshot(dir, idOther) == otherBefore &&
            sessionSnapshot(dir, idGarbage) == garbageBefore &&
            lockFreeToAnotherInstance(state, idOther) &&
            lockFreeToAnotherInstance(state, idGarbage),
        "recover off: the other candidates are released with their files in place");
  check(cryostudio::tickWindowAutosave(session, app, document, recoveredFrom, 1000.0, false,
                                       false) == AutosaveTickResult::Off &&
            !anySessionFile(dir, own),
        "recover off: the recovered design is not autosaved");
  session.finish();
  AutosaveSession cleanup;
  check(cleanup.start(state, 0.0, error, false) && cleanup.scan() == 2,
        "recover off: cleanup scan");
  for (const auto& c : std::vector<cryostudio::RecoveryCandidate>(cleanup.candidates())) {
    cleanup.discardCandidate(c.sessionId);
  }
  cleanup.finish();
}

// The menu action, cryostudio::switchWindowCrashRecovery: the setting is saved and the session
// switched; a setting that cannot be saved still switches; a failed switch on gives the banner of
// a failed start. The design is never touched.
void crashRecoveryMenuBinding(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  const fs::path state = root / "menu-binding";
  const fs::path dir = state / "autosave";
  std::string error;
  cryo::app::AppState app(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
  const std::string key = app.documentKey();
  AutosaveSession session;
  check(session.start(state, 0.0, error), "menu: start: " + error);
  const std::string id = session.sessionId();
  FakeDocument doc;
  doc.dirty = true;
  check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
        "menu: an autosave is on disk");
  cryostudio::CrashRecoverySwitch result =
      cryostudio::switchWindowCrashRecovery(session, state, false, 100.0);
  check(result.settingSaved && result.switched && !result.filesMayRemain && result.banner.empty() &&
            readFileBytes(state / "crash-recovery.txt") == "off" && !session.enabled() &&
            !anySessionFile(dir, id),
        "menu: off saves \"off\" and switches the session off, with no banner");
  result = cryostudio::switchWindowCrashRecovery(session, state, true, 200.0);
  check(result.settingSaved && result.switched && result.banner.empty() &&
            readFileBytes(state / "crash-recovery.txt") == "on" && session.enabled(),
        "menu: on saves \"on\" and switches the session on");

  // The setting cannot be saved (a folder at its name): the switch to off still happens.
  fs::remove(state / "crash-recovery.txt");
  fs::create_directory(state / "crash-recovery.txt");
  check(session.tick(doc.at(300.0)) == AutosaveTickResult::Queued && waitIdle(session),
        "menu: a second autosave");
  result = cryostudio::switchWindowCrashRecovery(session, state, false, 400.0);
  check(!result.settingSaved && result.switched && !session.enabled() && !anySessionFile(dir, id) &&
            result.banner.rfind("Could not save the crash recovery setting for the next session: ",
                                0) == 0,
        "menu: an unsaved setting still switches off, and the banner says so: " + result.banner);
  fs::remove(state / "crash-recovery.txt");

  // Switching on fails (a file where the autosave folder goes): the banner of a failed start, and
  // the session stays without autosave.
  fs::remove_all(dir);
  writeFileBytes(dir, "not a folder");
  result = cryostudio::switchWindowCrashRecovery(session, state, true, 500.0);
  check(result.settingSaved && !result.switched && !session.enabled() &&
            session.crashRecoveryOn() &&
            result.banner.rfind("Autosave and recovery are off for this session: ", 0) == 0,
        "menu: a failed switch on shows the failed start's banner: " + result.banner);
  check(session.tick(doc.at(1000.0)) == AutosaveTickResult::Disabled && doc.serializes == 2,
        "menu: after a failed switch on nothing is written");
  check(app.documentKey() == key && !app.documentDirty(),
        "menu: the setting is not in the document key and never makes the design modified");
  session.finish();
  fs::remove(dir);
}

#ifndef _WIN32
// (f) A delete that fails at switching off, made honestly: the autosave folder is made read-only
// (0500), so unlink fails with EACCES. Root ignores the mode, so the case cannot run as root.
void crashRecoveryFailedDelete(const std::filesystem::path& root) {
  namespace fs = std::filesystem;
  if (::geteuid() == 0) {
    std::printf("document_session: the failed-delete case needs a non-root user; skipped\n");
    return;
  }
  const fs::path state = root / "failed-delete";
  const fs::path dir = state / "autosave";
  const auto readOnly = [&] {
    fs::permissions(dir, fs::perms::owner_read | fs::perms::owner_exec,
                    fs::perm_options::replace);
  };
  const auto writable = [&] {
    fs::permissions(dir, fs::perms::owner_all, fs::perm_options::replace);
  };
  std::string error;
  FakeDocument doc;
  doc.dirty = true;

  // Retried at later ticks, at most once per kRecheckSeconds.
  {
    AutosaveSession session;
    check(session.start(state, 0.0, error), "failed delete: start: " + error);
    const std::string id = session.sessionId();
    check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
          "failed delete: an autosave is on disk");
    readOnly();
    std::vector<int> steps;
    session.setDeleteHookForTest([&](int step) { steps.push_back(step); });
    const cryostudio::CrashRecoverySwitch result =
        cryostudio::switchWindowCrashRecovery(session, state, false, 100.0);
    check(result.switched && result.filesMayRemain && session.ownFilesMayRemain() &&
              result.banner.find(utf8(dir)) != std::string::npos &&
              result.banner.find("keeps trying") != std::string::npos,
          "failed delete: the switch reports that files may remain, naming the folder: " +
              result.banner);
    check(steps ==
              std::vector<int>{AutosaveSession::kDeletedAutosave, AutosaveSession::kDeletedMeta},
          "failed delete: the lock is not deleted while the autosave and the meta remain");
    check(sessionFilesExist(dir, id) && !lockFreeToAnotherInstance(state, id),
          "failed delete: the files remain and the lock stays held, so no other instance offers "
          "them");
    check(session.tick(doc.at(101.0)) == AutosaveTickResult::Off && sessionFilesExist(dir, id) &&
              session.ownFilesMayRemain(),
          "failed delete: a retry that fails again leaves the files and keeps trying");
    writable();
    check(session.tick(doc.at(101.5)) == AutosaveTickResult::Off && sessionFilesExist(dir, id),
          "failed delete: no retry sooner than kRecheckSeconds after the last");
    check(session.tick(doc.at(102.0)) == AutosaveTickResult::Off && !anySessionFile(dir, id) &&
              !session.ownFilesMayRemain(),
          "failed delete: the retry at the next kRecheckSeconds deletes everything");
    check(doc.serializes == 1, "failed delete: no retry tick serialized anything");
    session.finish();
  }
  // Tried once more at finish().
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    check(session.start(state, 0.0, error), "failed delete, finish: start: " + error);
    const std::string id = session.sessionId();
    check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
          "failed delete, finish: an autosave is on disk");
    readOnly();
    check(session.setCrashRecovery(false, 100.0, error) && session.ownFilesMayRemain() &&
              sessionFilesExist(dir, id),
          "failed delete, finish: the delete fails");
    writable();
    session.finish();
    check(!anySessionFile(dir, id) && !session.ownFilesMayRemain(),
          "failed delete, finish: finish() tries once more and nothing is left");
  }
  // Only the lock's delete fails (no autosave was written): the lock stays held until a retry.
  const auto lockBusy = [](const fs::path& lock) {
    const int fd = ::open(lock.c_str(), O_RDWR | O_CLOEXEC);
    const bool busy = fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    if (fd >= 0) ::close(fd);
    return busy;
  };
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    check(session.start(state, 0.0, error), "failed delete, lock: start: " + error);
    const fs::path lock = dir / cryostudio::autosaveLockFileName(session.sessionId());
    readOnly();
    std::vector<int> steps;
    session.setDeleteHookForTest([&](int step) { steps.push_back(step); });
    check(session.setCrashRecovery(false, 100.0, error) && session.ownFilesMayRemain() &&
              steps == std::vector<int>{AutosaveSession::kDeletedAutosave,
                                        AutosaveSession::kDeletedMeta,
                                        AutosaveSession::kDeletedLock} &&
              fs::exists(lock) && lockBusy(lock),
          "failed delete, lock: a lock whose delete fails stays held");
    writable();
    check(session.tick(doc.at(101.0)) == AutosaveTickResult::Off && !fs::exists(lock) &&
              !session.ownFilesMayRemain() && fileNames(dir).empty(),
          "failed delete, lock: the retry deletes it");
    session.finish();
  }
  // finish() while the delete still fails: a clean exit releases and deletes what it can, as
  // finish() does with the option on, and lets the lock go.
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    check(session.start(state, 0.0, error), "failed delete, finish fails: start: " + error);
    const std::string id = session.sessionId();
    check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
          "failed delete, finish fails: an autosave is on disk");
    readOnly();
    check(session.setCrashRecovery(false, 100.0, error) && session.ownFilesMayRemain(),
          "failed delete, finish fails: the delete fails");
    session.finish();
    const bool lockFree = !lockBusy(dir / cryostudio::autosaveLockFileName(id));
    writable();
    check(session.ownFilesMayRemain() && sessionFilesExist(dir, id) && lockFree,
          "failed delete, finish fails: the files remain, finish says so and the lock is let go");
    AutosaveSession cleanup;
    check(cleanup.start(state, 0.0, error, false) && cleanup.scan() == 1,
          "failed delete, finish fails: what is left is offered at the next launch");
    cleanup.discardCandidate(id);
    cleanup.finish();
    check(fileNames(dir).empty(), "failed delete, finish fails: cleaned up");
  }
  // Switching on right after the folder becomes writable again: the leftover is deleted first,
  // then the lock is taken anew.
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    check(session.start(state, 0.0, error), "failed delete, retry on: start: " + error);
    const std::string id = session.sessionId();
    check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
          "failed delete, retry on: an autosave is on disk");
    readOnly();
    check(session.setCrashRecovery(false, 100.0, error) && session.ownFilesMayRemain(),
          "failed delete, retry on: the delete fails");
    writable();
    check(session.setCrashRecovery(true, 100.2, error) && session.enabled() &&
              fileNames(dir) == std::vector<std::string>{cryostudio::autosaveLockFileName(id)},
          "failed delete, retry on: switching on deletes the leftover first and holds a new "
          "lock: " + error);
    session.finish();
    check(fileNames(dir).empty(), "failed delete, retry on: a clean exit leaves nothing");
  }
  // Switching on with a leftover still there: the session takes it back under its id and the
  // normal rules delete it.
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    AutosaveSession session;
    check(session.start(state, 0.0, error), "failed delete, on: start: " + error);
    const std::string id = session.sessionId();
    check(session.tick(doc.at(61.0)) == AutosaveTickResult::Queued && waitIdle(session),
          "failed delete, on: an autosave is on disk");
    readOnly();
    check(session.setCrashRecovery(false, 100.0, error) && session.ownFilesMayRemain(),
          "failed delete, on: the delete fails");
    check(session.setCrashRecovery(true, 100.2, error) && session.enabled() &&
              !session.ownFilesMayRemain() && sessionFilesExist(dir, id) &&
              fileNames(dir).size() == 3,
          "failed delete, on: switching on keeps the session's own lock and files, one of each: " +
              error);
    writable();
    FakeDocument clean;
    check(session.tick(clean.at(200.0)) == AutosaveTickResult::Clean &&
              !fs::exists(dir / cryostudio::autosaveFileName(id)) &&
              !fs::exists(dir / cryostudio::autosaveMetaFileName(id)),
          "failed delete, on: the leftover autosave goes by the clean-check rule");
    session.finish();
    check(fileNames(dir).empty(), "failed delete, on: a clean exit leaves nothing");
  }
}
#endif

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
  autosaveTickBinding(root);
  autosaveRecoverBinding(root);
  autosaveDeleteOrder(root);
  autosaveStaleAfterUndo(root);
#ifndef _WIN32
  posixLockDetails(root);
#endif
  crashRecoverySetting(root);
  crashRecoveryStartedOff(root);
  crashRecoverySwitchOff(root);
  crashRecoverySwitchOn(root);
  crashRecoveryRecoverOff(root);
  crashRecoveryMenuBinding(root);
#ifndef _WIN32
  crashRecoveryFailedDelete(root);
#endif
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
