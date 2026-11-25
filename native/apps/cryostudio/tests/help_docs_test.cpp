// ============================================================================================
// help_docs_test.cpp — E17 1D.2, spec 1D acceptance test 1 (the Help table, target resolution,
// the release name and the About release line), plus the decision and the act of openExternal.
//
// argv[1] is the repository root (${CMAKE_SOURCE_DIR}/..). Nothing here opens a browser or a
// document: the decision (planOpenExternal) is pure, and the Linux act (openExternalWith) is run
// with a recording script in place of xdg-open.
//
// Test 2 (every bold span of docs/user/*.md equals a source literal) belongs to step 1D.3, which
// ships those guides. The two existence checks below on docs/user and .github/ISSUE_TEMPLATE run
// once a directory exists (1D.3 and 1D.1 create them) and are skipped, with a printed note, while
// it does not; 1D.3 makes the docs/user one unconditional.
// ============================================================================================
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
  const bool haveGuides = fs::is_directory(repo / "docs" / "user");
  const bool haveForms = fs::is_directory(repo / ".github" / "ISSUE_TEMPLATE");
  if (!haveGuides) std::cout << "note: docs/user does not exist yet (step 1D.3); guide files not checked\n";
  // The forms exist since step 1D.1, so their directory is required.
  check(haveForms, "1D test 1: .github/ISSUE_TEMPLATE exists", (repo / ".github" / "ISSUE_TEMPLATE").string());
  for (const HelpLink& l : links) {
    const std::string label = std::string("1D test 1: '") + l.label + "' ";
    check(startsWith(l.url, repoUrl + "/"), label + "has a URL under kRepoUrl", l.url);
    const std::string local = l.localFile;
    const std::string url = l.url;
    const auto pos = url.find("template=");
    if (!local.empty()) {
      check(pos == std::string::npos, label + "a guide carries no template parameter");
      check(url == repoUrl + "/blob/main/docs/user/" + local, label + "URL is the blob/main page of its file", url);
      if (haveGuides) check(fs::exists(repo / "docs" / "user" / local), label + "localFile exists under docs/user", local);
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

    for (const char* id : {"app", "version"}) {
      const FormField* f = findField(fields, id);
      check(f != nullptr, tag + "has the '" + id + "' field");
      if (f) check(f->required, tag + "field '" + id + "' is required: true");
    }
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

}  // namespace

int main(int argc, char** argv) {
  const fs::path repo = argc > 1 ? fs::path(argv[1]) : fs::path("..");
  const fs::path work = fs::current_path() / "help_docs_test_work";
  std::error_code ec;
  fs::remove_all(work, ec);
  fs::create_directories(work);

  tableCases(repo);
  issueFormCases(repo);
  resolveCases();
  releaseNameCases(work);
  releaseLineCases();
  planCases();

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
