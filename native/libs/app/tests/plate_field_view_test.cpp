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

  auto ar = std::make_shared<cryo::PlateSimResult>(); ar->ok = true;
  auto af = std::make_shared<cryo::AdaptivePlateField>();
  af->domainMin = {0,0,0}; af->domainMax = {3,1,1}; af->meshFingerprint = "adaptive-topology";
  af->cells = {{{0,0,0},{1,1,1},280,std::array<double,3>{7,0,0},false,"plate"},
               {{1,0,0},{2,1,1},320,std::array<double,3>{7,0,0},false,"die"}};
  cryo::AdaptivePlatePatch contact;
  contact.a=0; contact.b=1; contact.axis=0; contact.direction=1;
  contact.min={1,0,0}; contact.max={1,1,1}; contact.area=1;
  contact.traceA=285; contact.traceB=315; contact.heatRateA=7; contact.heatRateB=-7;
  contact.kind=cryo::AdaptivePatchKind::Contact; contact.entityId="plate-die";
  af->patches.push_back(contact); ar->adaptive=af;
  auto aid=identity(); aid.method=PlateFieldMethod::Adaptive; aid.topology=af->meshFingerprint;
  auto ab=makeAdaptivePlateFieldView(ar,aid);
  check(ab.view && ab.error==AdaptiveFieldError::None && ar->T.empty() && ar->solid.empty(),
        "adaptive field builds without a fabricated uniform field");
  if (ab.view) {
    PlatePhysicalProbe ap{{0.5,0.5,0.5},{}};
    check(ab.view->probe(ap).temperature==280 && ab.view->probe(ap).heatFlux==std::array<double,3>{7,0,0},
          "adaptive probe retains solved leaf value and engine flux");
    ap.position[0]=1;
    check(ab.view->probe(ap).temperature==315 && ab.view->probe(ap).bodyId=="die",
          "positive contact side returns engine traceB and body identity");
    ap.side[0]=PlateProbeSide::Negative;
    check(ab.view->probe(ap).temperature==285 && ab.view->probe(ap).bodyId=="plate",
          "negative contact side retains contact jump from engine traceA");
    ap.position[0]=2.5;
    check(ab.view->probe(ap).validity==PlateFieldValidity::Void,"adaptive sparse gap remains void");
    ap.position[0]=4;
    check(ab.view->probe(ap).validity==PlateFieldValidity::Outside,"adaptive outside domain distinguished");
    PlatePhysicalSection as{{1,0,0},{0,1,0},{0,0,1},2,2,{}};
    const auto positive=ab.view->section(as);
    as.side[0]=PlateProbeSide::Negative;
    const auto neg=ab.view->section(as);
    check(positive.samples.size()==4 && positive.samples[0].temperature==315 &&
          neg.samples[0].temperature==285,"physical contact section preserves one-sided traces");
    check(ab.view->patches().size()==1 && ab.view->patches()[0].heatRateA==7 &&
          ab.view->patches()[0].heatRateB==-7 && ab.view->patches()[0].entityId=="plate-die",
          "physical patch observables are engine supplied, without display differencing");
  }
  auto malformed=std::make_shared<cryo::PlateSimResult>(*ar);
  auto invalidField=std::make_shared<cryo::AdaptivePlateField>(*af);
  invalidField->cells[0].max[0]=0; malformed->adaptive=invalidField;
  check(makeAdaptivePlateFieldView(malformed,aid).error==AdaptiveFieldError::InvalidGeometry,
        "collapsed adaptive leaf refused");
  invalidField=std::make_shared<cryo::AdaptivePlateField>(*af);
  invalidField->patches[0].a=99; malformed->adaptive=invalidField;
  check(makeAdaptivePlateFieldView(malformed,aid).error==AdaptiveFieldError::InvalidStorage,
        "invalid patch incidence refused");
  invalidField=std::make_shared<cryo::AdaptivePlateField>(*af);
  invalidField->cells[0].excluded=true; malformed->adaptive=invalidField;
  check(makeAdaptivePlateFieldView(malformed,aid).view->probe({{0.5,0.5,0.5},{}}).validity==
            PlateFieldValidity::Excluded,"adaptive excluded leaves stay distinct from void");
  af->patches[0].exchangeArea=.25;
  const auto exchange=makeAdaptivePlateFieldView(ar,aid);
  check(exchange.view && exchange.view->patches()[0].area==1 &&
        exchange.view->patches()[0].exchangeArea==.25,"physical exchange measure retained separately from rectangular patch geometry");
  af->patches[0].exchangeArea=0;
  check(makeAdaptivePlateFieldView(ar,aid).view!=nullptr,"zero modeled exchange remains a valid physical observation");
  af->patches[0].exchangeArea=-1;
  check(makeAdaptivePlateFieldView(ar,aid).error==AdaptiveFieldError::InvalidStorage,
        "negative physical exchange measure refuses field observation");
  af->patches[0].exchangeArea.reset();
  auto wrongIdentity=aid; wrongIdentity.topology="old-topology";
  check(makeAdaptivePlateFieldView(ar,wrongIdentity).error==AdaptiveFieldError::InvalidIdentity,
        "stale topology identity refused");
  return failures ? 1 : 0;
}
