// ============================================================================================
// document_session_test.cpp — spec 1A acceptance tests 6 (prompt policy and title) and 7
// (lifecycle hooks), on the ImGui-free policy with fake ports. The recent-list part of test 6
// lands with 1A.3, and the autosave part of test 7 and test 8 with 1A.4.
// ============================================================================================
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "document_session.hpp"

namespace {

using cryostudio::ActionOutcome;
using cryostudio::DocumentEvent;
using cryostudio::DocumentEventKind;
using cryostudio::DocumentPorts;
using cryostudio::DocumentSession;
using cryostudio::PendingAction;
using cryostudio::PendingRequest;
using cryostudio::PromptChoice;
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

}  // namespace

int main() {
  promptPolicy();
  titles();
  lifecycleHooks();
  if (failures == 0) std::printf("document_session: prompt policy, titles and hooks pass\n");
  return failures == 0 ? 0 : 1;
}
