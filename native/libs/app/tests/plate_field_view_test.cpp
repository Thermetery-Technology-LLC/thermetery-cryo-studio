#include "cryo/app/plate_field_view.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <memory>

using namespace cryo::app;
namespace {
int failures = 0;
void check(bool ok, const char* message) {
  if (!ok) { std::cerr << "FAIL: " << message << '\n'; ++failures; }
}
PlateFieldIdentity identity() {
  return {PlateFieldMethod::Uniform, "physical-1", "topology-1", "field-1", "run-1", {}, {}};
}
std::shared_ptr<cryo::PlateSimResult> fixture() {
  auto r = std::make_shared<cryo::PlateSimResult>();
  r->ok = true;
  r->grid = {4, 2, 1, 0.25, {10, -3, 2}};
  r->solid = {1, 1, 0, 1, 1, 1, 1, 1};
  r->T = {280, 310, NAN, 330, 281, 311, 321, 331};
  return r;
}
PlatePhysicalProbe point(double x, double y = -2.875, double z = 2.125) {
  return {{x, y, z}, {}};
}
}
int main() {
  auto result = fixture();
  auto built = makeUniformPlateFieldView(result, identity(), {0, 0, 0, 1, 0, 0, 0, 0});
  check(built.error == UniformFieldError::None && built.view, "valid immutable adapter builds");
  if (!built.view) return 1;
  const auto& v = *built.view;
  check(v.identity() == identity(), "revision/topology/run identity retained exactly");
  check(v.probe(point(10.1)).temperature == 280, "shifted origin cell probe");
  check(v.probe(point(10.25)).temperature == 310, "contact positive-side value");
  auto negative = point(10.25);
  negative.side[0] = PlateProbeSide::Negative;
  check(v.probe(negative).temperature == 280, "contact negative-side jump preserved");
  check(v.probe(point(std::nextafter(10.25, 0))).temperature == 280, "no tolerance absorbs near-face point");
  check(v.probe(point(10.6)).validity == PlateFieldValidity::Void, "void remains void");
  check(v.probe(point(10.9)).validity == PlateFieldValidity::Excluded, "excluded distinguished from void");
  check(!v.probe(point(10.9)).temperature, "invalid sample never supplies temperature");
  check(v.probe(point(10)).temperature == 280, "positive side includes lower outer face");
  negative.position[0] = 10;
  check(v.probe(negative).validity == PlateFieldValidity::Outside, "negative side excludes lower face");
  check(v.probe(point(11)).validity == PlateFieldValidity::Outside, "positive side excludes upper face");
  negative.position = {11, -2.625, 2.125};
  check(v.probe(negative).temperature == 331, "negative side includes upper outer face");
  check(v.probe(point(9.999)).validity == PlateFieldValidity::Outside, "outside bounds");
  check(v.probe(point(NAN)).validity == PlateFieldValidity::Unavailable, "nonfinite request unavailable");
  auto decimal = fixture(); decimal->grid.dx = 0.1;
  auto decimalView = makeUniformPlateFieldView(decimal, identity()).view;
  auto decimalFace = point(decimal->grid.origin[0] + decimal->grid.dx, -2.95, 2.05);
  check(decimalView->probe(decimalFace).temperature == 310,
        "nonbinary spacing exact physical face selects positive side");
  decimalFace.side[0] = PlateProbeSide::Negative;
  check(decimalView->probe(decimalFace).temperature == 280,
        "nonbinary spacing exact physical face selects negative side");
  // Identical physical rectangle and pixel locations survive a resolution change.
  PlatePhysicalSection s{{10, -3, 2.125}, {0.5, 0, 0}, {0, 0.5, 0}, 2, 2, {}};
  auto coarse = v.section(s);
  check(coarse.status == PlateRasterStatus::Complete && coarse.samples.size() == 4,
        "physical section completes");
  check(coarse.samples[0].temperature == 280 && coarse.samples[1].temperature == 310 &&
        coarse.samples[2].temperature == 281 && coarse.samples[3].temperature == 311,
        "raster samples pixel centres in U-fastest order without interpolation");
  auto fine = fixture();
  fine->grid = {8, 4, 2, 0.125, {10, -3, 2}};
  fine->solid.assign(64, 1);
  fine->T.resize(64);
  for (size_t k = 0; k < 2; ++k)
    for (size_t j = 0; j < 4; ++j)
      for (size_t i = 0; i < 8; ++i)
        fine->T[i + 8*(j + 4*k)] = result->T[i/2 + 4*(j/2)];
  auto fineId = identity(); fineId.topology = "topology-2"; fineId.field = "field-2";
  auto fineView = makeUniformPlateFieldView(fine, fineId).view;
  auto refined = fineView->section(s);
  for (size_t i = 0; i < 4; ++i)
    check(coarse.samples[i].temperature == refined.samples[i].temperature,
          "same physical section independent of grid resolution");
  check(refined.identity == fineId, "raster captures actual field identity");
  s.width = std::numeric_limits<size_t>::max(); s.height = 2;
  check(v.section(s).status == PlateRasterStatus::BudgetExceeded, "overflow-safe sample cap before allocation");
  s.width = 2;
  check(v.section(s, 3).status == PlateRasterStatus::BudgetExceeded, "explicit display budget respected");
  int calls = 0;
  auto stopped = v.section(s, 4, [&] { return ++calls == 3; });
  check(stopped.status == PlateRasterStatus::Cancelled && stopped.samples.empty(), "cancel discards partial raster");
  s.spanV = s.spanU;
  check(v.section(s).status == PlateRasterStatus::InvalidRequest, "degenerate section refused");
  s.spanV = {0, NAN, 0};
  check(v.section(s).status == PlateRasterStatus::InvalidRequest, "nonfinite section refused");

  auto corrupt = fixture(); corrupt->T[0] = INFINITY;
  check(makeUniformPlateFieldView(corrupt, identity()).view->probe(point(10.1)).validity ==
            PlateFieldValidity::Unavailable, "solid nonfinite data cannot become valid");
  corrupt = fixture(); corrupt->solid.pop_back();
  check(makeUniformPlateFieldView(corrupt, identity()).error == UniformFieldError::InvalidStorage,
        "bad storage refused");
  corrupt = fixture(); corrupt->grid.dx = 0;
  check(makeUniformPlateFieldView(corrupt, identity()).error == UniformFieldError::InvalidGrid, "zero size refused");
  corrupt = fixture(); corrupt->grid.origin[0] = 1e30;
  check(makeUniformPlateFieldView(corrupt, identity()).error == UniformFieldError::InvalidGrid,
        "collapsed world faces refused");
  corrupt = fixture();corrupt->grid={4,1,1,1.5,{1e16,0,0}};
  corrupt->solid.assign(4,1);corrupt->T.assign(4,280);
  check(makeUniformPlateFieldView(corrupt,identity()).error==UniformFieldError::InvalidGrid,
        "interior face collapse rejected even with valid first and last cells");
  corrupt = fixture(); corrupt->ok = false;
  check(makeUniformPlateFieldView(corrupt, identity()).error == UniformFieldError::IncompleteResult,
        "failed solve cannot masquerade as completed field");
  check(makeUniformPlateFieldView({}, identity()).error == UniformFieldError::MissingResult, "null result refused");
  auto adaptiveId = identity(); adaptiveId.method = PlateFieldMethod::Adaptive;
  check(makeUniformPlateFieldView(fixture(), adaptiveId).error == UniformFieldError::InvalidIdentity,
        "uniform cannot masquerade as adaptive");
  auto missingId = identity(); missingId.topology.clear();
  check(makeUniformPlateFieldView(fixture(), missingId).error == UniformFieldError::InvalidIdentity,
        "topology identity required");
  fine.reset(); result.reset(); built.view.reset();
  check(fineView->probe(point(10.1)).temperature == 280, "view retains published result ownership");
  return failures ? 1 : 0;
}
