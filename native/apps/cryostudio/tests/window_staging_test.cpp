// ============================================================================================
// window_staging_test.cpp — direct window startup source/modifier policy tests.
// ============================================================================================
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

#include "cli_options.hpp"
#include "window_startup.hpp"
#include "plate_import.hpp"
#include "window_staging.hpp"

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"

#include <nlohmann/json.hpp>

namespace {

namespace fs = std::filesystem;

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

bool contains(const std::string& value, const std::string& part) {
  return value.find(part) != std::string::npos;
}

struct TemporaryFiles {
  fs::path design = fs::temp_directory_path() / "cryostudio_window_staging_test.design.json";
  fs::path mesh = fs::temp_directory_path() / "cryostudio_window_staging_test.stl";
  // E17 1A.2: a plate design that names the procedural sample mesh (no embedded geometry), so
  // --plate-demo attaches the sample after loading it.
  fs::path sampleDesign =
      fs::temp_directory_path() / "cryostudio_window_staging_test.sample.design.json";

  TemporaryFiles() {
    std::error_code ignored;
    fs::remove(design, ignored);
    fs::remove(mesh, ignored);
    fs::remove(sampleDesign, ignored);
  }

  ~TemporaryFiles() {
    std::error_code ignored;
    fs::remove(design, ignored);
    fs::remove(mesh, ignored);
    fs::remove(sampleDesign, ignored);
  }
};

bool writeText(const fs::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary);
  out << text;
  return out.good();
}

}  // namespace

int main() {
  TemporaryFiles files;

  cryo::app::AppState seed;
  const cryo::app::DemoDesign* seedDemo = cryo::app::findDemo("r290-chiller-1kw");
  check(seedDemo != nullptr, "test fixture demo exists");
  if (seedDemo != nullptr) seed.setGraph(seedDemo->nodes, seedDemo->edges);
  check(writeText(files.design, seed.serializeDesign()), "temporary design fixture writes");
  check(writeText(files.mesh,
                  "solid triangle\n"
                  "  facet normal 0 0 1\n"
                  "    outer loop\n"
                  "      vertex 0 0 0\n"
                  "      vertex 10 0 0\n"
                  "      vertex 0 10 0\n"
                  "    endloop\n"
                  "  endfacet\n"
                  "endsolid triangle\n"),
        "temporary STL fixture writes");

  {
    cryo::app::AppState app;
    app.setView(cryo::app::AppView::Results);
    cryostudio::Options opts;
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && staged.error.empty(), "no source is a valid startup no-op");
    check(app.view == cryo::app::AppView::Results && app.nodes.empty(),
          "no-source startup preserves AppState");
    check(staged.startupRun == cryostudio::WindowStartupRun::None && staged.notices.empty(),
          "no-source startup leaves Run intent and notices empty");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.demoRun = "r290-chiller-1kw";
    opts.loadDemo = "cascade-minus45-400w";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && contains(staged.error, "choose at most one"),
          "conflicting startup sources are rejected");
    check(staged.startupRun == cryostudio::WindowStartupRun::None,
          "rejected source combinations cannot encode a startup Run");
    check(app.nodes.empty() && app.view == cryo::app::AppView::Builder,
          "source conflict is rejected before mutation");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.loadDemo = "r290-chiller-1kw";
    opts.selectNode = "demo1-comp";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && !app.nodes.empty() && app.view == cryo::app::AppView::Builder,
          "load-demo stages its graph on Builder");
    check(app.selectedNodeId == std::optional<std::string>{"demo1-comp"},
          "select applies after the selected source");
    check(staged.startupRun == cryostudio::WindowStartupRun::None,
          "load-demo does not select a startup Run");
    check(staged.notices.size() == 2 &&
              staged.notices[0] ==
                  "load-demo: staged 'r290-chiller-1kw' on the Builder view" &&
              staged.notices[1] == "load-demo: selected 'demo1-comp'",
          "load-demo preserves stdout marker text");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.demoRun = "cascade-minus45-400w";
    opts.ws.wsDemo = true;
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && staged.startupRun == cryostudio::WindowStartupRun::DemoCycle,
          "demo-run stages the cycle Run intent");
    check(!app.nodes.empty() && app.view == cryo::app::AppView::Workshop,
          "ws-demo overrides the demo-run landing view");
    check(staged.notices.size() == 2 &&
              staged.notices.back() == "ws-demo: staged the Workshop view",
          "view override is reported after source staging");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.ws.wsDemo = true;
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.view == cryo::app::AppView::Workshop,
          "ws-demo remains valid without a startup source");
  }

  {
    cryo::app::AppState app;
    app.setView(cryo::app::AppView::Results);
    cryostudio::Options opts;
    opts.openPath = files.design.string();
    opts.meshPath = files.mesh.string();
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.nodes.size() == 4 && app.view == cryo::app::AppView::Builder,
          "open loads a serialized design and lands Builder");
    check(app.plate.rawImport != nullptr && app.plate.meshTriangles == 1 &&
              app.plate.meshName == files.mesh.filename().string(),
          "open --mesh uses the transform-aware STL import pipeline");
    check(staged.notices.size() == 2 && contains(staged.notices[1], "imported mesh"),
          "open mesh import emits its own notice");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.plateDemo = files.design.string();
    opts.importStl = files.mesh.string();
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && staged.startupRun == cryostudio::WindowStartupRun::DemoPlate,
          "plate-demo stages the plate Run intent");
    check(app.view == cryo::app::AppView::Platelab && app.plate.rawImport != nullptr,
          "plate-demo accepts --import-stl and lands Plate Lab");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.demoRun = "not-a-demo";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && staged.error == "demo-run: unknown demo id 'not-a-demo'",
          "invalid demo id reports its source");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.openPath = "__missing_window_staging_design__.json";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && contains(staged.error, "cannot open design file"),
          "invalid open path is reported without printing");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.plateDemo = "__missing_window_staging_plate_design__.json";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && staged.error ==
                            "plate-demo: cannot open "
                            "__missing_window_staging_plate_design__.json",
          "plate-demo missing-path marker remains byte-compatible");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.openPath = files.design.string();
    opts.meshPath = "__missing_window_staging_mesh__.stl";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && contains(staged.error, "open: mesh: cannot open stl"),
          "invalid open mesh path is attributed to the mesh modifier");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.plateDemo = files.design.string();
    opts.importStl = "__missing_window_staging_import__.stl";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && contains(staged.error, "plate-demo: import-stl: cannot open stl"),
          "invalid plate-demo import path is attributed to import-stl");
  }

  {
    struct RejectedModifier {
      cryostudio::Options opts;
      const char* expected;
      const char* message;
    };

    RejectedModifier cases[6];
    cases[0].opts.meshPath = "unused.stl";
    cases[0].expected = "--mesh requires --open";
    cases[0].message = "mesh without a source is rejected";
    cases[1].opts.importStl = "unused.stl";
    cases[1].expected = "--import-stl requires --plate-demo";
    cases[1].message = "import-stl without a source is rejected";
    cases[2].opts.demoRun = "r290-chiller-1kw";
    cases[2].opts.meshPath = "unused.stl";
    cases[2].expected = "--mesh requires --open";
    cases[2].message = "mesh with demo-run is rejected";
    cases[3].opts.loadDemo = "r290-chiller-1kw";
    cases[3].opts.importStl = "unused.stl";
    cases[3].expected = "--import-stl requires --plate-demo";
    cases[3].message = "import-stl with load-demo is rejected";
    cases[4].opts.plateDemo = files.design.string();
    cases[4].opts.meshPath = "unused.stl";
    cases[4].expected = "--mesh requires --open";
    cases[4].message = "plate-demo rejects the open-only mesh modifier";
    cases[5].opts.openPath = files.design.string();
    cases[5].opts.importStl = "unused.stl";
    cases[5].expected = "--import-stl requires --plate-demo";
    cases[5].message = "open rejects the plate-demo-only import modifier";

    for (const RejectedModifier& item : cases) {
      cryo::app::AppState app;
      const cryostudio::WindowStagingResult staged =
          cryostudio::stageWindowStartup(app, item.opts);
      check(!staged.ok && contains(staged.error, item.expected), item.message);
      check(app.nodes.empty() && app.plate.rawImport == nullptr,
            "incompatible geometry modifier is rejected before mutation");
    }
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.selectNode = "demo1-comp";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && contains(staged.error, "--select requires"),
          "select without a populated source is rejected");
  }

  // ------------------------------------------------------------------------------------------
  // E14/Q1 (D-E14-19), the FOURTH import door: importStlIntoApp backs --import-stl for
  // plate_e2e_cli / transient_cli / window_staging. The owner's decision ("anything that loads
  // a STL/STEP loads by -y by default") covers it, but the plan's enumeration named only the
  // native GUI panel, the web store and the legacy CLI, so it shipped landing the identity -z.
  // Same shape as the pin Q1 added for the legacy CLI door (legacy_plate_cli_e2e.cmake).
  // ------------------------------------------------------------------------------------------
  {
    // The STRUCT default is the absent/identity value and must NOT move — only the doors do.
    check(cryo::app::MeshImportSettings{}.loadFace == cryo::app::LoadFace::NegZ,
          "import door: MeshImportSettings struct default stays -z (identity)");
  }

  {
    // A FRESH landing — nothing in AppState names this mesh — defaults to -y.
    cryo::app::AppState app;
    std::string error = "unset";
    const bool ok = cryostudio::importStlIntoApp(app, files.mesh.string(), error);
    check(ok && error.empty(), "import door: fresh --import-stl of a valid STL succeeds");
    check(app.plate.meshName.has_value() &&
              *app.plate.meshName == files.mesh.filename().string(),
          "import door: fresh --import-stl records the mesh name");
    check(app.plate.meshImport.loadFace == cryo::app::LoadFace::NegY,
          "import door: a FRESH --import-stl defaults loadFace to -y (D-E14-19)");
  }

  {
    // A RE-import of the SAME mesh name keeps the saved settings untouched — the keepSettings
    // arm. Authored as an explicit +z so a regression to the blanket -y override is visible.
    cryo::app::AppState app;
    std::string error = "unset";
    check(cryostudio::importStlIntoApp(app, files.mesh.string(), error),
          "import door: first landing succeeds");
    cryo::app::MeshImportSettings saved = app.plate.meshImport;
    saved.loadFace = cryo::app::LoadFace::PosZ;
    app.setMeshImport(saved);
    check(app.plate.meshImport.loadFace == cryo::app::LoadFace::PosZ,
          "import door: the saved +z takes effect before the re-import");
    check(cryostudio::importStlIntoApp(app, files.mesh.string(), error),
          "import door: re-import of the same name succeeds");
    check(app.plate.meshImport.loadFace == cryo::app::LoadFace::PosZ,
          "import door: a RE-import keeps the saved loadFace (+z), never forcing -y");
  }

  // ------------------------------------------------------------------------------------------
  // E17 1A.2, spec 1A acceptance test 5: the modified state each startup source leaves. --open,
  // --load-demo and --demo-run start clean; --open --mesh, --plate-demo with the sample mesh and
  // --import-stl start modified (no rebase after a geometry change the file does not hold).
  // ------------------------------------------------------------------------------------------
  {
    nlohmann::json sample = nlohmann::json::parse(seed.serializeDesign());
    sample["plate"]["meshName"] = cryo::plate::kSampleMeshName;
    check(writeText(files.sampleDesign, sample.dump()), "sample-mesh plate design fixture writes");
  }

  {
    cryo::app::AppState app;
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, cryostudio::Options{});
    check(staged.ok && !app.documentDirty(), "test 5: plain launch (no source) is clean");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.openPath = files.design.string();
    opts.selectNode = "demo1-comp";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && staged.activeDocumentPath.has_value() && !app.documentDirty(),
          "test 5: --open D is clean (view and selection are not document state)");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.openPath = files.design.string();
    opts.meshPath = files.mesh.string();
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.plate.rawImport != nullptr && app.documentDirty(),
          "test 5: --open D --mesh M is dirty");
  }

  {
    cryo::app::AppState app;
    app.setAmbient(310.0, std::nullopt);
    cryostudio::Options opts;
    opts.loadDemo = "r290-chiller-1kw";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && !staged.activeDocumentPath.has_value() && !app.documentDirty(),
          "test 5: --load-demo is clean");
    check(app.ambient.T == 298.15 && !app.nodes.empty(),
          "test 5: --load-demo is a new design plus the demo graph (no carry-over)");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.demoRun = "r290-chiller-1kw";
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && !app.documentDirty(), "test 5: --demo-run is clean");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.plateDemo = files.sampleDesign.string();
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.plate.mesh != nullptr &&
              app.plate.meshName == std::optional<std::string>{cryo::plate::kSampleMeshName},
          "test 5: --plate-demo attaches the sample mesh");
    check(app.documentDirty(), "test 5: --plate-demo with the sample mesh is dirty");
  }

  {
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.plateDemo = files.design.string();
    opts.importStl = files.mesh.string();
    const cryostudio::WindowStagingResult staged =
        cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.documentDirty(), "test 5: --plate-demo --import-stl is dirty");
  }

  {
    // E18 [F] ruling 35 (2A.4): a design that names the sample, carries a generator block and
    // embeds no geometry. --plate-demo stages it with the sample as the plate and the block kept,
    // and a save after the staging writes the block back.
    const fs::path generatorDesign =
        fs::temp_directory_path() / "cryostudio_window_staging_test.generator.design.json";
    cryo::app::AppState author;
    author.createColdPlate(cryo::plate::ColdPlatePattern::Parallel);
    nlohmann::ordered_json document = nlohmann::ordered_json::parse(author.serializeDesign());
    document["plate"].erase("geometry");
    document["plate"]["meshName"] = cryo::plate::kSampleMeshName;
    check(writeText(generatorDesign, document.dump()), "generator sentinel fixture writes");
    cryo::app::AppState app;
    app.createColdPlate(cryo::plate::ColdPlatePattern::Serpentine);  // a session mesh first
    const auto sessionMesh = app.plate.mesh;
    cryostudio::Options opts;
    opts.plateDemo = generatorDesign.string();
    const cryostudio::WindowStagingResult staged = cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.plate.generator.has_value() && app.plate.generator->spec.has_value(),
          "ruling 35: --plate-demo keeps the generator block of a sample-sentinel design");
    check(app.plate.mesh != nullptr && app.plate.mesh != sessionMesh &&
              app.plate.mesh->positions == cryo::plate::generateSamplePlate().positions &&
              app.plate.meshName == std::optional<std::string>{cryo::plate::kSampleMeshName},
          "ruling 35: the sample is the plate, never the session mesh");
    const nlohmann::ordered_json saved = nlohmann::ordered_json::parse(app.serializeDesign());
    check(saved["plate"].contains("generator") &&
              saved["plate"]["generator"] == document["plate"]["generator"],
          "ruling 35: a save after --plate-demo staging writes the block back");
    std::error_code ignored;
    fs::remove(generatorDesign, ignored);
  }

  // E17 1A.7 (ruling 53): the --open path is decoded once (nativeArgToUtf8) before window startup
  // reads it as UTF-8.
  {
    // (a) On POSIX the argument is bytes already and passes through unchanged, so a UTF-8 file
    // name opens as it is. (On Windows the ANSI-bytes case below is the one that exercises the
    // conversion.) "café-设计.design.json" is U+00E9, U+8BBE, U+8BA1 in UTF-8.
    const std::string utf8Name = "cryostudio_window_staging_test_caf\xC3\xA9-\xE8\xAE\xBE\xE8\xAE\xA1.design.json";
    const fs::path utf8Design = fs::temp_directory_path() / fs::path(std::u8string(utf8Name.begin(), utf8Name.end()));
#ifndef _WIN32
    check(writeText(utf8Design, seed.serializeDesign()), "non-ASCII design fixture writes");
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.openPath = (fs::temp_directory_path() / utf8Name).string();
    const cryostudio::WindowStagingResult staged = cryostudio::stageWindowStartup(app, opts);
    check(staged.ok && app.nodes.size() == 4 && app.view == cryo::app::AppView::Builder,
          "POSIX: --open with a non-ASCII UTF-8 file name opens it");
    check(staged.notices.size() == 1 && staged.notices[0] == "open: staged '" + opts.openPath +
                                                                 "' on the Builder view",
          "the staged notice names the path as given");
    check(staged.activeDocumentPath.has_value() && !staged.activeDocumentPath->empty(),
          "the opened non-ASCII file becomes the document destination");
    cryostudio::WindowDocumentSession session;
    std::string error;
    cryo::app::AppState direct;
    check(cryostudio::openStartupDesign(direct, session, opts.openPath, error) && error.empty() &&
              direct.nodes.size() == 4,
          "openStartupDesign opens a non-ASCII UTF-8 path on POSIX");
    // --mesh with a non-ASCII STL name: the mesh name is the UTF-8 file name (importStlIntoApp
    // decodes the argument once for the size check and the name).
    const std::string meshName = "cryostudio_window_staging_test_m\xC3\xA9sh.stl";
    const fs::path utf8Mesh = fs::temp_directory_path() / fs::path(std::u8string(meshName.begin(), meshName.end()));
    fs::copy_file(files.mesh, utf8Mesh, fs::copy_options::overwrite_existing);
    cryo::app::AppState meshApp;
    cryostudio::Options meshOpts;
    meshOpts.openPath = opts.openPath;
    meshOpts.meshPath = (fs::temp_directory_path() / meshName).string();
    const cryostudio::WindowStagingResult meshStaged = cryostudio::stageWindowStartup(meshApp, meshOpts);
    check(meshStaged.ok && meshApp.plate.meshName == std::optional<std::string>{meshName},
          "POSIX: --mesh with a non-ASCII UTF-8 file name imports it under that name");
    std::error_code ignoredPosix;
    fs::remove(utf8Design, ignoredPosix);
    fs::remove(utf8Mesh, ignoredPosix);
#else
    // (b) A character the active code page can represent, so the ANSI bytes of the token are
    // what parseWindowsCommandLine hands over. Skipped, with a line, when none maps.
    const wchar_t candidates[] = {L'\u00E9', L'\u4E2D', L'\u044F'};
    std::wstring chosen;
    std::string ansiChar;
    for (const wchar_t c : candidates) {
      BOOL usedDefault = FALSE;
      char buffer[8] = {};
      const int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, &c, 1, buffer, sizeof(buffer),
                                        nullptr, &usedDefault);
      if (n > 0 && !usedDefault) {
        chosen.assign(1, c);
        ansiChar.assign(buffer, static_cast<std::size_t>(n));
        break;
      }
    }
    if (chosen.empty()) {
      std::printf("SKIP: no candidate character is in the active code page; ANSI --open case\n");
    } else {
      const fs::path wideDesign =
          fs::temp_directory_path() / (L"cryostudio_window_staging_test_" + chosen + L".design.json");
      check(writeText(wideDesign, seed.serializeDesign()), "ANSI-name design fixture writes");
      cryo::app::AppState app;
      cryostudio::Options opts;
      opts.openPath = fs::temp_directory_path().string() + "\\cryostudio_window_staging_test_" +
                      ansiChar + ".design.json";
      const cryostudio::WindowStagingResult staged = cryostudio::stageWindowStartup(app, opts);
      check(staged.ok && app.nodes.size() == 4,
            "Windows: --open with the ANSI bytes of a code-page character opens the file");
      std::error_code ignoredWin;
      fs::remove(wideDesign, ignoredWin);
    }
    (void)utf8Design;
#endif
  }

  {
    // (c) A path that does not exist, and a path that cannot be decoded (Windows only: POSIX
    // bytes are never refused), fail naming the path as given.
    cryo::app::AppState app;
    cryostudio::Options opts;
    opts.openPath = "__missing_caf\xC3\xA9_window_staging_design__.json";
    const cryostudio::WindowStagingResult staged = cryostudio::stageWindowStartup(app, opts);
    check(!staged.ok && staged.error == "open: cannot open design file: " + opts.openPath,
          "a missing --open path fails with the message naming the path as given");
    cryostudio::WindowDocumentSession session;
    std::string error;
    check(!cryostudio::openStartupDesign(app, session, opts.openPath, error) &&
              error == "cannot open design file: " + opts.openPath &&
              !session.activeDocumentPath.has_value(),
          "openStartupDesign names the path as given and leaves the session alone");
#ifdef _WIN32
    // 0xFF 0xFF is not a valid sequence in a double-byte code page; in a single-byte page it may
    // decode, in which case the file simply does not exist. Either way the open fails by name.
    const std::string undecodable = "__window_staging_\xFF\xFF.json";
    error.clear();
    check(!cryostudio::openStartupDesign(app, session, undecodable, error) &&
              error == "cannot open design file: " + undecodable,
          "Windows: an undecodable or missing ANSI path fails naming the path as given");
#endif
  }

  return failures == 0 ? 0 : 1;
}
