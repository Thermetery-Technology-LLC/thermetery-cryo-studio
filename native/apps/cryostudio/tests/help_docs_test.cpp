// ============================================================================================
// help_docs_test.cpp — E17 1D.2, spec 1D acceptance test 1 (the Help table, target resolution,
// the release name and the About release line), plus the decision and the act of openExternal.
// 1D.13 adds the pure decision of the Notepad fallback (notepadFallbackParameters).
//
// argv[1] is the repository root (${CMAKE_SOURCE_DIR}/..). Nothing here opens a browser or a
// document: the decision (planOpenExternal) is pure, and the Linux act (openExternalWith) is run
// with a recording script in place of xdg-open.
//
// 1D.3 adds the guide checks. Test 2: every bold span of docs/user/*.md equals one whole decoded string
// literal of the native sources (so renaming a label in the code without the guide fails here and names
// the span). Test 3: each guide is within its word limit, every relative link in a guide and in the
// README's "User guides" section resolves to a file in the repository, and README.md names the
// getting-started guide. docs/user must exist; its absence fails test 1.
// ============================================================================================
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "build_info.hpp"
#include "golden.hpp"
#include "ui/help_links.hpp"
#include "win32_dialog.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using cryo::testing::check;
using namespace cryostudio;
using namespace cryostudio::ui;

namespace {

bool startsWith(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

void writeFile(const fs::path& p, const std::string& bytes) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string readFile(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void tableCases(const fs::path& repo) {
  const auto& links = helpLinks();
  std::set<std::string> labels;
  for (const HelpLink& l : links) labels.insert(l.label);
  check(links.size() == 4 && labels.size() == 4, "1D test 1: 4 unique labels");
  check(std::string(links[0].label) == "Getting started guide" && std::string(links[1].label) == "Exporting from SolidWorks" &&
            std::string(links[2].label) == "Report a usability problem\xE2\x80\xA6" &&
            std::string(links[3].label) == "I went back to SolidWorks or ANSYS\xE2\x80\xA6",
        "1D test 1: the labels and their order are the spec's");
  const std::string repoUrl = kRepoUrl;
  check(repoUrl == "https://github.com/Thermetery-Technology-LLC/thermetery-cryo-studio", "1D test 1: kRepoUrl");
  // argv[1] must name the repository root: docs/ itself has to exist, or the test fails.
  check(fs::is_directory(repo / "docs") && fs::is_directory(repo / "native"),
        "1D test 1: argv[1] names the repository root (docs/ and native/ exist)", repo.string());
  // The guides exist since step 1D.3 and the forms since step 1D.1, so both directories are required.
  check(fs::is_directory(repo / "docs" / "user"), "1D test 1: docs/user exists", (repo / "docs" / "user").string());
  check(fs::is_directory(repo / ".github" / "ISSUE_TEMPLATE"), "1D test 1: .github/ISSUE_TEMPLATE exists", (repo / ".github" / "ISSUE_TEMPLATE").string());
  for (const HelpLink& l : links) {
    const std::string label = std::string("1D test 1: '") + l.label + "' ";
    check(startsWith(l.url, repoUrl + "/"), label + "has a URL under kRepoUrl", l.url);
    const std::string local = l.localFile;
    const std::string url = l.url;
    const auto pos = url.find("template=");
    if (!local.empty()) {
      check(pos == std::string::npos, label + "a guide carries no template parameter");
      check(url == repoUrl + "/blob/main/docs/user/" + local, label + "URL is the blob/main page of its file", url);
      check(fs::exists(repo / "docs" / "user" / local), label + "localFile exists under docs/user", local);
    } else {
      check(pos != std::string::npos && url.find("/issues/new?template=") != std::string::npos,
            label + "a form URL is issues/new?template=<file>", url);
      if (pos != std::string::npos) {
        const std::string tmpl = url.substr(pos + 9);
        check(tmpl.size() > 4 && tmpl.substr(tmpl.size() - 4) == ".yml" && tmpl.find('&') == std::string::npos,
              label + "the template is one .yml file name", tmpl);
        check(fs::exists(repo / ".github" / "ISSUE_TEMPLATE" / tmpl), label + "its template exists", tmpl);
      }
    }
  }
}

void resolveCases() {
  const auto& links = helpLinks();
  std::vector<std::string> asked;
  auto always = [&](const std::string& p) { asked.push_back(p); return true; };
  auto never = [&](const std::string& p) { asked.push_back(p); return false; };
#ifdef _WIN32
  const std::string sep = "\\";
#else
  const std::string sep = "/";
#endif
  const std::string exe = "/opt/cryo studio";
  const std::string want = exe + sep + "docs" + sep + "getting-started.md";
  check(resolveHelpTarget(links[0], exe, always) == want, "1D test 1: a guide resolves to <exeDir>/docs/<file> when it exists", resolveHelpTarget(links[0], exe, always));
  check(!asked.empty() && asked.front() == want, "1D test 1: exists() was asked about exactly that path");
  check(resolveHelpTarget(links[0], exe, never) == links[0].url, "1D test 1: a missing local file falls back to the URL");
  check(resolveHelpTarget(links[0], "", always) == links[0].url, "1D test 1: an unknown exe directory gives the URL");
  check(resolveHelpTarget(links[0], exe + sep, always) == want, "1D test 1: a trailing separator on exeDir is not doubled");
  check(resolveHelpTarget(links[1], exe, always) == exe + sep + "docs" + sep + "solidworks-export.md",
        "1D test 1: the second guide resolves the same way");
  asked.clear();
  check(resolveHelpTarget(links[2], exe, always) == links[2].url && resolveHelpTarget(links[3], exe, always) == links[3].url,
        "1D test 1: a form always resolves to its URL, even if exists() says yes");
  check(asked.empty(), "1D test 1: a form never asks exists()");
  check(resolveHelpTarget(links[0], exe, nullptr) == links[0].url, "1D test 1: no exists() callback gives the URL");
}

void releaseNameCases(const fs::path& work) {
  const fs::path withBom = work / "bom", bad = work / "bad", none = work / "none", notObject = work / "array";
  const fs::path noName = work / "noname", numName = work / "numname", empty = work / "emptyname", plain = work / "plain";
  writeFile(withBom / "RELEASE.json", std::string("\xEF\xBB\xBF") + "{\"name\":\"cryo-studio-0.4.0-win64\",\"version\":\"0.4.0\",\"sha\":\"abc\"}");
  writeFile(plain / "RELEASE.json", "{\"version\":\"1\",\"name\":\"plain \xC3\xA9\"}");
  writeFile(bad / "RELEASE.json", "{\"name\": \"cut off");
  writeFile(notObject / "RELEASE.json", "[\"name\"]");
  writeFile(noName / "RELEASE.json", "{\"version\":\"1\"}");
  writeFile(numName / "RELEASE.json", "{\"name\":7}");
  writeFile(empty / "RELEASE.json", "{\"name\":\"\"}");
  fs::create_directories(none);
  const auto a = releaseName(withBom.string());
  check(a && *a == "cryo-studio-0.4.0-win64", "1D test 1: releaseName reads the name behind a UTF-8 BOM", a ? *a : "nullopt");
  const auto b = releaseName(plain.string());
  check(b && *b == "plain \xC3\xA9", "1D test 1: releaseName reads a plain file and keeps UTF-8", b ? *b : "nullopt");
  check(!releaseName(bad.string()), "1D test 1: a malformed RELEASE.json gives nullopt");
  check(!releaseName(none.string()), "1D test 1: no RELEASE.json gives nullopt");
  check(!releaseName((work / "no-such-dir").string()), "1D test 1: a missing directory gives nullopt");
  check(!releaseName(""), "1D test 1: an empty directory gives nullopt");
  check(!releaseName(notObject.string()) && !releaseName(noName.string()) && !releaseName(numName.string()) &&
            !releaseName(empty.string()),
        "1D test 1: not an object, no name, a non-string name and an empty name give nullopt");
}

// 1D.7 (H7): a name with a control character or over 200 bytes is refused, not shown.
void releaseNameLimitCases(const fs::path& work) {
  const auto nameOf = [&](const std::string& dirName, const std::string& jsonValue) {
    const fs::path dir = work / dirName;
    writeFile(dir / "RELEASE.json", "{\"name\":\"" + jsonValue + "\"}");
    return releaseName(dir.string());
  };
  check(!nameOf("ctl-newline", "a\\nb"), "1D.7 H7: a name with a newline is refused");
  check(!nameOf("ctl-nul", "a\\u0000c"), "1D.7 H7: a name with an embedded NUL is refused");
  check(!nameOf("ctl-tab", "a\\tb") && !nameOf("ctl-del", "a\\u007fb"), "1D.7 H7: a tab or a DEL is refused");
  const auto atLimit = nameOf("len-200", std::string(200, 'x'));
  check(atLimit && atLimit->size() == 200, "1D.7 H7: a name of exactly 200 bytes is kept");
  check(!nameOf("len-201", std::string(201, 'x')), "1D.7 H7: a name of 201 bytes is refused");
  check(!nameOf("len-big", std::string(900000, 'x')), "1D.7 H7: a name of 900 kB is refused");
  const auto utf8 = nameOf("ctl-utf8", "caf\xC3\xA9 \xE2\x80\x94 x");
  check(utf8 && *utf8 == "caf\xC3\xA9 \xE2\x80\x94 x", "1D.7 H7: UTF-8 text is not mistaken for a control character");
}

void releaseLineCases() {
  const std::string identity = releaseLine();
  check(startsWith(identity, "Cryo Studio "), "1D test 1: build_info::releaseLine() starts 'Cryo Studio '", identity);
  const std::string bare = aboutReleaseLine(identity, std::nullopt);
  check(bare == "Release: " + identity && startsWith(bare, "Release: Cryo Studio "),
        "1D test 1: aboutReleaseLine without a name is 'Release: ' + the identity unchanged", bare);
  const std::string named = aboutReleaseLine(identity, std::string("cryo-studio-0.4.0-win64"));
  check(named == "Release: " + identity + " (cryo-studio-0.4.0-win64)" && startsWith(named, "Release: Cryo Studio "),
        "1D test 1: with a name the line ends ' (<name>)'", named);
  check(aboutReleaseLine(identity, std::string()) == bare, "1D test 1: an empty name adds nothing");
}

// The decision of what may be opened. No process is started.
void planCases() {
  const std::string exe =
#ifdef _WIN32
      "C:\\Program Files\\Cryo Studio";
  const std::string inside = exe + "\\docs\\getting-started.md";
  const std::string outside = "C:\\Program Files\\Cryo Studio-evil\\docs\\x.md";
#else
      "/opt/cryo studio";
  const std::string inside = exe + "/docs/getting-started.md";
  const std::string outside = "/opt/cryo studio-evil/docs/x.md";
#endif
  auto yes = [](const std::string&) { return true; };
  auto no = [](const std::string&) { return false; };
  auto plan = [&](const std::string& t, bool exists = true) {
    return planOpenExternal(t, exe, exists ? std::function<bool(const std::string&)>(yes) : std::function<bool(const std::string&)>(no));
  };
  for (const HelpLink& l : helpLinks()) {
    const auto p = plan(l.url);
    check(p && p->kind == OpenPlan::Kind::Url && p->target == l.url, std::string("1D test 1: the table URL is accepted whole: ") + l.url);
  }
  const auto file = plan(inside);
  check(file && file->kind == OpenPlan::Kind::File && file->target == inside,
        "1D test 1: an existing file under the exe directory, with a space in the directory name, is accepted unchanged");
  check(!plan(inside, false), "1D test 1: the same file is refused when it does not exist");

  const std::vector<std::string> refused = {
      "",
      "file:///etc/passwd",
      "javascript:alert(1)",
      "ftp://example.com/x",
      "http://",
      "https://",
      "https:///etc/passwd",
      "https://?x",
      "https://#x",
      "http:///x",
      "http://?x",
      "http://#x",
      "https:/example.com",
      "https://example.com/a b",
      "https://example.com/\"x",
      "https://example.com/'x",
      "https://example.com/`id`",
      "https://example.com/a\\b",
      "https://example.com/<x>",
      "https://example.com/a|b",
      "https://example.com/\n--help",
      std::string("https://example.com/a\0b", 23),
      "https://example.com/caf\xC3\xA9",
      "-help",
      "--version",
      "docs/getting-started.md",
      "getting-started.md",
      exe,
      exe + "/",
      exe + "/docs/../../evil.md",
      exe + "/../evil.md",
      outside,
      "/etc/passwd",
      "/",
      exe + "/docs/a\nb.md",
  };
  for (const std::string& t : refused) {
    std::string shown = t;
    for (char& c : shown)
      if (static_cast<unsigned char>(c) < 0x20) c = '?';
    check(!plan(t), "1D test 1: refused: [" + shown + "]");
  }
  // Characters a shell would act on are plain bytes of the one argument when they sit in a file
  // name under the exe directory (the decision only constrains where the file is).
#ifndef _WIN32
  const std::string hostile = exe + "/docs/a b';touch pwn;'$(touch pwn2)`touch pwn3`\"&|.md";
  const auto h = plan(hostile);
  check(h && h->target == hostile, "1D test 1: spaces, quotes and shell characters in an exe-relative file name are kept as one string");
  check(plan("HTTPS://example.com/a?b=1&c=2;d")->kind == OpenPlan::Kind::Url, "1D test 1: the scheme is case-insensitive; & and ; are inert URL bytes");
#endif
}

// E17 1D.13: the pure decision of the Notepad fallback (the Windows act cannot run here).
void notepadCases() {
  const OpenPlan file{OpenPlan::Kind::File, "C:\\Program Files\\Cryo Studio\\docs\\getting-started.md"};
  const OpenPlan url{OpenPlan::Kind::Url, "https://example.com/getting-started.md"};
  const auto quoted = [](const std::string& p) { return std::optional<std::string>("\"" + p + "\""); };
  check(kShellNoAssoc == 31 && kShellAssocIncomplete == 27, "1D.13: the two shell codes are 31 and 27");
  check(notepadFallbackParameters(file, 31) == quoted(file.target), "1D.13: a File .md plan with code 31 gives the quoted path (a space in the path stays inside the quotes)");
  check(notepadFallbackParameters(file, 27) == quoted(file.target), "1D.13: code 27 (association incomplete) gives the same");
  const OpenPlan upper{OpenPlan::Kind::File, "/opt/cryo studio/docs/README.MD"};
  check(notepadFallbackParameters(upper, 31) == quoted(upper.target), "1D.13: .MD is accepted without regard to case");
  const OpenPlan txt{OpenPlan::Kind::File, "/opt/cryo studio/docs/notes.txt"};
  check(notepadFallbackParameters(txt, 31) == quoted(txt.target), "1D.13: .txt is accepted");
  const OpenPlan txtUpper{OpenPlan::Kind::File, "/opt/cryo studio/docs/NOTES.TxT"};
  check(notepadFallbackParameters(txtUpper, 31) == quoted(txtUpper.target), "1D.13: .TxT is accepted");
  for (int code : {0, 2, 5, 31, 27, 32, 33, 1000})
    check(!notepadFallbackParameters(url, code), "1D.13: a Url plan gives nothing, code " + std::to_string(code));
  for (int code : {0, 2, 3, 5, 26, 28, 30, 32, 33, 42})
    check(!notepadFallbackParameters(file, code), "1D.13: a File plan with another code gives nothing, code " + std::to_string(code));
  const std::vector<std::string> otherNames = {"/opt/x/docs/guide.pdf", "/opt/x/docs/guide", "/opt/x/docs.md/guide", "/opt/x/docs/guide.md.exe",
                                               "C:\\x.md\\guide", "/opt/x/docs/guide.mdx", "/opt/x/docs/guidetxt"};
  for (const std::string& n : otherNames)
    check(!notepadFallbackParameters(OpenPlan{OpenPlan::Kind::File, n}, 31), "1D.13: no fallback for the name [" + n + "]");
  check(!notepadFallbackParameters(OpenPlan{OpenPlan::Kind::File, "/opt/x/docs/a\"b.md"}, 31), "1D.13: a path with a double quote gets no fallback");
  check(!notepadFallbackParameters(OpenPlan{OpenPlan::Kind::File, "/opt/x/docs/a.md\""}, 31), "1D.13: a double quote at the end gets no fallback");
}

#ifndef _WIN32
// The Linux act, with a recording script in place of xdg-open.
void spawnCases(const fs::path& work) {
  const fs::path exe = work / "exe dir";
  const fs::path doc = exe / "docs" / "we ird';touch pwn;'$(touch pwn2)`touch pwn3`\"&|.md";
  writeFile(doc, "# x\n");
  const fs::path out = work / "argv.out";
  const fs::path script = work / "fake-opener.sh";
  auto makeScript = [&](const std::string& body) {
    writeFile(script, "#!/bin/sh\n" + body);
    chmod(script.c_str(), 0755);
  };
  const std::string record = "printf '%s' \"$#\" > '" + out.string() + "'\nprintf '%s' \"$1\" > '" + out.string() + ".arg'\n";
  const std::string urlWith = "https://example.com/a?b=1&c=2;d=$(id)&e=$HOME";  // legal URL bytes, no spaces
  makeScript(record);
  check(openExternalWith(script.string(), doc.string(), exe.string()), "1D test 1: the opener is started for an exe-relative file");
  check(readFile(out) == "1", "1D test 1: the opener receives exactly one argument", readFile(out));
  check(readFile(out.string() + ".arg") == doc.string(), "1D test 1: that argument is the path byte for byte (spaces, quotes, ; $ ` & |)");
  check(!fs::exists(work / "pwn") && !fs::exists(work / "pwn2") && !fs::exists(work / "pwn3") && !fs::exists(fs::current_path() / "pwn") &&
            !fs::exists(exe / "docs" / "pwn") && !fs::exists(exe / "pwn"),
        "1D test 1: no shell ran the shell characters in the file name");
  fs::remove(out);
  fs::remove(out.string() + ".arg");
  check(openExternalWith(script.string(), urlWith, exe.string()), "1D test 1: the opener is started for a URL");
  check(readFile(out) == "1" && readFile(out.string() + ".arg") == urlWith,
        "1D test 1: a URL with & ; $( ) $HOME reaches the opener as one argument, unexpanded");
  fs::remove(out);
  fs::remove(out.string() + ".arg");
  // Refused targets never start the opener.
  check(!openExternalWith(script.string(), "file:///etc/passwd", exe.string()) &&
            !openExternalWith(script.string(), (work / "outside.md").string(), exe.string()) &&
            !openExternalWith(script.string(), (exe / "docs" / "missing.md").string(), exe.string()) &&
            !openExternalWith(script.string(), "https://example.com/a b", exe.string()),
        "1D test 1: refused targets return false");
  check(!fs::exists(out), "1D test 1: and the opener was not started for any of them");
  // The opener inherits no descriptor but 0, 1 and 2, even one that is not close-on-exec.
  {
    const int leak = ::open("/dev/null", O_RDONLY);  // deliberately without O_CLOEXEC
    const int high = leak >= 0 ? fcntl(leak, F_DUPFD, 200) : -1;  // a number the shell will not pick itself
    if (leak >= 0) ::close(leak);
    check(high >= 200, "1D test 1: a non-close-on-exec descriptor was opened for the inheritance case");
    makeScript("ls /proc/$$/fd > '" + out.string() + ".fds'\n");
    check(openExternalWith(script.string(), "https://example.com/", exe.string()), "1D test 1: the descriptor-listing opener ran");
    std::string fds = readFile(out.string() + ".fds");
    for (int i = 0; i < 50 && fds.empty(); ++i) {  // the script may still be writing
      usleep(20000);
      fds = readFile(out.string() + ".fds");
    }
    check(!fds.empty(), "1D test 1: the opener listed its descriptors", fds);
    check(fds.find(std::to_string(high) + "\n") == std::string::npos,
          "1D test 1: the opener did not inherit a non-close-on-exec descriptor", fds);
    if (high >= 0) ::close(high);
    fs::remove(out.string() + ".fds");
  }
  // Failure reporting.
  makeScript("exit 3\n");
  check(!openExternalWith(script.string(), "https://example.com/", exe.string()), "1D test 1: an opener that exits non-zero is reported as failure");
  check(!openExternalWith((work / "no-such-opener").string(), "https://example.com/", exe.string()),
        "1D test 1: a missing opener program is reported as failure");
  makeScript("sleep 1\n");
  check(openExternalWith(script.string(), "https://example.com/", exe.string(), 100),
        "1D test 1: an opener still running after the wait counts as started");
}
#endif


// ---- 1D test 4: issue form structure (line-based parse, no YAML dependency) ----------------------------------

std::vector<std::string> splitLines(const std::string& text) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : text) {
    if (c == '\n') {
      out.push_back(cur);
      cur.clear();
    } else if (c != '\r') {
      cur += c;
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

std::string trimmed(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t')) --b;
  return s.substr(a, b - a);
}

/// The value after "key:" on a line that is exactly `<indent spaces>key: value`; nullopt for any other line.
std::optional<std::string> keyValue(const std::string& line, size_t indent, const std::string& key) {
  const std::string head = std::string(indent, ' ') + key + ":";
  if (!startsWith(line, head)) return std::nullopt;
  if (line.size() > head.size() && line[head.size()] != ' ') return std::nullopt;
  return trimmed(line.substr(head.size()));
}

/// True when a top-level key `key:` (column 0) is present; its value, possibly empty, goes to *value.
bool topLevelValue(const std::vector<std::string>& lines, const std::string& key, std::string* value = nullptr) {
  for (const auto& l : lines) {
    const auto v = keyValue(l, 0, key);
    if (v) {
      if (value) *value = *v;
      return true;
    }
  }
  return false;
}

/// One body element, from its "  - type:" line up to the next one (or the end of the body).
struct FormField {
  std::string type, id, description;
  bool required{false};
};

std::vector<FormField> parseFields(const std::vector<std::string>& lines) {
  std::vector<FormField> fields;
  bool inBody = false;
  const std::string typeHead = "  - type:";
  for (const auto& l : lines) {
    if (!inBody) {
      inBody = l == "body:";
      continue;
    }
    if (!l.empty() && l[0] != ' ') break;  // the next top-level key ends the body
    if (startsWith(l, typeHead)) {
      FormField f;
      f.type = trimmed(l.substr(typeHead.size()));
      fields.push_back(f);
      continue;
    }
    if (fields.empty()) continue;
    FormField& f = fields.back();
    if (const auto v = keyValue(l, 4, "id")) f.id = *v;
    else if (const auto d = keyValue(l, 6, "description")) f.description = *d;
    else if (const auto r = keyValue(l, 6, "required")) f.required = *r == "true";
  }
  return fields;
}

const FormField* findField(const std::vector<FormField>& fields, const std::string& id) {
  for (const auto& f : fields)
    if (f.id == id) return &f;
  return nullptr;
}

void issueFormCases(const fs::path& repo) {
  const fs::path dir = repo / ".github" / "ISSUE_TEMPLATE";
  if (!fs::is_directory(dir)) {
    check(false, "1D test 4: .github/ISSUE_TEMPLATE exists", dir.string());
    return;
  }
  // The string the About window shows is "Release: <identity>"; the forms tell people to look for that prefix.
  const std::string releasePrefix = trimmed(aboutReleaseLine("", std::nullopt));
  check(releasePrefix == "Release:", "1D test 4: the About window's line starts 'Release:'", releasePrefix);

  std::vector<std::string> forms;
  for (const auto& e : fs::directory_iterator(dir)) {
    if (e.path().extension() != ".yml" || e.path().filename() == "config.yml") continue;
    // A form is a file with a top-level 'body:' line.
    bool hasBody = false;
    for (const auto& l : splitLines(readFile(e.path()))) hasBody = hasBody || l == "body:";
    if (hasBody) forms.push_back(e.path().filename().string());
  }
  for (const char* want : {"usability-report.yml", "went-back-to-solidworks-ansys.yml"}) {
    bool found = false;
    for (const auto& f : forms) found = found || f == want;
    check(found, std::string("1D test 4: ") + want + " is a form (has 'body:')", want);
  }

  for (const std::string& name : forms) {
    const std::string tag = "1D test 4: " + name + " ";
    const auto lines = splitLines(readFile(dir / name));
    std::string v;
    check(topLevelValue(lines, "name", &v) && !v.empty(), tag + "has a name");
    check(topLevelValue(lines, "description", &v) && !v.empty(), tag + "has a description");
    check(topLevelValue(lines, "labels", &v) && !v.empty(), tag + "has labels");
    const auto fields = parseFields(lines);
    check(!fields.empty(), tag + "has a body with fields");

    std::set<std::string> ids;
    bool unique = true;
    for (const auto& f : fields) {
      if (f.type == "markdown") continue;  // markdown elements carry no id
      if (f.id.empty() || !ids.insert(f.id).second) {
        unique = false;
        std::cout << "  " << name << ": missing or duplicate id '" << f.id << "' (type " << f.type << ")\n";
      }
    }
    check(unique, tag + "every input has a unique id");

    // [F] ruling 48 (owner decision 2026-11-24): the web app is frozen, so the forms no longer ask which app.
    check(findField(fields, "app") == nullptr, tag + "has no 'app' field (the web app is no longer offered)");
    {
      const FormField* f = findField(fields, "version");
      check(f != nullptr, tag + "has the 'version' field");
      if (f) check(f->required, tag + "field 'version' is required: true");
    }
    std::string webLine;
    for (const auto& l : lines) {
      std::string lower = l;
      for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if (lower.find("web app") != std::string::npos || lower.find("browser") != std::string::npos) {
        webLine = l;
        break;
      }
    }
    check(webLine.empty(), tag + "no line names the web app or a browser", webLine);
    if (const FormField* f = findField(fields, "version")) {
      check(f->description.find(releasePrefix) != std::string::npos && f->description.find("Help > About") != std::string::npos,
            tag + "the version description names the About window's Release line", f->description);
    }
    // D-E17-10: customer geometry is forbidden in attachments, and the form says so.
    std::string whole;
    for (const auto& l : lines) whole += l + "\n";
    check(whole.find("customer-confidential geometry") != std::string::npos,
          tag + "tells people not to attach customer-confidential geometry (D-E17-10)");
  }

  // config.yml is checked on its own.
  const fs::path cfg = dir / "config.yml";
  check(fs::exists(cfg), "1D test 4: config.yml exists", cfg.string());
  if (fs::exists(cfg)) {
    const auto lines = splitLines(readFile(cfg));
    std::string v;
    check(topLevelValue(lines, "blank_issues_enabled", &v) && (v == "true" || v == "false"),
          "1D test 4: config.yml has blank_issues_enabled", v);
    bool anyUrl = false, allUnder = true;
    for (const auto& l : lines) {
      if (const auto u = keyValue(l, 4, "url")) {
        anyUrl = true;
        allUnder = allUnder && startsWith(*u, std::string(kRepoUrl) + "/");
      }
    }
    check(anyUrl, "1D test 4: config.yml has a contact link URL");
    check(allUnder, "1D test 4: every contact link URL in config.yml starts with kRepoUrl");
  }
}

// ---- 1D tests 2 and 3: the user guides (E17 1D.3) ---------------------------------------------
// Quoted-label rule: a bold span in docs/user/*.md is a native UI label quoted whole. It must equal
// one whole decoded string literal under native/apps/cryostudio or native/libs/*/src, so a rename in
// the code fails this test until the guide follows. Composed labels such as "Total ΔP" go in quotes
// in the guide, not in bold, and are not checked.

// Appends one code point (from a universal character name) as UTF-8.
void appendUtf8(std::string& out, std::uint32_t cp) {
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// The body of a string literal (between the quotes, escapes still in place) decoded to bytes. \xHH reads
// at most two digits: a literal such as "\xE2\x80\xA6" is how the sources write an ellipsis.
std::string decodeLiteral(const std::string& body) {
  std::string out;
  for (std::size_t i = 0; i < body.size();) {
    const char c = body[i];
    if (c != '\\' || i + 1 >= body.size()) {
      out.push_back(c);
      ++i;
      continue;
    }
    const char n = body[i + 1];
    i += 2;
    switch (n) {
      case 'n': out.push_back('\n'); break;
      case 't': out.push_back('\t'); break;
      case 'r': out.push_back('\r'); break;
      case 'a': out.push_back('\a'); break;
      case 'b': out.push_back('\b'); break;
      case 'f': out.push_back('\f'); break;
      case 'v': out.push_back('\v'); break;
      case 'x': {
        int value = 0;
        int digits = 0;
        while (i < body.size() && digits < 2 && hexValue(body[i]) >= 0) value = value * 16 + hexValue(body[i++]), ++digits;
        out.push_back(static_cast<char>(value));
        break;
      }
      case 'u':
      case 'U': {
        const int want = n == 'u' ? 4 : 8;
        std::uint32_t cp = 0;
        int digits = 0;
        while (i < body.size() && digits < want && hexValue(body[i]) >= 0) cp = cp * 16 + static_cast<std::uint32_t>(hexValue(body[i++])), ++digits;
        appendUtf8(out, cp);
        break;
      }
      default:
        if (n >= '0' && n <= '7') {
          int value = n - '0';
          int digits = 1;
          while (i < body.size() && digits < 3 && body[i] >= '0' && body[i] <= '7') value = value * 8 + (body[i++] - '0'), ++digits;
          out.push_back(static_cast<char>(value));
        } else {
          out.push_back(n);  // \" \' \\ \? and any other
        }
    }
  }
  return out;
}

// Adds every string literal of one C++ source to `out`, decoded. Comments are skipped (a label quoted in
// a comment is not a label), as are character literals; raw strings are read to their delimiter. A
// quote after an alphanumeric character is a digit separator (2'000'000), not a character literal.
void collectLiterals(const std::string& src, std::set<std::string>& out) {
  const std::size_t n = src.size();
  for (std::size_t i = 0; i < n;) {
    const char c = src[i];
    if (c == '/' && i + 1 < n && src[i + 1] == '/') {
      while (i < n && src[i] != '\n') {
        if (src[i] == '\\' && i + 1 < n) ++i;  // a backslash continues a line comment
        ++i;
      }
    } else if (c == '/' && i + 1 < n && src[i + 1] == '*') {
      const std::size_t end = src.find("*/", i + 2);
      i = end == std::string::npos ? n : end + 2;
    } else if (c == '\'') {
      if (i > 0 && std::isalnum(static_cast<unsigned char>(src[i - 1]))) {
        ++i;
        continue;
      }
      ++i;
      while (i < n && src[i] != '\'' && src[i] != '\n') {
        if (src[i] == '\\' && i + 1 < n) ++i;
        ++i;
      }
      ++i;
    } else if (c == '"') {
      // A raw string starts R"delim( and ends )delim".
      const bool raw = i > 0 && src[i - 1] == 'R' && (i < 2 || !std::isalnum(static_cast<unsigned char>(src[i - 2])) ||
                                                      src[i - 2] == '8' || src[i - 2] == 'u' || src[i - 2] == 'U' || src[i - 2] == 'L');
      if (raw) {
        const std::size_t open = src.find('(', i + 1);
        if (open == std::string::npos) return;
        const std::string closer = ")" + src.substr(i + 1, open - i - 1) + "\"";
        const std::size_t end = src.find(closer, open + 1);
        if (end == std::string::npos) return;
        out.insert(src.substr(open + 1, end - open - 1));
        i = end + closer.size();
        continue;
      }
      std::string body;
      ++i;
      while (i < n && src[i] != '"' && src[i] != '\n') {
        if (src[i] == '\\' && i + 1 < n) body.push_back(src[i++]);
        body.push_back(src[i++]);
      }
      ++i;
      out.insert(decodeLiteral(body));
    } else {
      ++i;
    }
  }
}

bool hasExtension(const fs::path& p, std::initializer_list<const char*> extensions) {
  const std::string ext = p.extension().string();
  for (const char* e : extensions)
    if (ext == e) return true;
  return false;
}

bool underDirectoryNamed(const fs::path& p, const fs::path& root, const std::string& name) {
  for (const fs::path& part : p.lexically_relative(root))
    if (part == name) return true;
  return false;
}

// Every literal of native/apps/cryostudio/**/*.{cpp,hpp} and native/libs/*/src/**/*.cpp, the files the
// spec names, except test sources: a label that only a test still spells is not a label of the app, and
// this file itself spells labels as test data.
std::set<std::string> sourceLiterals(const fs::path& repo, std::size_t* fileCount) {
  std::set<std::string> literals;
  std::size_t files = 0;
  const auto scan = [&](const fs::path& root, std::initializer_list<const char*> extensions) {
    std::error_code ec;
    if (!fs::is_directory(root, ec)) return;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
      if (!it->is_regular_file(ec) || !hasExtension(it->path(), extensions)) continue;
      if (underDirectoryNamed(it->path(), root, "tests")) continue;
      collectLiterals(readFile(it->path()), literals);
      ++files;
    }
  };
  scan(repo / "native" / "apps" / "cryostudio", {".cpp", ".hpp"});
  std::error_code ec;
  const fs::path libs = repo / "native" / "libs";
  if (fs::is_directory(libs, ec)) {
    std::vector<fs::path> libDirs;
    for (const auto& entry : fs::directory_iterator(libs, ec))
      if (entry.is_directory(ec)) libDirs.push_back(entry.path());
    std::sort(libDirs.begin(), libDirs.end());
    for (const fs::path& lib : libDirs) scan(lib / "src", {".cpp"});
  }
  if (fileCount) *fileCount = files;
  return literals;
}

// The markdown with each fenced block and each code span replaced by `token` (a space-padded word), so
// nothing inside code is read as a label, a link or a word. A span ends at the next backtick on its line.
std::string replaceCode(const std::string& text, const std::string& token) {
  std::string out;
  bool fenced = false;
  for (const std::string& line : splitLines(text)) {
    const std::string t = trimmed(line);
    if (t.compare(0, 3, "```") == 0) {
      if (!fenced) out += " " + token + " ";
      fenced = !fenced;
      out.push_back('\n');
      continue;
    }
    if (fenced) {
      out.push_back('\n');
      continue;
    }
    for (std::size_t i = 0; i < line.size();) {
      if (line[i] != '`') {
        out.push_back(line[i++]);
        continue;
      }
      const std::size_t close = line.find('`', i + 1);
      if (close == std::string::npos) {
        out.push_back(line[i++]);
        continue;
      }
      out += " " + token + " ";
      i = close + 1;
    }
    out.push_back('\n');
  }
  return out;
}

// True when a line starts a new markdown block (a list item, heading, quote or table row), so a bold
// mark cannot continue from the line before it.
bool startsBlock(const std::string& line) {
  const std::string t = trimmed(line);
  if (t.empty()) return true;
  if (t[0] == '#' || t[0] == '>' || t[0] == '|') return true;
  if ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t.size() > 1 && t[1] == ' ') return true;
  std::size_t q = 0;
  while (q < t.size() && std::isdigit(static_cast<unsigned char>(t[q]))) ++q;
  return q > 0 && q + 1 < t.size() && t[q] == '.' && t[q + 1] == ' ';
}

// The text of every **span** and __span__, in order. Lines of one paragraph are joined with a space, so a
// span may wrap onto the next line; a blank line, list item, heading or table row ends the paragraph.
// A span ends at the next mark of its kind in its paragraph; an unclosed mark is not a span.
std::vector<std::string> boldSpans(const std::string& markdown) {
  std::vector<std::string> paragraphs;
  std::string current;
  for (const std::string& line : splitLines(replaceCode(markdown, "CODE"))) {
    if (startsBlock(line) && !current.empty()) {
      paragraphs.push_back(current);
      current.clear();
    }
    if (trimmed(line).empty()) continue;
    if (!current.empty()) current.push_back(' ');
    current += trimmed(line);
  }
  if (!current.empty()) paragraphs.push_back(current);
  std::vector<std::string> spans;
  for (const std::string& paragraph : paragraphs) {
    for (const char* mark : {"**", "__"}) {
      for (std::size_t i = paragraph.find(mark); i != std::string::npos;) {
        const std::size_t close = paragraph.find(mark, i + 2);
        if (close == std::string::npos) break;
        if (close > i + 2) spans.push_back(paragraph.substr(i + 2, close - i - 2));
        i = paragraph.find(mark, close + 2);
      }
    }
  }
  return spans;
}

// Words as spec 1D test 3 counts them: code spans are one token, markdown marks and link targets go,
// and a word is a space-separated token with at least one ASCII letter or digit.
std::size_t wordCount(const std::string& markdown) {
  std::string text = replaceCode(markdown, "CODE");
  // [label](target) and ![alt](target) keep the label only.
  for (std::size_t i = 0; (i = text.find("](", i)) != std::string::npos;) {
    const std::size_t close = text.find(')', i);
    if (close == std::string::npos) break;
    text.erase(i + 1, close - i);  // leaves the "]" in place, which is a mark and goes below
  }
  std::string cleaned;
  for (const std::string& line : splitLines(text)) {
    std::size_t start = 0;
    while (start < line.size() && (line[start] == ' ' || line[start] == '\t')) ++start;
    std::size_t p = start;
    while (p < line.size() && (line[p] == '#' || line[p] == '>')) ++p;  // heading and quote marks
    if (p == start) {
      std::size_t q = p;
      while (q < line.size() && std::isdigit(static_cast<unsigned char>(line[q]))) ++q;
      if (q > p && q < line.size() && line[q] == '.' && q + 1 < line.size() && line[q + 1] == ' ') p = q + 1;  // "1. "
      else if (p + 1 < line.size() && (line[p] == '-' || line[p] == '*') && line[p + 1] == ' ') p = p + 1;  // "- "
    }
    cleaned += line.substr(p);
    cleaned.push_back('\n');
  }
  for (char& c : cleaned)
    if (c == '*' || c == '|' || c == '[' || c == ']') c = ' ';
  std::size_t words = 0;
  std::string token;
  const auto flush = [&]() {
    const bool word = std::any_of(token.begin(), token.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) != 0; });
    if (word) ++words;
    token.clear();
  };
  for (const char c : cleaned) {
    if (std::isspace(static_cast<unsigned char>(c))) flush();
    else token.push_back(c);
  }
  flush();
  return words;
}

// The relative link targets of a markdown text: each ](target) and each "[ref]: target" definition whose
// target is not a URL, a mailto: or a bare #anchor, with any #fragment or ?query removed. Code is not read.
std::vector<std::string> relativeLinks(const std::string& markdown) {
  std::vector<std::string> raw;
  const std::string text = replaceCode(markdown, "CODE");
  for (std::size_t i = 0; (i = text.find("](", i)) != std::string::npos;) {
    const std::size_t close = text.find(')', i + 2);
    if (close == std::string::npos) break;
    raw.push_back(text.substr(i + 2, close - i - 2));
    i = close + 1;
  }
  for (const std::string& line : splitLines(text)) {  // reference definitions: up to 3 spaces, [label]:, target
    std::size_t p = 0;
    while (p < line.size() && p < 4 && line[p] == ' ') ++p;
    if (p > 3 || p >= line.size() || line[p] != '[') continue;
    const std::size_t end = line.find("]:", p + 1);
    if (end == std::string::npos || end == p + 1 || line.find(']', p + 1) != end) continue;
    std::string rest = trimmed(line.substr(end + 2));
    if (!rest.empty() && rest[0] == '<') {
      const std::size_t gt = rest.find('>');
      rest = rest.substr(1, gt == std::string::npos ? std::string::npos : gt - 1);
    } else {
      rest = rest.substr(0, rest.find_first_of(" \t"));
    }
    raw.push_back(rest);
  }
  std::vector<std::string> links;
  for (std::string target : raw) {
    const std::size_t cut = target.find_first_of("#?");
    if (cut != std::string::npos) target.erase(cut);
    if (target.empty() || startsWith(target, "http://") || startsWith(target, "https://") || startsWith(target, "mailto:")) continue;
    links.push_back(target);
  }
  return links;
}

// The "## User guides" section of the README, up to the next "## " heading; empty when absent.
std::string readmeGuidesSection(const std::string& readme) {
  const std::vector<std::string> lines = splitLines(readme);
  std::string section;
  bool inside = false;
  for (const std::string& line : lines) {
    if (startsWith(line, "## ")) {
      if (inside) break;
      inside = trimmed(line) == "## User guides";
      continue;
    }
    if (inside) section += line + "\n";
  }
  return section;
}

// A UTF-8 link target as a path (no ANSI code page on Windows).
fs::path utf8Path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::vector<fs::path> guideFiles(const fs::path& repo) {
  std::vector<fs::path> files;
  std::error_code ec;
  const fs::path dir = repo / "docs" / "user";
  if (fs::is_directory(dir, ec))
    for (const auto& entry : fs::directory_iterator(dir, ec))
      if (entry.is_regular_file(ec) && entry.path().extension() == ".md") files.push_back(entry.path());
  std::sort(files.begin(), files.end());
  return files;
}

// The checks above on small inputs, so a broken scanner cannot pass the real guides by finding nothing.
void guideToolCases() {
  std::set<std::string> lits;
  collectLiterals(
      "// \"in a line comment\"\n"
      "/* \"in a block comment\" */\n"
      "const char* a = \"Import STL\\xE2\\x80\\xA6\"; char q = '\"'; int big = 2'000'000;\n"
      "const char* b = \"say \\\"hi\\\" \\u0394P\"; auto r = R\"x(raw \"inside\")x\";\n"
      "const char* c = \"Run plate sim\";\n",
      lits);
  check(lits.count("Import STL\xE2\x80\xA6") == 1, "1D test 2 tool: a \\xHH ellipsis decodes to UTF-8");
  check(lits.count("say \"hi\" \xCE\x94P") == 1, "1D test 2 tool: escaped quotes and \\u decode");
  check(lits.count("raw \"inside\"") == 1, "1D test 2 tool: a raw string is read to its delimiter");
  check(lits.count("Run plate sim") == 1, "1D test 2 tool: a plain literal is found after a digit separator and a char literal");
  check(lits.count("in a line comment") == 0 && lits.count("in a block comment") == 0, "1D test 2 tool: comments are not literals");
  const std::vector<std::string> spans = boldSpans("Click **Run plate sim** and `**not this**`.\n```\n**nor this**\n```\n**A** and **B C**, **unclosed\n");
  check(spans == std::vector<std::string>({"Run plate sim", "A", "B C"}), "1D test 2 tool: bold spans skip code and unclosed marks",
        std::to_string(spans.size()));
  const std::vector<std::string> wrapped = boldSpans("Click **Run plate\nsimulation** now, or __Bogus label__.\n- **Item one\n- Item two**\n\n**after** break\n");
  check(wrapped == std::vector<std::string>({"Run plate simulation", "Bogus label", "after"}),
        "1D test 2 tool: a bold span wraps onto the next line, __x__ is read, and a list item ends a paragraph", std::to_string(wrapped.size()));
  check(wordCount("# Title two\n\n1. One `a b c` [two words](x.md) **bold**\n- item | — |\n|---|---|\n") == 8, "1D test 3 tool: word count",
        std::to_string(wordCount("# Title two\n\n1. One `a b c` [two words](x.md) **bold**\n- item | — |\n|---|---|\n")));
  const std::vector<std::string> links = relativeLinks("[a](b.md#frag) [c](https://x.y/z) [d](#top) `[e](f.md)` [g](../h.md)");
  check(links == std::vector<std::string>({"b.md", "../h.md"}), "1D test 3 tool: relative links only", std::to_string(links.size()));
  const std::vector<std::string> refs = relativeLinks("See [x][r] and [y].\n\n[r]: missing-file.md \"Title\"\n   [y]: <other file.md#sec>\n[z]: https://x.y/z\n    [code]: indented.md\n");
  check(refs == std::vector<std::string>({"missing-file.md", "other file.md"}), "1D test 3 tool: reference-style link definitions are read",
        std::to_string(refs.size()));
  check(readmeGuidesSection("# T\n## A\nno\n## User guides\nyes\n## B\nno\n") == "yes\n", "1D test 3 tool: README section extraction");
}

// Test 2.
void guideLabelCases(const fs::path& repo) {
  std::size_t files = 0;
  const std::set<std::string> literals = sourceLiterals(repo, &files);
  check(files > 100 && literals.size() > 1000, "1D test 2: the native sources were found and scanned", std::to_string(files) + " files");
  const std::vector<fs::path> guides = guideFiles(repo);
  check(guides.size() >= 2, "1D test 2: docs/user holds the guides", std::to_string(guides.size()));
  for (const fs::path& guide : guides) {
    const std::string name = guide.filename().string();
    const std::vector<std::string> spans = boldSpans(readFile(guide));
    check(!spans.empty(), "1D test 2: " + name + " quotes at least one label");
    std::set<std::string> seen;
    for (const std::string& span : spans) {
      if (!seen.insert(span).second) continue;
      check(literals.count(span) == 1, "1D test 2: " + name + ": bold label '" + span + "' is a whole string literal in the native sources",
            "rename it in the guide, or restore the label in the code");
    }
  }
}

// Test 3.
void guideLengthAndLinkCases(const fs::path& repo) {
  struct Limit {
    const char* file;
    std::size_t words;
  };
  // E17 1D.10: the getting-started limit is 800, not the 900 of spec 1D test 3. The owner had the
  // guide trimmed on 2026-11-25 ("Intimidatingly verbose text is also bad user experience"), and it
  // stands at 744 words; the lower limit keeps it from growing back ([F] ruling 58).
  for (const Limit& limit : {Limit{"solidworks-export.md", 450}, Limit{"getting-started.md", 800}}) {
    const fs::path path = repo / "docs" / "user" / limit.file;
    check(fs::is_regular_file(path), std::string("1D test 3: ") + limit.file + " exists", path.string());
    if (!fs::is_regular_file(path)) continue;
    const std::size_t words = wordCount(readFile(path));
    check(words > 100 && words < limit.words, std::string("1D test 3: ") + limit.file + " is under " + std::to_string(limit.words) + " words",
          std::to_string(words) + " words");
  }
  for (const fs::path& guide : guideFiles(repo)) {
    for (const std::string& target : relativeLinks(readFile(guide))) {
      std::error_code ec;
      check(fs::is_regular_file((guide.parent_path() / utf8Path(target)).lexically_normal(), ec),
            "1D test 3: " + guide.filename().string() + ": the link '" + target + "' resolves to a file", target);
    }
  }
  const fs::path readmePath = repo / "README.md";
  check(fs::is_regular_file(readmePath), "1D test 3: README.md exists", readmePath.string());
  const std::string readme = readFile(readmePath);
  check(readme.find("docs/user/getting-started.md") != std::string::npos, "1D test 3: README.md contains docs/user/getting-started.md");
  const std::string section = readmeGuidesSection(readme);
  check(!section.empty(), "1D test 3: README.md has a \"## User guides\" section");
  check(section.find("docs/user/getting-started.md") != std::string::npos && section.find("docs/user/solidworks-export.md") != std::string::npos,
        "1D test 3: the README's User guides section links both guides");
  const std::vector<std::string> links = relativeLinks(section);
  check(links.size() >= 2, "1D test 3: the README's User guides section has relative links", std::to_string(links.size()));
  for (const std::string& target : links) {
    std::error_code ec;
    check(fs::is_regular_file((repo / utf8Path(target)).lexically_normal(), ec), "1D test 3: README.md: the link '" + target + "' resolves to a file", target);
  }
}

}  // namespace

int main(int argc, char** argv) {
  const fs::path repo = argc > 1 ? fs::path(argv[1]) : fs::path("..");
  const fs::path work = fs::current_path() / "help_docs_test_work";
  std::error_code ec;
  fs::remove_all(work, ec);
  fs::create_directories(work);

  tableCases(repo);
  issueFormCases(repo);
  guideToolCases();
  guideLabelCases(repo);
  guideLengthAndLinkCases(repo);
  resolveCases();
  releaseNameCases(work);
  releaseNameLimitCases(work);
  releaseLineCases();
  planCases();
  notepadCases();

  const std::string dir = executableDirectory();
  check(!dir.empty() && fs::path(dir).is_absolute(), "1D test 1: executableDirectory() is an absolute directory", dir);
#ifndef _WIN32
  const std::string self = argc > 0 ? fs::path(argv[0]).filename().string() : "";
  check(!dir.empty() && fileExists(dir + "/" + self), "1D test 1: this test's own binary is in executableDirectory()", dir + "/" + self);
  spawnCases(work);
#endif
  fs::remove_all(work, ec);
  return cryo::testing::exitCode();
}
