// ============================================================================================
// app::cold_plate_state — E18 / spec 2A acceptance test 4, "Edit keeps loads, ports, mode and
// undo" (step 2A.3): createColdPlate, applyColdPlateGenerator, carryFootprintByCentre, the
// generator guard of carryPlateItemsWithDatum, the creation methods, the generalised void invariant
// and clear-on-replace. Step 2A.4 adds Detach and Regenerate (each one marked undo step), and the
// void invariant re-derived from the current state so Run agrees with it after undo, redo and a
// cell-size change (E18 [F] ruling 35). The E19 cap amendment adds the void invariant under a raised
// and a lowered cell cap; E19 no-cap adds a cap far above the grid and the preset-load caller.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/conduction_memory.hpp"  // E19 no-cap: uniformHostBytes
#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/plate/cold_plate_generator.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"  // E19: meshBounds  // E19: the solve's own cap refusal
#include "cryo/plate/voxelize.hpp"  // E19: voxelize, the grid behind the raised-cap case
#include "design_file.hpp"  // DesignFile, for lowerDesign (E18 2A.7)
#include "golden.hpp"
#include "../../plate/tests/address_space_limit.hpp"  // E19: refusal before allocation

#include <nlohmann/json.hpp>

using namespace cryo;
using namespace cryo::app;
using cryo::plate::ColdPlatePattern;
using cryo::plate::ColdPlateSpec;
using cryo::testing::check;
using cryo::testing::fail;
using cryo::testing::validationRoot;

namespace {

std::string readFile(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::ostringstream s;
  s << in.rdbuf();
  return s.str();
}

std::string str(double v) {
  std::ostringstream s;
  s.precision(17);
  s << v;
  return s.str();
}

TriangleMesh testBox(double x0, double y0, double z0, double x1, double y1, double z1) {
  const std::array<std::array<double, 3>, 8> c{{
      {x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
      {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
  }};
  const int faces[6][4] = {
      {0, 1, 2, 3}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7},
  };
  TriangleMesh mesh;
  auto push = [&](int i) {
    for (int a = 0; a < 3; a++)
      mesh.positions.push_back(static_cast<float>(c[static_cast<size_t>(i)][static_cast<size_t>(a)]));
  };
  for (const auto& f : faces) {
    push(f[0]); push(f[1]); push(f[2]);
    push(f[0]); push(f[2]); push(f[3]);
  }
  return mesh;
}

TriangleMesh concatTwo(const TriangleMesh& a, const TriangleMesh& b) {
  TriangleMesh m = a;
  m.positions.insert(m.positions.end(), b.positions.begin(), b.positions.end());
  return m;
}

bool sameBox(const std::optional<PortRegion>& port, const PortBox& box) {
  if (!port) return false;
  const PortBox* b = std::get_if<PortBox>(&*port);
  return b && b->min == box.min && b->max == box.max;
}

bool sameRegion(const std::optional<PortRegion>& a, const std::optional<PortRegion>& b) {
  if (a.has_value() != b.has_value()) return false;
  if (!a) return true;
  if (a->index() != b->index()) return false;
  if (const PortBox* x = std::get_if<PortBox>(&*a)) {
    const PortBox& y = std::get<PortBox>(*b);
    return x->min == y.min && x->max == y.max;
  }
  const PortSphere& x = std::get<PortSphere>(*a);
  const PortSphere& y = std::get<PortSphere>(*b);
  return x.center == y.center && x.radius == y.radius;
}

// The band 2A.1 emits under E18 [F] ruling 27: the mouth section of the cavity, 2 mm into the
// channel, padded by kPortBandPad on every bound. Checked by value, not only against the generator.
bool bandIs(const std::optional<PortRegion>& port, std::array<double, 3> lo, std::array<double, 3> hi) {
  if (!port) return false;
  const PortBox* b = std::get_if<PortBox>(&*port);
  if (!b) return false;
  const double pad = cryo::plate::kPortBandPad;
  for (std::size_t a = 0; a < 3; ++a)
    if (std::abs(b->min[a] - (lo[a] - pad)) > 1e-15 || std::abs(b->max[a] - (hi[a] + pad)) > 1e-15)
      return false;
  return true;
}

std::array<double, 2> centreOffset(const HeatSourceRect& r, const ColdPlateSpec& spec) {
  return {r.x + r.w / 2 - spec.lengthX / 2, r.y + r.d / 2 - spec.widthY / 2};
}

const HeatSourceRect* findLoad(const AppState& s, const std::string& label) {
  for (const HeatSourceRect& r : s.plate.load.sources)
    if (r.label == std::optional<std::string>(label)) return &r;
  return nullptr;
}

// ---- Acceptance test 4, the edit, the revision, one undo step, the mode, undo ---------------
void editKeepsLoadsPortsModeAndUndo() {
  AppState s;
  s.createColdPlate(ColdPlatePattern::Parallel);
  const ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
  check(s.plate.generator && s.plate.generator->spec == spec && s.plate.generator->verbatim.empty(),
        "create: the block holds the default Parallel spec");
  check(s.plate.mesh != nullptr && s.plate.meshName == std::optional<std::string>("Cold plate"),
        "create: the generated mesh is the plate, named Cold plate");
  const HeatSourceRect* found = findLoad(s, "die");
  check(found != nullptr && s.plate.load.sources.size() == 1, "create: the design's own die is kept (a load exists)");
  if (!found || !s.plate.mesh) return;
  const HeatSourceRect dieBefore = *found;
  const HeatSourceRect* die = &dieBefore;

  // Set the wetted mode away from InternalChannels: an edit must not touch it.
  s.plate.wettedMode = WettedMode::AllExceptBase;
  s.markPlateInputChanged();
  const std::array<double, 2> offset0 = centreOffset(*die, spec);
  const std::shared_ptr<const TriangleMesh> oldMesh = s.plate.mesh;
  const std::optional<PortRegion> oldInlet = s.plate.channels.inlet;
  const PlateChannelsUI channelsBefore = s.plate.channels;
  const uint64_t rev0 = s.plateInputRevision;
  const std::size_t depth0 = s.editHistoryStats().undoDepth;

  // geometry_document_test's transaction pattern: begin, one committed field, commit, undo.
  ColdPlateSpec longer = spec;
  longer.lengthX = 0.1;
  s.beginPlateEdit();
  const auto error = s.applyColdPlateGenerator(longer);
  check(!error.has_value(), "apply: lengthX 100 mm validates", error ? error->message : "");
  check(s.hasPendingUserEdit(), "apply: the user mutator marks the open transaction");
  check(s.plateInputRevision == rev0 + 1, "apply: the plate input revision rose by exactly 1",
        std::to_string(s.plateInputRevision - rev0));
  check(s.commitPlateEdit(), "apply: the commit pushes a step");
  check(s.editHistoryStats().undoDepth == depth0 + 1 && s.undoLabel() == "Edit cold plate",
        "apply: exactly one undo step was recorded, labelled Edit cold plate",
        std::to_string(s.editHistoryStats().undoDepth - depth0) + " " + s.undoLabel());
  check(s.plateInputRevision == rev0 + 1, "apply: the commit adds no revision bump");

  const HeatSourceRect* moved = findLoad(s, "die");
  check(moved != nullptr, "apply: the die is still there");
  if (moved) {
    const std::array<double, 2> offset1 = centreOffset(*moved, longer);
    check(std::abs(offset1[0] - offset0[0]) <= 1e-15 && std::abs(offset1[1] - offset0[1]) <= 1e-15,
          "apply: the die centre to plate centre offset is unchanged",
          str(offset0[0]) + "," + str(offset0[1]) + " -> " + str(offset1[0]) + "," + str(offset1[1]));
    check(moved->w == die->w && moved->d == die->d && moved->power == 400,
          "apply: the carry moves the die and never resizes it");
  }
  const auto generated = cryo::plate::generateColdPlate(longer);
  check(sameBox(s.plate.channels.inlet, generated.inlet) && sameBox(s.plate.channels.outlet, generated.outlet),
        "apply: channels.inlet and channels.outlet equal the generated bands");
  // Ruling 27's band for the 100 mm plate: x from the 5 mm end wall 2 mm in, y over the eight
  // channels (7 to 53 mm), z over the channel depth (3 to 7 mm); the outlet at the xMax mouth.
  check(bandIs(s.plate.channels.inlet, {0.005, 0.007, 0.003}, {0.007, 0.053, 0.007}),
        "apply: the inlet is the mouth section of the cavity padded by 1 um (ruling 27)");
  check(bandIs(s.plate.channels.outlet, {0.093, 0.007, 0.003}, {0.095, 0.053, 0.007}),
        "apply: the outlet is the far mouth section padded by 1 um (ruling 27)");
  check(s.plate.wettedMode == WettedMode::AllExceptBase, "apply: wettedMode is still AllExceptBase");
  check(s.plate.channels.enabled == channelsBefore.enabled && s.plate.channels.source == channelsBefore.source &&
            s.plate.channels.phase == channelsBefore.phase &&
            s.plate.channels.mdotManual == channelsBefore.mdotManual &&
            s.plate.channels.inletTemperature == channelsBefore.inletTemperature &&
            s.plate.channels.inletPressureManual == channelsBefore.inletPressureManual,
        "apply: the channel settings other than the ports are untouched");
  check(s.plate.generator && s.plate.generator->spec == longer && s.plate.mesh != oldMesh,
        "apply: the block and the mesh follow the edit");
  check(!s.plate.result, "apply: AllExceptBase runs no void invariant and refuses nothing");

  // Undo restores lengthX 80 mm and the old mesh pointer.
  check(s.undoPlateEdit(), "undo: the step undoes");
  check(s.plate.generator && s.plate.generator->spec && s.plate.generator->spec->lengthX == 0.08,
        "undo: lengthX is 80 mm again");
  check(s.plate.mesh == oldMesh, "undo: the old mesh pointer is restored");
  check(sameRegion(s.plate.channels.inlet, oldInlet), "undo: the old inlet band is restored");
  const HeatSourceRect* back = findLoad(s, "die");
  check(back && back->x == die->x && back->y == die->y, "undo: the die is back where it was");
  check(s.plate.wettedMode == WettedMode::AllExceptBase, "undo: wettedMode is still AllExceptBase");

  // An invalid spec never replaces the plate, marks nothing and pushes no step.
  const uint64_t rev1 = s.plateInputRevision;
  const std::size_t depth1 = s.editHistoryStats().undoDepth;
  ColdPlateSpec bad = spec;
  bad.finThickness = 0;
  s.beginPlateEdit();
  const auto refused = s.applyColdPlateGenerator(bad);
  check(refused && refused->kind == cryo::plate::ColdPlateSpecErrorKind::WallTooThin &&
            refused->field == cryo::plate::ColdPlateField::FinThickness,
        "invalid: fin 0 returns its named error");
  check(!s.hasPendingUserEdit() && !s.commitPlateEdit() && s.editHistoryStats().undoDepth == depth1,
        "invalid: no mark and no undo step");
  check(s.plate.mesh == oldMesh && s.plateInputRevision == rev1 && s.plate.generator->spec == spec,
        "invalid: the plate, the revision and the block are unchanged");

  // Derived writes never mark: a carry, alone in a transaction, leaves it unmarked.
  s.beginPlateEdit();
  carryFootprintByCentre(s, {0.08, 0.06}, {0.08, 0.06});
  check(!s.hasPendingUserEdit(), "derived: carryFootprintByCentre never marks");
  check(!s.commitPlateEdit(), "derived: a zero carry pushes no step");
}

// ---- The carry rule: top/bottom loads, overhang, side faces, IHS block, analytic bodies -----
void carryByCentre() {
  AppState s;
  s.createColdPlate(ColdPlatePattern::Parallel);
  const ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
  HeatSourceRect edge{0.0, 0.02, 0.01, 0.01, 10, std::string("edge")};
  HeatSourceRect top{0.035, 0.025, 0.01, 0.01, 5, std::nullopt};
  top.face = LoadFaceDir::PosZ;
  HeatSourceRect side{0.01, 0.002, 0.01, 0.004, 3, std::string("side")};
  side.face = LoadFaceDir::PosX;
  s.plate.load.sources.push_back(edge);
  s.plate.load.sources.push_back(top);
  s.plate.load.sources.push_back(side);
  s.plate.ihsBlock = IhsBlockSpec{0.02, 0.01, 0.04, 0.04, 2.0};
  SourceBodySpec body;
  body.id = "gpu"; body.x = 0.03; body.y = 0.02; body.w = 0.02; body.d = 0.02; body.h = 0.002;
  body.power = 50;
  s.plate.sourceBodies = {body};

  // Shrink 80 -> 60 mm in x and grow 60 -> 70 mm in y: the centre moves -10 mm and +5 mm.
  ColdPlateSpec resized = spec;
  resized.lengthX = 0.06;
  resized.widthY = 0.07;
  s.applyColdPlateGenerator(resized);
  const auto& src = s.plate.load.sources;
  check(src.size() == 4, "carry: no load is dropped, an overhanging one included");
  if (src.size() != 4) return;
  check(std::abs(src[1].x - (-0.01)) < 1e-15 && std::abs(src[1].y - 0.025) < 1e-15,
        "carry: the edge load moves with the centre and now overhangs -x", str(src[1].x));
  check(std::abs(src[2].x - 0.025) < 1e-15 && std::abs(src[2].y - 0.03) < 1e-15,
        "carry: a +z load moves the same way");
  check(src[3].x == side.x && src[3].y == side.y && src[3].w == side.w && src[3].d == side.d,
        "carry: the side-face load is not moved");
  check(s.plate.ihsBlock && std::abs(s.plate.ihsBlock->x - 0.01) < 1e-15 &&
            std::abs(s.plate.ihsBlock->y - 0.015) < 1e-15 && s.plate.ihsBlock->w == 0.04 &&
            s.plate.ihsBlock->thicknessMm == 2.0,
        "carry: the IHS block keeps its offset from the centre");
  check(s.plate.sourceBodies.size() == 1 && std::abs(s.plate.sourceBodies[0].x - 0.02) < 1e-15 &&
            std::abs(s.plate.sourceBodies[0].y - 0.025) < 1e-15 && s.plate.sourceBodies[0].h == 0.002,
        "carry: the analytic source body keeps its offset from the centre");
  const std::string notice = s.plate.generatorNotice.value_or("");
  check(notice.find("\"edge\" now overhangs") != std::string::npos &&
            notice.find("Side-face loads were not moved: \"side\"") != std::string::npos &&
            notice.find("die") == std::string::npos && notice.find("load 3") == std::string::npos,
        "carry: the notice names the overhanging load and the unmoved side-face load only", notice);

  // The report itself, and an unlabelled load named by its place; a load pushed fully off is kept.
  AppState t;
  t.createColdPlate(ColdPlatePattern::Parallel);
  t.plate.load.sources = {HeatSourceRect{0.075, 0.0, 0.005, 0.01, 1, std::nullopt}};
  const FootprintCarryReport report = carryFootprintByCentre(t, {0.08, 0.06}, {0.02, 0.06});
  check(report.overhanging == std::vector<std::string>{"load 1"} && report.unmoved.empty() &&
            t.plate.load.sources.size() == 1 && std::abs(t.plate.load.sources[0].x - 0.045) < 1e-15,
        "carry: a load pushed fully off the plate is kept and listed as load 1");
  // Flush with an edge is not an overhang.
  t.plate.load.sources = {HeatSourceRect{0.0, 0.0, 0.08, 0.06, 1, std::string("full")}};
  check(carryFootprintByCentre(t, {0.08, 0.06}, {0.08, 0.06}).overhanging.empty(),
        "carry: a load flush with every edge does not overhang");

  // A component body is placed by its mesh, never by the carry.
  t.plate.sourceBodies = {body};
  t.plate.sourceBodies[0].component = 0;
  carryFootprintByCentre(t, {0.08, 0.06}, {0.1, 0.06});
  check(t.plate.sourceBodies[0].x == body.x, "carry: a component-tagged body is not moved");

  // No overhang and no side load: no notice (a stale one is cleared by the apply).
  AppState u;
  u.createColdPlate(ColdPlatePattern::Parallel);
  u.plate.generatorNotice = "stale";
  ColdPlateSpec wider = spec;
  wider.widthY = 0.07;
  u.applyColdPlateGenerator(wider);
  check(!u.plate.generatorNotice, "carry: nothing to report leaves no notice");

  // Undo and redo never leave a stale notice: an overhanging edit, undone, shows none; redone,
  // none either (the history keeps no notice). Review fix, E18 2A.3.
  AppState v;
  v.createColdPlate(ColdPlatePattern::Parallel);
  v.plate.load.sources = {HeatSourceRect{0.0, 0.02, 0.01, 0.01, 10, std::string("edge")}};
  v.markPlateInputChanged();
  ColdPlateSpec narrower = spec;
  narrower.lengthX = 0.06;
  v.beginPlateEdit();
  check(!v.applyColdPlateGenerator(narrower).has_value(), "notice: the narrowing edit validates");
  check(v.commitPlateEdit(), "notice: the narrowing edit is one step");
  check(v.plate.generatorNotice && v.plate.generatorNotice->find("\"edge\" now overhangs") != std::string::npos,
        "notice: the narrowing edit names the overhanging load", v.plate.generatorNotice.value_or(""));
  check(v.undoPlateEdit() && v.plate.generator && v.plate.generator->spec &&
            v.plate.generator->spec->lengthX == 0.08,
        "notice: the edit undoes to the 80 mm plate");
  check(!v.plate.generatorNotice, "notice: undo leaves no overhang notice on the restored plate",
        v.plate.generatorNotice.value_or(""));
  check(v.redoPlateEdit() && !v.plate.generatorNotice, "notice: redo brings back no stale notice");
}

// ---- The generator guard of the datum carry (2B's datum-carry case; E18 2A.7 moved it from
// carryPortsWithDatum onto carryPlateItemsWithDatum, [F] amendment C2, same assertions) -------
void datumCarryGuard() {
  auto build = [](AppState& s) {
    SourceBodySpec die;
    die.id = "die"; die.power = 50;
    s.plate.sourceBodies = {die};
    // 2B's case: a 60 x 40 x 8 mm plate, a die below it overhanging -x and -y, a bracket beside it.
    s.importPlateMesh(std::make_shared<TriangleMesh>(concatTwo(
                          concatTwo(testBox(0, 0, 0, .06, .04, .008),
                                    testBox(-.005, -.004, -.002, .015, .012, 0)),
                          testBox(-.012, .01, .001, -.002, .03, .006))),
                      "plate-die-bracket.stl");
    s.plate.channels.enabled = true;
    s.plate.channels.inlet = PortRegion{PortBox{{0.002, 0.015, 0.002}, {0.006, 0.025, 0.006}}};
    s.plate.channels.outlet = PortRegion{PortSphere{{0.055, 0.02, 0.004}, 0.002}};
  };
  std::vector<SourceBodySpec> tagged;
  {
    AppState s;
    build(s);
    check(s.plate.bodies.size() == 3, "guard: three components imported");
    s.plate.generator = ColdPlateGeneratorBlock{cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel), {}};
    const auto inlet = s.plate.channels.inlet;
    const auto outlet = s.plate.channels.outlet;
    tagged = s.plate.sourceBodies;
    tagged[0].component = 1;  // the die tagged: the plate minimum moves in y and z
    carryPlateItemsWithDatum(s, tagged, s.plate.meshImport.hiddenBodies);
    check(sameRegion(s.plate.channels.inlet, inlet) && sameRegion(s.plate.channels.outlet, outlet),
          "guard: with plate.generator set, carryPlateItemsWithDatum leaves both ports unchanged");
  }
  {
    AppState s;
    build(s);
    check(!s.plate.generator, "guard: the import leaves no generator");
    const auto inlet = s.plate.channels.inlet;
    const auto outlet = s.plate.channels.outlet;
    carryPlateItemsWithDatum(s, tagged, s.plate.meshImport.hiddenBodies);
    check(!sameRegion(s.plate.channels.inlet, inlet) && !sameRegion(s.plate.channels.outlet, outlet),
          "guard: with plate.generator cleared, the same call moves both ports");
  }
}

// ---- Creation methods, the generalised invariant and the seeding -----------------------------
void creationAndInvariant() {
  {
    AppState s;
    s.plate.load.sources.clear();
    const uint64_t rev0 = s.plateInputRevision;
    s.createColdPlate(ColdPlatePattern::Parallel);
    check(s.plateInputRevision == rev0 + 1, "create: one revision bump");
    // E17 1D.9 ([F] ruling 52; owner decision of 2026-11-24): the parallel plate is created
    // Uniform at 0.5 mm with no adaptive policy, as its serpentine sibling is, and its notice
    // states the measured accuracy and that a Uniform run has no Resolution check.
    const std::string notice = s.plate.creationMethodNotice.value_or("");
    check(s.plate.discretization && s.plate.discretization->mode == DiscretizationMode::Uniform &&
              !s.plate.discretization->adaptive && s.plate.voxelSize == 0.0005,
          "create parallel: cold-plate-parallel gives Uniform at 0.5 mm with no adaptive policy");
    check(notice.find("parallel cold plate uses Uniform/manual at 0.5 mm") != std::string::npos &&
              notice.find("about 0.15 K below a run at half the voxel size (0.25 mm)") != std::string::npos &&
              notice.find("not the limit either") != std::string::npos &&
              notice.find("A Uniform run has no Resolution check") != std::string::npos &&
              notice.find("Adaptive did not reach its 0.2 K target on this plate within the default budgets") !=
                  std::string::npos,
          "create parallel: the notice states the voxel size, the measured accuracy, the absent check and "
          "Adaptive's miss", notice);
    check(nlohmann::json::parse(s.serializeDesign())["plate"]["discretization"] ==
              nlohmann::json({{"version", 1}, {"mode", "uniform"}}),
          "create parallel: the authored discretization JSON is exact (Uniform, no adaptive policy)");
    check(!s.plate.result, "create parallel: the void invariant holds and nothing is refused");
    check(s.plate.wettedMode == WettedMode::InternalChannels && s.plate.channels.enabled &&
              s.plate.channels.source == ChannelsSource::Manual &&
              s.plate.channels.phase == ChannelPhase::SinglePhase && !s.plate.channels.fluid &&
              s.plate.channels.inletTemperature == 300 && s.plate.channels.mdotManual == 0.02 &&
              s.plate.channels.inletPressureManual == 2e5,
          "create: InternalChannels with Manual single-phase water at 300 K, 0.02 kg/s, 2e5 Pa");
    const auto& src = s.plate.load.sources;
    check(src.size() == 1 && src[0].label == std::optional<std::string>("die") && src[0].power == 200 &&
              src[0].w == 0.02 && src[0].d == 0.02 && std::abs(src[0].x - 0.03) < 1e-15 &&
              std::abs(src[0].y - 0.02) < 1e-15,
          "create: with no load, a centred 20 x 20 mm 200 W die is added");
    const auto generated = cryo::plate::generateColdPlate(cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel));
    check(sameBox(s.plate.channels.inlet, generated.inlet) && sameBox(s.plate.channels.outlet, generated.outlet),
          "create: the ports are the derived bands");
    check(s.plateInput().has_value(), "create: the plate lowers to a solve input");
  }
  {
    AppState s;
    s.createColdPlate(ColdPlatePattern::Serpentine);
    check(s.plate.discretization && s.plate.discretization->mode == DiscretizationMode::Uniform &&
              s.plate.voxelSize == 0.0005 && s.plate.creationMethodNotice &&
              s.plate.creationMethodNotice->find("serpentine") != std::string::npos &&
              s.plate.creationMethodNotice->find("lower bound") != std::string::npos,
          "create serpentine: Uniform at 0.5 mm with a notice (D-E18-5)", s.plate.creationMethodNotice.value_or(""));
    check(!s.plate.result, "create serpentine: the void invariant holds (one channel) and nothing is refused");
    ColdPlateSpec edited = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Serpentine);
    edited.channelCount = 5;
    check(!s.applyColdPlateGenerator(edited) && !s.plate.result,
          "apply serpentine: five passes still classify one channel at 0.5 mm");
  }
  {
    // Parallel under Uniform: 8 bores at 0.5 mm hold; at 2.5 mm the 2 mm fins are lost, the bores
    // merge, and the failed-result refusal is set.
    AppState s;
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    s.plate.voxelSize = 0.0005;
    ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
    spec.coverThickness = 0.004;
    spec.heightZ = 0.011;
    check(!s.applyColdPlateGenerator(spec) && !s.plate.result,
          "invariant: Parallel under Uniform at 0.5 mm classifies channelCount (8) channels");
    s.plate.voxelSize = 0.0025;
    spec.coverThickness = 0.003;
    spec.heightZ = 0.01;
    check(!s.applyColdPlateGenerator(spec), "invariant: the spec itself is valid");
    check(s.plate.result && !s.plate.result->ok && s.plate.result->error &&
              s.plate.result->error->find("8 enclosed channels") != std::string::npos,
          "invariant: at 2.5 mm the refusal names the 8 channels it expected",
          s.plate.result && s.plate.result->error ? *s.plate.result->error : "");
    check(s.plate.generator && s.plate.generator->spec == spec, "invariant: the refused plate keeps its block");
  }
}

// ---- Clear-on-replace, undo past create, the legacy load -------------------------------------
void clearOnReplaceAndLegacy() {
  {
    AppState s;
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.generatorNotice = "notice";
    s.setPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
    check(!s.plate.generator && !s.plate.generatorNotice, "replace: setPlateMesh clears the block and its notice");
  }
  {
    AppState s;
    s.createColdPlate(ColdPlatePattern::Serpentine);
    s.importPlateMesh(std::make_shared<const TriangleMesh>(testBox(0, 0, 0, .05, .04, .01)), "block.stl");
    check(!s.plate.generator && !s.plate.generatorNotice, "replace: importPlateMesh clears the block");
  }
  {
    AppState s;
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.loadPlateDesignPreset("waterblock");
    check(!s.plate.generator, "replace: a preset load clears the block");
  }
  {
    // Undo past createColdPlate restores the previous mesh and leaves no generator.
    AppState s;
    s.setPlateMesh(std::make_shared<const TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
    const auto sample = s.plate.mesh;
    s.beginPlateEdit();
    s.createColdPlate(ColdPlatePattern::Parallel);
    check(s.commitPlateEdit() && s.undoLabel() == "New cold plate", "create: one undo step labelled New cold plate");
    check(s.undoPlateEdit() && s.plate.mesh == sample && !s.plate.generator,
          "undo past create: the previous mesh is back and no generator remains");
    check(s.redoPlateEdit() && s.plate.generator && s.plate.mesh != sample, "redo: the cold plate is back");
  }
  {
    // A legacy design (no generator block) opened over a generated plate.
    AppState s;
    s.createColdPlate(ColdPlatePattern::Parallel);
    const std::string legacy = readFile(validationRoot() / "designs" / "plate-e0-sample-200w.design.json");
    check(!legacy.empty() && legacy.find("\"generator\"") == std::string::npos,
          "legacy: the fixture has no generator block");
    check(s.loadDesign(legacy).ok, "legacy: the design loads");
    check(!s.plate.generator && !s.plate.generatorNotice, "legacy: generator is absent after the load");
    check(s.serializeDesign().find("\"generator\"") == std::string::npos,
          "legacy: serializeDesign has no \"generator\"");
  }
}

// ---- 2A.4: Detach keeps the mesh, loads and ports and drops the block -----------------------
void detachKeepsPlate() {
  AppState s;
  s.createColdPlate(ColdPlatePattern::Parallel);
  const auto mesh = s.plate.mesh;
  const auto inlet = s.plate.channels.inlet;
  const auto outlet = s.plate.channels.outlet;
  const auto loads = s.plate.load.sources;
  const auto name = s.plate.meshName;
  const uint64_t rev0 = s.plateInputRevision;
  const std::size_t depth0 = s.editHistoryStats().undoDepth;
  s.plate.generatorNotice = "a stale notice";
  s.beginPlateEdit();
  s.detachColdPlateGenerator();
  check(s.hasPendingUserEdit(), "detach: the user mutator marks the open transaction");
  check(s.commitPlateEdit() && s.editHistoryStats().undoDepth == depth0 + 1 &&
            s.undoLabel() == "Detach cold plate",
        "detach: exactly one undo step, labelled Detach cold plate", s.undoLabel());
  check(!s.plate.generator && !s.plate.generatorNotice, "detach: the block and its notice are gone");
  check(s.plate.mesh == mesh && s.plate.meshName == name, "detach: the mesh and its name are kept");
  check(sameRegion(s.plate.channels.inlet, inlet) && sameRegion(s.plate.channels.outlet, outlet),
        "detach: the ports (the derived bands) are kept");
  check(s.plate.load.sources.size() == loads.size() && s.plate.load.sources[0].x == loads[0].x &&
            s.plate.load.sources[0].y == loads[0].y && s.plate.load.sources[0].power == loads[0].power,
        "detach: the loads are kept");
  check(s.plateInputRevision == rev0 + 1, "detach: one revision bump (an authored plate write)");
  const std::string saved = s.serializeDesign();
  check(saved.find("\"generator\"") == std::string::npos && saved.find("\"geometry\"") != std::string::npos,
        "detach: the save has no generator block and still embeds the plate");
  check(s.undoPlateEdit() && s.plate.generator && s.plate.generator->spec && s.plate.mesh == mesh,
        "detach: undo brings the block back on the same mesh");
  check(s.redoPlateEdit() && !s.plate.generator && s.plate.mesh == mesh, "detach: redo drops it again");
  // No block: nothing to detach, nothing marked.
  s.beginPlateEdit();
  s.detachColdPlateGenerator();
  check(!s.hasPendingUserEdit() && !s.commitPlateEdit(), "detach: without a block it does nothing");
}

// ---- 2A.4: Regenerate rebuilds the plate from the block --------------------------------------
void regenerateRebuilds() {
  const ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
  AppState author;
  author.createColdPlate(ColdPlatePattern::Parallel);
  const nlohmann::ordered_json document = nlohmann::ordered_json::parse(author.serializeDesign());
  {
    // Embedded geometry with a 3 mm cover, parameters with a 4 mm cover: the embedded plate wins
    // on open and Regenerate rebuilds it from the parameters.
    nlohmann::ordered_json edited = document;
    edited["plate"]["generator"]["coverThickness"] = 0.004;
    ColdPlateSpec thick = spec;
    thick.coverThickness = 0.004;
    AppState s;
    check(s.loadDesign(edited.dump()).ok && s.plate.generator && s.plate.generator->spec == thick &&
              s.plate.generatorNotice,
          "regenerate: the mismatched design opens on its embedded plate with a notice");
    const auto embedded = s.plate.mesh;
    const auto status0 = s.coldPlateGeneratorStatus();
    check(status0.readable && !status0.matchesParameters && !status0.voidRefusal,
          "regenerate: the status reports the mismatch");
    const HeatSourceRect* die0 = findLoad(s, "die");
    check(die0 != nullptr, "regenerate: the die is loaded");
    const HeatSourceRect dieBefore = die0 ? *die0 : HeatSourceRect{};
    const uint64_t rev0 = s.plateInputRevision;
    const std::size_t depth0 = s.editHistoryStats().undoDepth;
    s.beginPlateEdit();
    const auto error = s.regenerateColdPlate();
    check(!error && s.hasPendingUserEdit(), "regenerate: the parameters generate and the mutator marks");
    check(s.commitPlateEdit() && s.editHistoryStats().undoDepth == depth0 + 1 &&
              s.undoLabel() == "Regenerate cold plate",
          "regenerate: exactly one undo step, labelled Regenerate cold plate", s.undoLabel());
    const auto generated = cryo::plate::generateColdPlate(thick);
    check(s.plate.mesh && s.plate.mesh != embedded && s.plate.mesh->positions == generated.mesh.positions,
          "regenerate: the mesh is the one the parameters build");
    check(sameBox(s.plate.channels.inlet, generated.inlet) && sameBox(s.plate.channels.outlet, generated.outlet),
          "regenerate: the ports are the derived bands");
    check(s.plateInputRevision == rev0 + 1, "regenerate: one revision bump");
    check(s.plate.generator && s.plate.generator->spec == thick, "regenerate: the block is unchanged");
    check(!s.plate.generatorNotice, "regenerate: the mismatch notice is gone");
    check(s.plate.meshName == std::optional<std::string>("Cold plate"), "regenerate: the name is kept");
    const HeatSourceRect* die1 = findLoad(s, "die");
    check(die1 && die1->x == dieBefore.x && die1->y == dieBefore.y,
          "regenerate: same footprint, so the die does not move");
    const auto status1 = s.coldPlateGeneratorStatus();
    check(status1.readable && status1.matchesParameters, "regenerate: the plate now matches its parameters");
    check(s.undoPlateEdit() && s.plate.mesh == embedded && s.plate.generator->spec == thick &&
              !s.coldPlateGeneratorStatus().matchesParameters,
          "regenerate: undo restores the embedded plate");
  }
  {
    // A different footprint: the loads keep their offset from the centre of the plate they were
    // placed on (the embedded 80 x 60 mm plate), not from the old parameters.
    nlohmann::ordered_json edited = document;
    edited["plate"]["generator"]["lengthX"] = 0.1;
    AppState s;
    check(s.loadDesign(edited.dump()).ok, "regenerate footprint: the design loads");
    const HeatSourceRect* die0 = findLoad(s, "die");
    const HeatSourceRect dieBefore = die0 ? *die0 : HeatSourceRect{};
    // Centres measured on the float meshes themselves (the carry's own frame).
    const auto oldBounds = *s.plate.meshBounds;
    const double offset0 = dieBefore.x + dieBefore.w / 2 - (oldBounds[1][0] - oldBounds[0][0]) / 2;
    check(!s.regenerateColdPlate(), "regenerate footprint: the parameters generate");
    const auto newBounds = *s.plate.meshBounds;
    const HeatSourceRect* die1 = findLoad(s, "die");
    const double offset1 =
        die1 ? die1->x + die1->w / 2 - (newBounds[1][0] - newBounds[0][0]) / 2 : 1.0;
    check(die1 && std::abs(offset1 - offset0) <= 1e-15 && die1->y == dieBefore.y &&
              std::abs(die1->x - (dieBefore.x + 0.01)) <= 1e-8,
          "regenerate footprint: the die keeps its offset from the plate centre (moves 10 mm)",
          die1 ? str(offset0) + " -> " + str(offset1) : "none");
  }
  {
    // The sample a design names (ruling 35): Regenerate replaces it and names the plate.
    nlohmann::ordered_json edited = document;
    edited["plate"].erase("geometry");
    edited["plate"]["meshName"] = cryo::plate::kSampleMeshName;
    AppState s;
    check(s.loadDesign(edited.dump()).ok && s.plate.mesh &&
              s.plate.mesh->positions == cryo::plate::generateSamplePlate().positions &&
              !s.coldPlateGeneratorStatus().matchesParameters,
          "regenerate sample: the sample is the plate and differs from the parameters");
    check(!s.regenerateColdPlate() && s.plate.mesh &&
              s.plate.mesh->positions == cryo::plate::generateColdPlate(spec).mesh.positions &&
              s.plate.meshName == std::optional<std::string>("Cold plate") && s.plate.generator,
          "regenerate sample: the generated plate replaces the sample and the block stays");
  }
  {
    // Parameters that cannot be generated: an error, and nothing changes or marks.
    nlohmann::ordered_json edited = document;
    edited["plate"]["generator"]["finThickness"] = 0;
    AppState s;
    check(s.loadDesign(edited.dump()).ok && s.plate.mesh, "regenerate invalid: the design loads its embedded plate");
    const auto mesh = s.plate.mesh;
    const uint64_t rev0 = s.plateInputRevision;
    s.beginPlateEdit();
    const auto error = s.regenerateColdPlate();
    check(error && error->kind == cryo::plate::ColdPlateSpecErrorKind::WallTooThin &&
              !s.hasPendingUserEdit() && !s.commitPlateEdit(),
          "regenerate invalid: the named error, no mark, no step");
    check(s.plate.mesh == mesh && s.plateInputRevision == rev0, "regenerate invalid: the plate is unchanged");
  }
  {
    AppState s;
    s.beginPlateEdit();
    check(!s.regenerateColdPlate() && !s.hasPendingUserEdit() && !s.commitPlateEdit(),
          "regenerate: without a block it does nothing");
  }
}

// ---- 2A.4 (ruling 35, third item): the void invariant follows the state, and Run agrees -------
void voidInvariantFollowsState() {
  AppState s;
  s.engineReady({});
  s.createColdPlate(ColdPlatePattern::Parallel);
  s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
  s.plate.voxelSize = 0.0005;
  s.markPlateInputChanged();
  check(!s.coldPlateGeneratorStatus().voidRefusal, "invariant: 8 bores at 0.5 mm hold");
  // A cell-size change alone (no apply): the status refuses and so does Run.
  s.beginPlateEdit();
  s.plate.voxelSize = 0.0025;
  s.markPlateInputChanged();
  s.commitPlateEdit();
  const auto coarse = s.coldPlateGeneratorStatus();
  check(coarse.matchesParameters && coarse.voidRefusal &&
            coarse.voidRefusal->find("8 enclosed channels") != std::string::npos,
        "invariant: a cell-size change to 2.5 mm is refused without an edit of the plate");
  check(!s.beginRunPlate(), "invariant: Run refuses the coarse plate");
  check(s.plate.result && !s.plate.result->ok && s.plate.result->error == coarse.voidRefusal &&
            !s.plate.running,
        "invariant: Run publishes the refusal and starts nothing");
  // Undo the cell size: the invariant holds again and Run starts.
  check(s.undoPlateEdit() && s.plate.voxelSize == 0.0005 && !s.coldPlateGeneratorStatus().voidRefusal,
        "invariant: undo of the cell size clears the refusal");
  {
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running, "invariant: Run starts on the restored cell size");
    if (run) s.cancelRunPlate(run->token);
  }
  // Redo: plate.result is reset by the restore, but the status (and Run) still refuse.
  check(s.redoPlateEdit() && s.plate.voxelSize == 0.0025, "invariant: redo restores 2.5 mm");
  check(s.coldPlateGeneratorStatus().voidRefusal.has_value() && !s.beginRunPlate(),
        "invariant: after redo the status and Run both refuse");
  // E19 no-cap (S5): a budget the grid cannot fit is refused at Run before the cavity check, so
  // the coarse plate shows the memory text, not the void text, and no claim is taken.
  s.hostMemoryBudget = 1;
  check(!s.beginRunPlate() && !s.plate.running, "E19: budget 1: Run refuses the coarse plate");
  check(s.plate.result && !s.plate.result->ok &&
            s.plate.result->error == std::optional<std::string>("Not enough memory for this run") &&
            s.plate.result->warnings.size() == 1 &&
            s.plate.result->warnings[0].code == "HOST_MEMORY_EXCEEDED" &&
            s.plate.result->error != coarse.voidRefusal,
        "E19: budget 1: Run shows the memory text, not the void text");
  // The order: Run's memory check comes before the cavity check voxelizes. Explicit keys at the
  // structural ceiling let voxelize build a grid of about 1.5e9 cells; under an address-space
  // limit of the current size + 1 GiB, a cavity check run first would throw std::bad_alloc
  // instead of refusing. Linux only (elsewhere the limit is not set and this is skipped).
  {
    AppState big;
    big.engineReady({});
    big.createColdPlate(ColdPlatePattern::Parallel);
    big.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    big.plate.maxTotalCells = cryo::plate::MAX_STRUCTURAL_CELLS;
    big.plate.maxSolidCells = cryo::plate::MAX_STRUCTURAL_CELLS;
    const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(*big.plate.mesh);
    const double volume = (bb.max[0] - bb.min[0]) * (bb.max[1] - bb.min[1]) * (bb.max[2] - bb.min[2]);
    big.plate.voxelSize = std::cbrt(volume / 1.5e9);
    big.markPlateInputChanged();
    big.hostMemoryBudget = 1;
    bool threw = false;
    bool refused = false;
    if (cryo::testing::runUnderAddressSpaceLimit(1ull << 30, [&] { refused = !big.beginRunPlate(); },
                                                 &threw)) {
      check(!threw && refused && big.plate.result &&
                big.plate.result->error ==
                    std::optional<std::string>("Not enough memory for this run"),
            "E19: Run refuses for memory before the cavity check voxelizes a 1.5e9-cell grid");
    }
    // E19 no-cap (S6): the card's check of the same plate does not voxelize it (default bound).
    std::optional<std::string> deferredText;
    if (cryo::testing::runUnderAddressSpaceLimit(
            1ull << 30, [&] { deferredText = big.coldPlateGeneratorStatus().voidCheckDeferred; },
            &threw)) {
      check(!threw && deferredText.has_value(),
            "E19: the card's check of a 1.5e9-cell grid is deferred without voxelizing");
    }
  }
  // A budget stage A passes but the voxelized grid's estimate does not: at Run the cavity check
  // holds (the solve gives the memory refusal), while the card's check still classifies.
  {
    const cryo::plate::VoxelizeOutcome vox =
        cryo::plate::voxelize(*s.plate.mesh, s.plate.voxelSize, std::nullopt, std::nullopt);
    const auto total = static_cast<std::uint64_t>(vox.grid.nx) *
                       static_cast<std::uint64_t>(vox.grid.ny) *
                       static_cast<std::uint64_t>(vox.grid.nz);
    s.hostMemoryBudget = cryo::conduction::memory::uniformHostBytes(
                             total, static_cast<std::uint64_t>(vox.solidCount)) - 1;
    check(s.coldPlateGeneratorStatus().voidRefusal.has_value(),
          "E19: the card's check still refuses the coarse plate under the budget");
    check(!s.coldPlateGeneratorStatus(true).voidRefusal,
          "E19: at Run, a grid over the budget holds the cavity check");
    s.hostMemoryBudget = *s.hostMemoryBudget + 1;
    check(s.coldPlateGeneratorStatus(true).voidRefusal.has_value(),
          "E19: at Run, a grid whose estimate equals the budget is classified (refused for voids)");
    s.hostMemoryBudget = *s.hostMemoryBudget - 1;
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running && run->input.hostMemoryBudgetBytes == s.hostMemoryBudget,
          "E19: Run is submitted with the budget, for the solve to refuse");
    if (run) s.cancelRunPlate(run->token);
  }
  s.hostMemoryBudget.reset();
  // E19 no-cap (S6): before Run the cavity check is bounded at kInteractiveGridCells. Lowered to
  // 1,000, the card's check of the coarse plate defers to Run (no refusal, the deferral text);
  // Run still voxelizes it and refuses it with the void text.
  s.kInteractiveGridCells = 1000;
  {
    const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(*s.plate.mesh);
    const cryo::plate::VoxelGridEstimate e = cryo::plate::voxelGridEstimate(
        {bb.max[0] - bb.min[0], bb.max[1] - bb.min[1], bb.max[2] - bb.min[2]}, s.plate.voxelSize);
    const auto deferred = s.coldPlateGeneratorStatus();
    check(e.total > 1000 && deferred.matchesParameters && !deferred.voidRefusal &&
              deferred.voidCheckDeferred ==
                  std::optional<std::string>("Cavity check runs when the run starts: about " +
                                             std::to_string(e.total) +
                                             " grid cells at this voxel size."),
          "E19: above the interactive bound the card's check is deferred, with its text");
    check(!s.coldPlateGeneratorStatus(true).voidCheckDeferred,
          "E19: Run's check is never deferred");
    // At the bound itself the card's check still voxelizes and classifies.
    s.kInteractiveGridCells = e.total;
    const auto atBound = s.coldPlateGeneratorStatus();
    check(!atBound.voidCheckDeferred && atBound.voidRefusal == coarse.voidRefusal,
          "E19: a grid exactly at the interactive bound is classified, not deferred");
    s.kInteractiveGridCells = 1000;
    // A grid the design's own keys refuse is not deferred: no cavity check will run (voxelize
    // refuses it for the key before it allocates), so the card says nothing about one.
    s.plate.maxTotalCells = e.total - 1;
    const auto overKey = s.coldPlateGeneratorStatus();
    check(!overKey.voidCheckDeferred && !overKey.voidRefusal,
          "E19: a total key below the grid: no deferral text and no void refusal");
    s.plate.maxTotalCells = cryo::plate::MAX_STRUCTURAL_CELLS + 1;
    const auto unsupported = s.coldPlateGeneratorStatus();
    check(!unsupported.voidCheckDeferred && !unsupported.voidRefusal,
          "E19: a total key past the ceiling: no deferral text and no void refusal");
    s.plate.maxTotalCells.reset();
    s.plate.maxSolidCells = cryo::plate::MAX_STRUCTURAL_CELLS + 1;
    const auto unsupportedSolid = s.coldPlateGeneratorStatus();
    check(!unsupportedSolid.voidCheckDeferred && !unsupportedSolid.voidRefusal,
          "E19: a solid key past the ceiling: no deferral text and no void refusal");
    s.plate.maxSolidCells.reset();
    check(!s.beginRunPlate() && !s.plate.running && s.plate.result &&
              s.plate.result->error == coarse.voidRefusal,
          "E19: Run on the failing plate still gives the void refusal");
  }
  s.kInteractiveGridCells = AppState{}.kInteractiveGridCells;
  check(s.kInteractiveGridCells == 10'000'000, "E19: the interactive bound is 10,000,000 cells");
  // A plate that does not match its parameters is not held to their count.
  s.plate.voxelSize = 0.0005;
  s.markPlateInputChanged();
  s.setPlateMesh(std::make_shared<const TriangleMesh>(testBox(0, 0, 0, .05, .04, .01)), std::string("box"));
  check(!s.coldPlateGeneratorStatus().readable && !s.coldPlateGeneratorStatus().voidRefusal,
        "invariant: no block, no status");
}

bool hasWarningCode(const cryo::plate::VoxelizeOutcome& vox, const std::string& code) {
  for (const cryo::SimWarning& w : vox.warnings)
    if (w.code == code) return true;
  return false;
}

// ---- E19 cap amendment: the void check voxelizes with the design's own cell caps -------------
// Raised cap, grid under it: Run starts with no void refusal (the cap branch's 5,000,000
// solid-cell default refused this grid, and the check then held). This half cannot tell a
// classified plate from a cap refusal passed on, so the halves after it guard that the caps reach
// the check. They use the 2.5 mm plate, which with no cap key is refused for its cavities, so a
// missing void message there is the cap's doing:
//   a cap far above the grid (E19 no-cap): the check still classifies and gives the void message,
//   so a check skipped whenever a cap is set fails here;
//   lowered solid cap (TOO_MANY_SOLID_CELLS), the solve refuses with its own message;
//   lowered total cap only, at the grid's solid count (GRID_TOO_LARGE): a check that dropped the
//   total cap, or swapped the two caps, would voxelize the grid and give the void message;
//   a total cap over the structural limit (GRID_CAP_UNSUPPORTED).
// The voxelizer refuses the last one before it rasterizes. E19 no-cap: the half with no cap set
// and a grid over the old default total cap is gone with the default; a grid with no key is now
// covered by the memory and deferral halves in voidInvariantFollowsState.
void voidCheckTakesTheCaps() {
  {
    AppState s;
    s.engineReady({});
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    s.plate.voxelSize = 0.00018;
    s.plate.maxSolidCells = 8'000'000;
    s.markPlateInputChanged();
    const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(
        *s.plate.mesh, s.plate.voxelSize, s.plate.maxTotalCells, s.plate.maxSolidCells);
    const std::int64_t total = static_cast<std::int64_t>(vox.grid.nx) *
                               static_cast<std::int64_t>(vox.grid.ny) *
                               static_cast<std::int64_t>(vox.grid.nz);
    // E19 no-cap: 5,000,000 is the solid default of the cap branch, removed since; the grid stays
    // at or under the interactive bound, so the card's check below voxelizes it.
    check(vox.ok && vox.solidCount > 5'000'000 &&
              vox.solidCount <= 8'000'000 && total <= s.kInteractiveGridCells,
          "raised cap: at 0.18 mm the plate is over 5,000,000 solid cells and under the raised cap",
          std::to_string(vox.solidCount) + " solid of " + std::to_string(total));
    const auto status = s.coldPlateGeneratorStatus();
    check(status.matchesParameters && !status.voidRefusal,
          "raised cap: no void refusal under the design's cap",
          status.voidRefusal.value_or(""));
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running && !s.plate.result,
          "raised cap: Run starts with no refusal");
    if (run) {
      check(run->input.maxSolidCells == std::optional<std::int64_t>(8'000'000),
            "raised cap: the run carries the design's solid cap");
      s.cancelRunPlate(run->token);
    }
  }
  // E19 no-cap: a cap of 1,000,000,000 cells, far above the 2.5 mm grid, on the solid key, the
  // total key and both: the check still classifies the plate, and the card and Run give the void
  // message.
  for (const char* keys : {"solid", "total", "both"}) {
    const std::string which(keys);
    AppState s;
    s.engineReady({});
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    s.plate.voxelSize = 0.0025;
    if (which != "total") s.plate.maxSolidCells = 1'000'000'000;
    if (which != "solid") s.plate.maxTotalCells = 1'000'000'000;
    s.markPlateInputChanged();
    const auto status = s.coldPlateGeneratorStatus();
    check(status.matchesParameters && status.voidRefusal &&
              status.voidRefusal->find("8 enclosed channels") != std::string::npos,
          "cap far above the grid (" + which + "): the card still gives the void message",
          status.voidRefusal.value_or("(none)"));
    check(!s.beginRunPlate() && !s.plate.running && s.plate.result && !s.plate.result->ok &&
              s.plate.result->error == status.voidRefusal,
          "cap far above the grid (" + which + "): Run refuses with the void message");
  }
  {
    AppState s;
    s.engineReady({});
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    s.plate.voxelSize = 0.0025;
    s.markPlateInputChanged();
    const auto atDefault = s.coldPlateGeneratorStatus();
    check(atDefault.voidRefusal &&
              atDefault.voidRefusal->find("8 enclosed channels") != std::string::npos,
          "lowered cap: with no cap key the 2.5 mm plate is refused for its cavities");
    s.plate.maxSolidCells = 1'000;
    s.markPlateInputChanged();
    const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(
        *s.plate.mesh, s.plate.voxelSize, s.plate.maxTotalCells, s.plate.maxSolidCells);
    check(!vox.ok && vox.error == "Too many solid voxels",
          "lowered cap: the 2.5 mm grid is over a 1,000 solid-cell cap", vox.error);
    const auto status = s.coldPlateGeneratorStatus();
    check(status.matchesParameters && !status.voidRefusal,
          "lowered cap: the void check passes the cap refusal on (no void message)",
          status.voidRefusal.value_or(""));
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running, "lowered cap: Run starts");
    if (run) {
      check(run->input.maxSolidCells == std::optional<std::int64_t>(1'000),
            "lowered cap: the run carries the design's solid cap");
      const PlateSimResult solved = cryo::plate::simulatePlate(run->input, std::nullopt);
      check(!solved.ok && solved.error == std::optional<std::string>("Too many solid voxels"),
            "lowered cap: the solve refuses with its own message", solved.error.value_or(""));
      check(s.finishRunPlate(run->token, std::make_shared<const PlateSimResult>(solved)) &&
                s.plate.result && !s.plate.result->ok &&
                s.plate.result->error == std::optional<std::string>("Too many solid voxels"),
            "lowered cap: the published refusal is the solve's, not a void message");
    }
  }
  {
    AppState s;
    s.engineReady({});
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    s.plate.voxelSize = 0.0025;
    s.markPlateInputChanged();
    const cryo::plate::VoxelizeOutcome atDefault =
        cryo::plate::voxelize(*s.plate.mesh, s.plate.voxelSize, std::nullopt, std::nullopt);
    std::int64_t total = 0;
    if (atDefault.ok)
      total = static_cast<std::int64_t>(atDefault.grid.nx) *
              static_cast<std::int64_t>(atDefault.grid.ny) *
              static_cast<std::int64_t>(atDefault.grid.nz);
    check(atDefault.ok && atDefault.solidCount > 0 && atDefault.solidCount < total,
          "lowered total cap: the 2.5 mm grid has fewer solid cells than cells",
          std::to_string(atDefault.solidCount) + " solid of " + std::to_string(total));
    s.plate.maxTotalCells = atDefault.solidCount;
    s.markPlateInputChanged();
    const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(
        *s.plate.mesh, s.plate.voxelSize, s.plate.maxTotalCells, s.plate.maxSolidCells);
    check(!vox.ok && vox.error == "Voxel grid too large" && hasWarningCode(vox, "GRID_TOO_LARGE"),
          "lowered total cap: the grid is over a total cap equal to its solid count", vox.error);
    const auto status = s.coldPlateGeneratorStatus();
    check(status.matchesParameters && !status.voidRefusal,
          "lowered total cap: the void check passes the cap refusal on (no void message)",
          status.voidRefusal.value_or(""));
    const auto run = s.beginRunPlate();
    check(run.has_value() && s.plate.running, "lowered total cap: Run starts");
    if (run) {
      check(run->input.maxTotalCells == std::optional<std::int64_t>(atDefault.solidCount) &&
                !run->input.maxSolidCells,
            "lowered total cap: the run carries the design's total cap and no solid cap");
      const PlateSimResult solved = cryo::plate::simulatePlate(run->input, std::nullopt);
      check(!solved.ok && solved.error == std::optional<std::string>("Voxel grid too large"),
            "lowered total cap: the solve refuses with its own message", solved.error.value_or(""));
      s.cancelRunPlate(run->token);
    }
  }
  {
    AppState s;
    s.engineReady({});
    s.createColdPlate(ColdPlatePattern::Parallel);
    s.plate.discretization = DiscretizationSpec{1, DiscretizationMode::Uniform, std::nullopt};
    s.plate.voxelSize = 0.0025;
    s.plate.maxTotalCells = cryo::plate::MAX_STRUCTURAL_CELLS + 1;
    s.markPlateInputChanged();
    const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(
        *s.plate.mesh, s.plate.voxelSize, s.plate.maxTotalCells, s.plate.maxSolidCells);
    check(!vox.ok && hasWarningCode(vox, "GRID_CAP_UNSUPPORTED"),
          "structural cap: a total cap over the structural limit is refused", vox.error);
    const auto status = s.coldPlateGeneratorStatus();
    check(status.matchesParameters && !status.voidRefusal,
          "structural cap: the void check passes the cap refusal on (no void message)",
          status.voidRefusal.value_or(""));
  }
}

// ---- 2A.7 (F1-apply-carry-from-params): apply measures the carry from the mesh in place -------
// The die offset from the centre of the plate the user sees, measured on the float mesh.
std::array<double, 2> offsetOnMesh(const AppState& s, const HeatSourceRect& r) {
  const auto& b = *s.plate.meshBounds;
  return {r.x + r.w / 2 - (b[1][0] - b[0][0]) / 2, r.y + r.d / 2 - (b[1][1] - b[0][1]) / 2};
}

void applyMeasuresFromTheMesh() {
  const ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
  AppState author;
  author.createColdPlate(ColdPlatePattern::Parallel);
  const nlohmann::ordered_json document = nlohmann::ordered_json::parse(author.serializeDesign());
  ColdPlateSpec sixLong = spec;  // the user edits channelCount in the card; lengthX stays 100 mm
  sixLong.lengthX = 0.1;
  sixLong.channelCount = 6;
  {
    // Embedded 80 x 60 mm plate, parameters lengthX 100 mm: the plate does not match its block
    // and the card stays editable. The design's 30 x 30 mm die is centred at (30, 30) mm, 10 mm
    // left of the centre of the plate it was placed on.
    nlohmann::ordered_json edited = document;
    edited["plate"]["generator"]["lengthX"] = 0.1;
    AppState s;
    check(s.loadDesign(edited.dump()).ok && !s.coldPlateGeneratorStatus().matchesParameters,
          "apply mismatched: the design opens on its embedded 80 mm plate");
    const HeatSourceRect* die0 = findLoad(s, "die");
    check(die0 != nullptr, "apply mismatched: the die is loaded");
    if (!die0) return;
    const std::array<double, 2> before = offsetOnMesh(s, *die0);
    check(std::abs(before[0] + 0.01) < 1e-8 && std::abs(before[1]) < 1e-8,
          "apply mismatched: the die sits 10 mm left of the plate centre", str(before[0]));
    check(!s.applyColdPlateGenerator(sixLong), "apply mismatched: channelCount 6 applies");
    const HeatSourceRect* die1 = findLoad(s, "die");
    const std::array<double, 2> after = die1 ? offsetOnMesh(s, *die1) : std::array<double, 2>{1, 1};
    check(die1 && std::abs(after[0] - before[0]) <= 1e-15 && std::abs(after[1] - before[1]) <= 1e-15,
          "apply mismatched: the die keeps its offset from the centre of the plate the user saw "
          "(before 2A.7 it moved to -20 mm)",
          str(before[0]) + " -> " + str(after[0]));
    // Regenerate on the same state agrees: one rule for both.
    AppState r;
    r.loadDesign(edited.dump());
    check(!r.regenerateColdPlate(), "apply mismatched: Regenerate on the same state applies");
    const HeatSourceRect* die2 = findLoad(r, "die");
    check(die1 && die2 && std::abs(die2->x - die1->x) <= 1e-15 && die2->y == die1->y,
          "apply mismatched: apply and Regenerate carry the die to the same place");
  }
  {
    // The sample a design names (60 x 60 mm), parameters 80 x 60 mm: the die centred on the
    // sample stays centred on the generated plate.
    nlohmann::ordered_json edited = document;
    edited["plate"].erase("geometry");
    edited["plate"]["meshName"] = cryo::plate::kSampleMeshName;
    AppState s;
    check(s.loadDesign(edited.dump()).ok && s.plate.mesh &&
              s.plate.mesh->positions == cryo::plate::generateSamplePlate().positions,
          "apply sample: the sample is the plate");
    const HeatSourceRect* die0 = findLoad(s, "die");
    if (!die0) return;
    const std::array<double, 2> before = offsetOnMesh(s, *die0);
    ColdPlateSpec six = spec;
    six.channelCount = 6;
    check(!s.applyColdPlateGenerator(six), "apply sample: channelCount 6 applies");
    const HeatSourceRect* die1 = findLoad(s, "die");
    const std::array<double, 2> after = die1 ? offsetOnMesh(s, *die1) : std::array<double, 2>{1, 1};
    check(die1 && std::abs(after[0] - before[0]) <= 1e-15 && std::abs(after[1] - before[1]) <= 1e-15,
          "apply sample: the die keeps its offset from the sample's centre (before 2A.7 it moved "
          "10 mm)",
          str(before[0]) + " -> " + str(after[0]));
  }
}

// ---- 2A.7 (F1-apply-keeps-sentinel-name): apply follows Regenerate's name rule ---------------
void applyNamesThePlate() {
  const ColdPlateSpec spec = cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel);
  AppState author;
  author.createColdPlate(ColdPlatePattern::Parallel);
  nlohmann::ordered_json edited = nlohmann::ordered_json::parse(author.serializeDesign());
  edited["plate"].erase("geometry");
  edited["plate"]["meshName"] = cryo::plate::kSampleMeshName;
  AppState s;
  check(s.loadDesign(edited.dump()).ok && s.plate.meshName ==
                                              std::optional<std::string>(cryo::plate::kSampleMeshName),
        "apply name: the design names the sample");
  ColdPlateSpec six = spec;
  six.channelCount = 6;
  check(!s.applyColdPlateGenerator(six), "apply name: channelCount 6 applies");
  check(s.plate.meshName == std::optional<std::string>("Cold plate"),
        "apply name: the generated plate is named Cold plate, not the sample",
        s.plate.meshName ? *s.plate.meshName : "(none)");
  // A save that drops the embedded geometry (the web save) reopens on the generated plate.
  nlohmann::ordered_json saved = nlohmann::ordered_json::parse(s.serializeDesign());
  saved["plate"].erase("geometry");
  AppState reopened;
  const auto generated = cryo::plate::generateColdPlate(six);
  check(reopened.loadDesign(saved.dump()).ok && reopened.plate.mesh &&
            reopened.plate.mesh->positions == generated.mesh.positions,
        "apply name: a save without geometry reopens as the generated plate, not the sample");
  DesignFile file;
  const bool opened = file.open(saved.dump()).ok;
  const auto lowered = opened ? cryo::plate::lowerDesign(file) : cryo::plate::DesignLowerResult{};
  check(lowered.ok && lowered.input.mesh.positions == generated.mesh.positions,
        "apply name: lowering the same file solves the generated plate", lowered.error);
  // An imported file's name is not kept either.
  AppState imported;
  imported.createColdPlate(ColdPlatePattern::Parallel);
  imported.plate.meshName = std::string("bracket.stl");  // what a user-named plate looks like
  check(!imported.applyColdPlateGenerator(six) &&
            imported.plate.meshName == std::optional<std::string>("bracket.stl"),
        "apply name: a name the generated plate already carries is kept");
  AppState stl;
  stl.importPlateMesh(std::make_shared<const TriangleMesh>(testBox(0, 0, 0, .08, .06, .01)),
                      "imported.stl");
  stl.plate.generator = ColdPlateGeneratorBlock{spec, {}};
  check(!stl.applyColdPlateGenerator(six) && stl.plate.meshName == std::optional<std::string>("Cold plate"),
        "apply name: an import's file name does not name the generated plate",
        stl.plate.meshName ? *stl.plate.meshName : "(none)");
}

// ---- 2A.7 (F1-gen-ports-stored): a generated plate's ports are derived on open ----------------
void portsDerivedOnOpen() {
  AppState author;
  author.createColdPlate(ColdPlatePattern::Parallel);
  const std::string unedited = author.serializeDesign();
  const auto generated =
      cryo::plate::generateColdPlate(cryo::plate::defaultColdPlateSpec(ColdPlatePattern::Parallel));
  const PortBox moved{{0.073, 0.006, 0.003}, {0.0751, 0.012, 0.007}};
  const auto lowerPorts = [](const std::string& text) -> std::optional<std::pair<PortRegion, PortRegion>> {
    DesignFile file;
    if (!file.open(text).ok) return std::nullopt;
    const auto lowered = cryo::plate::lowerDesign(file);
    if (!lowered.ok || !lowered.input.channels) return std::nullopt;
    return std::make_pair(lowered.input.channels->inlet, lowered.input.channels->outlet);
  };
  {
    // The unedited save opens on its own ports with no notice, and saves the same bytes.
    AppState s;
    check(s.loadDesign(unedited).ok && !s.plate.generatorNotice &&
              sameBox(s.plate.channels.outlet, generated.outlet) && s.serializeDesign() == unedited,
          "ports on open: an unedited design opens unchanged, no notice, the same bytes");
  }
  // A file whose outlet was moved by hand (the reviewer's case), with and without its geometry.
  AppState editor;
  check(editor.loadDesign(unedited).ok, "ports on open: the design loads for the edit");
  editor.plate.channels.outlet = PortRegion{moved};
  nlohmann::ordered_json withMoved = nlohmann::ordered_json::parse(editor.serializeDesign());
  check(withMoved["plate"].contains("geometry"), "ports on open: the edited file embeds its plate");
  nlohmann::ordered_json bare = withMoved;
  bare["plate"].erase("geometry");
  for (const auto* variant : {&withMoved, &bare}) {
    const std::string label = variant == &bare ? "regenerated" : "embedded";
    AppState s;
    check(s.loadDesign(variant->dump()).ok, "ports on open (" + label + "): the design loads");
    check(sameBox(s.plate.channels.inlet, generated.inlet) &&
              sameBox(s.plate.channels.outlet, generated.outlet),
          "ports on open (" + label + "): the derived bands are the ports, not the stored outlet");
    check(s.plate.generatorNotice &&
              s.plate.generatorNotice->find("derived ports are used") != std::string::npos,
          "ports on open (" + label + "): a notice says the stored ports were replaced",
          s.plate.generatorNotice ? *s.plate.generatorNotice : "(none)");
    const auto status = s.coldPlateGeneratorStatus();
    check(status.readable && status.matchesParameters,
          "ports on open (" + label + "): the plate matches its parameters");
    const auto lowered = lowerPorts(variant->dump());
    check(lowered && std::holds_alternative<PortBox>(lowered->second) &&
              sameBox(lowered->second, generated.outlet) && sameBox(lowered->first, generated.inlet),
          "ports on open (" + label + "): lowering solves the same derived ports (app and CLI agree)");
    const auto input = s.plateInput();
    check(input && input->channels && sameBox(input->channels->outlet, generated.outlet),
          "ports on open (" + label + "): the app's solve input carries the derived outlet");
  }
  {
    // An embedded plate that differs from its parameters keeps its stored ports (Regenerate
    // derives them), and its notice is the mismatch notice.
    nlohmann::ordered_json mismatch = withMoved;
    mismatch["plate"]["generator"]["lengthX"] = 0.1;
    AppState s;
    check(s.loadDesign(mismatch.dump()).ok && sameBox(s.plate.channels.outlet, moved) &&
              s.plate.generatorNotice &&
              s.plate.generatorNotice->find("differs from its cold plate parameters") != std::string::npos,
          "ports on open: a mismatched embedded plate keeps its stored ports");
    const auto lowered = lowerPorts(mismatch.dump());
    check(lowered && sameBox(lowered->second, moved),
          "ports on open: lowering the mismatched plate keeps the stored ports too");
  }
  {
    // [F] amendment C1: a file that stores no ports follows spec 2A to the letter (ports are
    // derived, never stored), so nothing was overridden: the ports are derived with no notice.
    // Both forms: a channels section without inlet and outlet, and no channels key at all (the
    // session's own channels are then not the file's, and a moved session outlet raises nothing).
    nlohmann::ordered_json noPorts = nlohmann::ordered_json::parse(unedited);
    noPorts["plate"]["channels"].erase("inlet");
    noPorts["plate"]["channels"].erase("outlet");
    nlohmann::ordered_json noChannels = nlohmann::ordered_json::parse(unedited);
    noChannels["plate"].erase("channels");
    for (const auto* variant : {&noPorts, &noChannels}) {
      const std::string label = variant == &noPorts ? "no inlet or outlet key" : "no channels key";
      AppState s;
      s.createColdPlate(ColdPlatePattern::Parallel);
      s.plate.channels.outlet = PortRegion{moved};  // a session outlet the file does not state
      check(s.loadDesign(variant->dump()).ok, "ports on open (" + label + "): the design loads");
      check(sameBox(s.plate.channels.inlet, generated.inlet) &&
                sameBox(s.plate.channels.outlet, generated.outlet),
            "ports on open (" + label + "): the ports are the derived bands");
      check(!s.plate.generatorNotice, "ports on open (" + label + "): no notice is raised",
            s.plate.generatorNotice ? *s.plate.generatorNotice : "(none)");
      // Lowering a file with no channels key solves no channels at all (the app keeps the
      // session's channel settings there), so only the first form is compared with lowering.
      if (variant != &noPorts) continue;
      const auto lowered = lowerPorts(variant->dump());
      check(lowered && sameBox(lowered->first, generated.inlet) &&
                sameBox(lowered->second, generated.outlet),
            "ports on open (" + label + "): lowering derives the same ports");
    }
  }
}

// ---- E19 no-cap: the preset-load caller of the void check ------------------------------------
// loadPlateDesignPreset (LegacyUniform keeps the state's voxel size and cell caps) refuses a preset
// whose cavity does not classify at that voxel size: the ln2-pot (the bath branch, its rim seal)
// at 3 mm and the waterblock (the channel branch, its ports) at 4 mm. With a cell cap of 1 on
// either key the voxelizer refuses the grid for its cap, so the check holds and the load publishes
// no refusal (the solve gives the cap message). With the interactive bound lowered under the grid
// the check is deferred to Run and holds too.
bool presetRefused(const AppState& s) {
  return s.plate.result && !s.plate.result->ok &&
         s.plate.result->error.value_or("").find(
             "does not classify exactly one enclosed cavity") != std::string::npos;
}

void presetLoadVoidCheck() {
  const std::pair<const char*, double> cases[] = {{"ln2-pot", 0.003}, {"waterblock", 0.004}};
  for (const auto& [id, dx] : cases) {
    const std::string name(id);
    {
      AppState s;
      s.plate.voxelSize = dx;
      s.loadPlateDesignPreset(id);
      check(presetRefused(s), "preset load: " + name + " at its coarse size is refused");
    }
    {
      AppState s;
      s.plate.voxelSize = dx;
      s.plate.maxSolidCells = 1;
      s.loadPlateDesignPreset(id);
      check(s.plate.maxSolidCells == std::optional<std::int64_t>(1) && !s.plate.result,
            "preset load: " + name + " with a solid-cell cap of 1 holds (no preset refusal)");
    }
    {
      AppState s;
      s.plate.voxelSize = dx;
      s.plate.maxTotalCells = 1;
      s.loadPlateDesignPreset(id);
      check(s.plate.maxTotalCells == std::optional<std::int64_t>(1) && !s.plate.result,
            "preset load: " + name + " with a total-cell cap of 1 holds (no preset refusal)");
    }
    {  // lead ruling 12: what a preset load shows does not depend on this machine's memory
      AppState s;
      s.plate.voxelSize = dx;
      s.hostMemoryBudget = 1;
      s.loadPlateDesignPreset(id);
      check(presetRefused(s),
            "preset load: " + name + " with a host budget of 1 is refused as with no budget");
    }
    {
      AppState s;
      s.plate.voxelSize = dx;
      s.kInteractiveGridCells = 100;
      s.loadPlateDesignPreset(id);
      check(!s.plate.result,
            "preset load: " + name + " above the interactive bound defers the check (holds)");
    }
  }
}

}  // namespace

int main() {
  try {
    editKeepsLoadsPortsModeAndUndo();
    carryByCentre();
    datumCarryGuard();
    creationAndInvariant();
    clearOnReplaceAndLegacy();
    detachKeepsPlate();
    regenerateRebuilds();
    voidInvariantFollowsState();
    voidCheckTakesTheCaps();
    presetLoadVoidCheck();
    applyMeasuresFromTheMesh();
    applyNamesThePlate();
    portsDerivedOnOpen();
  } catch (const std::exception& e) {
    fail("cold_plate_state_test threw", e.what());
  }
  if (cryo::testing::exitCode() == 0) std::printf("app::cold_plate_state: all checks passed\n");
  return cryo::testing::exitCode();
}
