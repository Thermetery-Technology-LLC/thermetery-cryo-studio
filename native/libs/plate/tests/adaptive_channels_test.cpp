#include "cryo/plate/adaptive_channels.hpp"
#include "cryo/plate/sample.hpp"
#include "double_double.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <numbers>
#include <string>
#include <vector>

using namespace cryo::plate;
namespace {
int failures=0;
void check(bool good,const char* text){if(!good){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
bool near(double a,double b,double tolerance=1e-8){return std::abs(a-b)<=tolerance*std::max({1.0,std::abs(a),std::abs(b)});}
void cavity(cryo::TriangleMesh& mesh,const std::array<double,3>& lo,const std::array<double,3>& hi) {
  const auto box=makeBoxMesh(lo,hi);
  for(size_t t=0;t<box.positions.size();t+=9)for(size_t v=0;v<3;++v)for(size_t d=0;d<3;++d)mesh.positions.push_back(box.positions[t+(2-v)*3+d]);
}
cryo::PlateSimInput input(bool multiple=false) {
  cryo::PlateSimInput in;in.mesh=makeBoxMesh({0,0,0},{0.008,0.008,0.008});
  cavity(in.mesh,{0.001,0.003,0.003},{0.007,0.005,0.005});
  if(multiple)cavity(in.mesh,{0.001,0.003,0.006},{0.007,0.005,0.007});
  in.material={"Copper",390};in.hCoolant=1000;in.Tcoolant=300;in.wettedMode=cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect source;source.x=0;source.y=0;source.w=0.008;source.d=0.008;source.power=0.2;
  in.load.sources={source};
  cryo::ChannelFlowSpec channel;channel.refrigerant="Water";channel.mdotTotal=0.005;channel.inletPressure=300000;channel.inletTemperature=300;
  channel.inlet=cryo::PortBox{{0.0005,0.0025,0.0025},{0.002,0.0055,multiple?0.0075:0.0055}};
  channel.outlet=cryo::PortBox{{0.006,0.0025,0.0025},{0.0075,0.0055,multiple?0.0075:0.0055}};
  channel.phase=cryo::ChannelPhase::SinglePhase;channel.maxOuterIterations=30;in.channels=channel;
  cryo::AdaptiveDiscretizationPolicy policy;policy.minCellSize=0.001;policy.maxCellSize=0.002;policy.maxCells=50000;
  cryo::DiscretizationSpec spec;spec.mode=cryo::DiscretizationMode::Adaptive;spec.adaptive=policy;in.discretization=spec;
  return in;
}
cryo::PlateSimInput curvedInput(double& length) {
  auto in=input();in.mesh=makeBoxMesh({0,0,0},{0.016,0.016,0.016});in.load.sources[0].w=in.load.sources[0].d=0.016;
  using Point=std::array<float,3>;std::vector<std::array<Point,4>> rings;length=0;std::array<double,3> previous{};
  constexpr size_t steps=8;
  for(size_t i=0;i<=steps;++i) {
    const double t=static_cast<double>(i)/steps,x=0.002+0.012*t,y=0.008+0.0015*std::sin(std::numbers::pi*t);
    if(i)length+=std::hypot(x-previous[0],y-previous[1]);
    previous={x,y,0.008};
    rings.push_back({Point{static_cast<float>(x),static_cast<float>(y-0.001),0.007f},Point{static_cast<float>(x),static_cast<float>(y+0.001),0.007f},
      Point{static_cast<float>(x),static_cast<float>(y+0.001),0.009f},Point{static_cast<float>(x),static_cast<float>(y-0.001),0.009f}});
  }
  const auto tri=[&](const Point& a,const Point& b,const Point& c){for(const auto& p:{a,c,b})for(float value:p)in.mesh.positions.push_back(value);}; // inward cavity
  const auto quad=[&](const Point& a,const Point& b,const Point& c,const Point& d){tri(a,b,c);tri(a,c,d);};
  for(size_t i=0;i<steps;++i)for(size_t k=0;k<4;++k)quad(rings[i][k],rings[i][(k+1)%4],rings[i+1][(k+1)%4],rings[i+1][k]);
  quad(rings.front()[0],rings.front()[3],rings.front()[2],rings.front()[1]);quad(rings.back()[0],rings.back()[1],rings.back()[2],rings.back()[3]);
  in.channels->inlet=cryo::PortBox{{0.0015,0.005,0.006},{0.003,0.011,0.010}};
  in.channels->outlet=cryo::PortBox{{0.013,0.005,0.006},{0.0145,0.011,0.010}};
  return in;
}
// A duct swept along x through rings that are one (u=y,v=z) polygon translated
// to a sine centreline; every side wall quad is a parallelogram (ruled and
// exactly planar when the ring offsets add exactly in float). Caps fan from
// ring vertex 0, so a ring with one reflex vertex must list it first.
struct SweptDuct {cryo::PlateSimInput input;std::vector<double> x;std::vector<std::array<double,2>> centre;};
SweptDuct sweptDuct(const std::vector<std::array<double,2>>& ring,size_t steps,double amplitude) {
  SweptDuct out;out.input=input();auto& in=out.input;in.mesh=makeBoxMesh({0,0,0},{0.016,0.016,0.016});in.load.sources[0].w=in.load.sources[0].d=0.016;
  using Point=std::array<float,3>;std::vector<std::vector<Point>> rings;
  for(size_t i=0;i<=steps;++i) {
    const double t=static_cast<double>(i)/static_cast<double>(steps);const float x=static_cast<float>(0.002+0.012*t);
    const float y=static_cast<float>(0.008+amplitude*std::sin(std::numbers::pi*t)),z=0.008f;
    std::vector<Point> r;std::array<double,2> mean{};
    for(const auto& o:ring){r.push_back(Point{x,y+static_cast<float>(o[0]),z+static_cast<float>(o[1])});mean[0]+=r.back()[1];mean[1]+=r.back()[2];}
    out.x.push_back(x);out.centre.push_back({mean[0]/static_cast<double>(ring.size()),mean[1]/static_cast<double>(ring.size())});rings.push_back(std::move(r));
  }
  const auto tri=[&](const Point& a,const Point& b,const Point& c){for(const auto& p:{a,c,b})for(float value:p)in.mesh.positions.push_back(value);}; // inward cavity
  const auto quad=[&](const Point& a,const Point& b,const Point& c,const Point& d){tri(a,b,c);tri(a,c,d);};
  const size_t n=ring.size();
  for(size_t i=0;i<steps;++i)for(size_t k=0;k<n;++k)quad(rings[i][k],rings[i][(k+1)%n],rings[i+1][(k+1)%n],rings[i+1][k]);
  for(size_t k=1;k+1<n;++k){tri(rings.front()[0],rings.front()[k+1],rings.front()[k]);tri(rings.back()[0],rings.back()[k],rings.back()[k+1]);}
  in.channels->inlet=cryo::PortBox{{0.0015,0.004,0.004},{0.003,0.012,0.012}};
  in.channels->outlet=cryo::PortBox{{0.013,0.004,0.004},{0.0145,0.012,0.012}};
  return out;
}
// For a centrally symmetric ring (square, diamond) each section of a swept
// duct is the ring translated to the linear interpolation of the ring centres,
// so its centroid is known independently of the section code.
double centrelineError(const SweptDuct& duct,const AdaptiveChannelGeometry& g) {
  double worst=0;
  for(size_t j=1;j+1<g.centerline.size();++j) { // ends are extrapolated, not sections
    const auto& p=g.centerline[j];
    const size_t i=std::min(duct.x.size()-2,static_cast<size_t>(std::upper_bound(duct.x.begin(),duct.x.end(),p[0])-duct.x.begin())-1);
    const double t=(p[0]-duct.x[i])/(duct.x[i+1]-duct.x[i]);
    for(size_t d=0;d<2;++d)worst=std::max(worst,std::abs(p[d+1]-(duct.centre[i][d]+t*(duct.centre[i+1][d]-duct.centre[i][d]))));
  }
  return worst;
}
cryo::LiquidPropTable liquid() {
  cryo::LiquidPropTable t;t.fluid="Water";t.pressure=300000;t.Tsat=373;
  for(double T:{290.,300.,310.,330.,380.}){t.T.push_back(T);t.h.push_back(4180*(T-290));t.rho.push_back(1000);t.mu.push_back(0.001);t.k.push_back(0.6);t.cp.push_back(4180);}
  return t;
}
cryo::SatTable saturation() {
  cryo::SatTable t;t.fluid="R134a";t.Pcrit=4e6;t.Tcrit=374;t.molarMass=0.102;
  for(double P:{200000.,300000.,400000.,500000.}){t.P.push_back(P);t.Tbubble.push_back(260);t.Tdew.push_back(260);t.hF.push_back(200000);t.hG.push_back(400000);t.rhoF.push_back(1200);t.rhoG.push_back(15);t.muF.push_back(0.0002);t.muG.push_back(0.00001);t.kF.push_back(0.1);t.kG.push_back(0.02);t.cpF.push_back(2000);t.cpG.push_back(1000);t.sigma.push_back(0.01);}
  return t;
}
cryo::SupercriticalPropTable supercritical() {
  cryo::SupercriticalPropTable t;t.fluid="CO2";t.pressure=8e6;t.Pcrit=7.38e6;t.Tpc=310;t.cpMax=1000;t.ipc=320000;
  for(double T:{290.,300.,310.,330.,380.}){t.T.push_back(T);t.h.push_back(300000+1000*(T-290));t.rho.push_back(700);t.mu.push_back(0.00004);t.k.push_back(0.08);t.cp.push_back(1000);}
  return t;
}
bool warning(const cryo::PlateSimResult& r,const std::string& code){return std::any_of(r.warnings.begin(),r.warnings.end(),[&](const auto& w){return w.code==code;});}
void finiteChannelReadouts(const cryo::PlateSimResult& r) {
  if(!r.ok || !r.channels)return;
  const auto finiteOptional=[](const auto& value){return !value || std::isfinite(*value);};
  const auto finiteVector=[](const auto& values){return std::all_of(values.begin(),values.end(),[](double x){return std::isfinite(x);});};
  const auto& channels=*r.channels;
  check(std::isfinite(channels.totalDP)&&std::isfinite(channels.duty)&&std::isfinite(channels.mixedExitEnthalpy)&&
        std::isfinite(channels.mixedExitSuperheat)&&finiteOptional(channels.mixedExitTemperature),"accepted mixed coolant readouts are finite");
  for(const auto& c:channels.channels)
    check(std::isfinite(c.length)&&std::isfinite(c.volume)&&std::isfinite(c.avgHydraulicDiameter)&&std::isfinite(c.mdot)&&
          std::isfinite(c.dP)&&std::isfinite(c.exitSuperheat)&&finiteOptional(c.exitQuality)&&finiteOptional(c.dryoutS)&&
          std::isfinite(c.dryoutMarginK)&&std::isfinite(c.hMean)&&std::isfinite(c.charge)&&finiteVector(c.s)&&finiteVector(c.h)&&
          finiteVector(c.x)&&finiteVector(c.P)&&finiteVector(c.Tf)&&finiteVector(c.qpp),"accepted per-channel derived readouts and profiles are finite");
}
double triangleArea(const std::array<double,3>& a,const std::array<double,3>& b,const std::array<double,3>& c) {
  std::array<double,3> x{},y{};for(size_t d=0;d<3;++d){x[d]=b[d]-a[d];y[d]=c[d]-a[d];}
  return 0.5*std::hypot(x[1]*y[2]-x[2]*y[1],std::hypot(x[2]*y[0]-x[0]*y[2],x[0]*y[1]-x[1]*y[0]));
}
double clippedArea(const AdaptiveChannelCadTriangle& triangle,size_t axis,double lo,double hi) {
  std::vector<std::array<double,3>> polygon(triangle.vertices.begin(),triangle.vertices.end());
  for(int side:{0,1}) {
    const double plane=side==0?lo:hi;if(!std::isfinite(plane))continue;
    std::vector<std::array<double,3>> clipped;
    for(size_t i=0;i<polygon.size();++i) {
      const auto& a=polygon[i];const auto& b=polygon[(i+1)%polygon.size()];
      const bool insideA=side==0?a[axis]>=plane:a[axis]<=plane,insideB=side==0?b[axis]>=plane:b[axis]<=plane;
      if(insideA)clipped.push_back(a);
      if(insideA!=insideB){const double fraction=(plane-a[axis])/(b[axis]-a[axis]);std::array<double,3> point{};for(size_t d=0;d<3;++d)point[d]=a[d]+fraction*(b[d]-a[d]);clipped.push_back(point);}
    }
    polygon=std::move(clipped);if(polygon.empty())return 0;
  }
  double area=0;for(size_t i=2;i<polygon.size();++i)area+=triangleArea(polygon[0],polygon[i-1],polygon[i]);return area;
}
std::array<double,3> areaErrors(const AdaptivePlatePreparation& prep,const AdaptiveChannelPreparation& mapped) {
  const auto& g=mapped.channels.front();double cadArea=0,exchange=0,maxGroup=0,maxBin=0;
  std::array<double,3> expectedGroup{},actualGroup{};
  for(const auto& tri:g.cadSurface){cadArea+=tri.area;for(size_t d=0;d<3;++d)expectedGroup[d]+=tri.area*tri.normal[d]*tri.normal[d];}
  for(size_t f=0;f<mapped.exchangeArea.size();++f)if(mapped.exchangeArea[f]>0){exchange+=mapped.exchangeArea[f];actualGroup[prep.diffusion.mesh->faces[f].axis]+=mapped.exchangeArea[f];}
  for(size_t d=0;d<3;++d)if(expectedGroup[d]>0)maxGroup=std::max(maxGroup,std::abs(actualGroup[d]-expectedGroup[d])/expectedGroup[d]);
  for(size_t j=0;j<static_cast<size_t>(g.bins.nBins);++j) {
    const double lo=j?g.axialEdges[j]:-std::numeric_limits<double>::infinity();
    const double hi=j+1<static_cast<size_t>(g.bins.nBins)?g.axialEdges[j+1]:std::numeric_limits<double>::infinity();
    double expected=0;for(const auto& tri:g.cadSurface)expected+=clippedArea(tri,g.axis,lo,hi);
    maxBin=std::max(maxBin,std::abs(g.binWallArea[j]-expected)/expected);
  }
  return {std::abs(exchange-cadArea)/cadArea,maxGroup,maxBin};
}
void ledger(const cryo::PlateSimResult& r,double inletH,double mdot) {
  finiteChannelReadouts(r);
  check(r.adaptive && r.channels,"adaptive channel result has physical field and fluid metadata");if(!r.adaptive||!r.channels)return;
  double solidDuty=0;size_t mapped=0;
  for(const auto& patch:r.adaptive->patches)if(patch.kind==cryo::AdaptivePatchKind::Coolant){solidDuty+=patch.heatRateA;if(patch.channel>=0)++mapped;}
  check(mapped>0,"actual physical patches carry channel identity");
  check(near(solidDuty,r.channels->duty,1e-7),"segment duties sum to independent solid patch heat rates");
  const double fluidDuty=mdot*(r.channels->mixedExitEnthalpy-inletH);
  check(std::abs(fluidDuty-solidDuty)<=1e-3*std::max(1e-9,std::abs(solidDuty)),"fluid enthalpy ledger matches solid heat within declared 0.1% closure");
  check(r.channels->channelId.empty()&&r.channels->sBin.empty()&&r.T.empty(),"no fake uniform channel or temperature arrays");
  std::cout<<"phase "<<static_cast<int>(r.channels->phase.value_or(cryo::ChannelPhase::TwoPhase))
           <<": channels="<<r.channels->channels.size()<<", solid="<<solidDuty<<" W, fluid="<<fluidDuty
           <<" W, outer="<<r.channels->outerIterations<<", converged="<<r.channels->converged<<'\n';
}
}
int main() {
  auto authored=input();auto prep=prepareAdaptivePlate(authored,*authored.discretization->adaptive);
  check(prep.ok(),"closed prism adaptive plate preparation succeeds");
  if(!prep.ok()){if(prep.refusal&&prep.refusal->error)std::cerr<<*prep.refusal->error<<'\n';return 1;}
  const auto geometry=prepareAdaptiveChannels(prep);check(geometry.ok(),"physical port/prism channel qualification succeeds");
  if(!geometry.ok()){std::cerr<<geometry.error<<'\n';return 1;}
  check(geometry.channels.size()==1,"one isolated physical channel");
  const auto& g=geometry.channels[0];
  double volume=0,wall=0;
  for(size_t j=0;j<static_cast<size_t>(g.bins.nBins);++j)volume+=g.bins.A[j]*g.bins.ds;
  for(const auto& segment:g.walls)wall+=segment.area;
  check(near(volume,g.bins.volume,1e-12),"bin volumes exactly account for adaptive void volume");
  double actualWall=0;for(size_t f=0;f<geometry.coolantFace.size();++f)if(geometry.coolantFace[f])actualWall+=prep.diffusion.mesh->faces[f].area;
  check(near(wall,actualWall,1e-12),"physical wall segment areas account for actual wetted patches");
  for(double dh:g.bins.Dh)check(near(dh,0.002,1e-8),"rectangular channel hydraulic diameter uses true cross section/perimeter");
  const auto sp=solveAdaptiveChannels(prep,{},liquid());check(sp.ok,"single-phase adaptive coupled solve completes");
  if(!sp.ok && sp.error)std::cerr<<*sp.error<<'\n';
  if(sp.ok){ledger(sp,41800,authored.channels->mdotTotal);check(sp.channels->converged,"single-phase closure reports converged");
    const auto repeat=solveAdaptiveChannels(prep,{},liquid());check(repeat.ok && repeat.Tmax==sp.Tmax && repeat.channels->mixedExitEnthalpy==sp.channels->mixedExitEnthalpy,"phase solve deterministic replay");}
  auto defaultBudget=prep;defaultBudget.input.channels->maxOuterIterations.reset();
  const auto defaultSp=solveAdaptiveChannels(defaultBudget,{},liquid());
  check(defaultSp.ok && defaultSp.channels && defaultSp.channels->converged && defaultSp.channels->outerIterations>12 &&
        defaultSp.channels->outerIterations<=30,"adaptive default allows up to thirty fixed-mesh iterations without weakening residual targets");
  defaultBudget.input.channels->maxOuterIterations=2;
  const auto limitedSp=solveAdaptiveChannels(defaultBudget,{},liquid());
  check(limitedSp.channels && limitedSp.channels->outerIterations==2 && !limitedSp.channels->converged,
        "explicit user channel iteration budget is preserved");
  authored=input();authored.channels->phase=cryo::ChannelPhase::TwoPhase;authored.channels->refrigerant="R134a";authored.channels->inletQuality=0.1;authored.channels->inletTemperature.reset();
  prep.input=authored;
  const auto tp=solveAdaptiveChannels(prep,saturation());check(tp.ok,"two-phase adaptive coupled solve completes");if(!tp.ok&&tp.error)std::cerr<<*tp.error<<'\n';
  if(tp.ok){ledger(tp,220000,authored.channels->mdotTotal);check(!tp.channels->phase,"two-phase optional metadata retains absent semantics");}
  authored.channels->phase=cryo::ChannelPhase::Supercritical;authored.channels->refrigerant="CO2";authored.channels->inletPressure=8e6;authored.channels->inletTemperature=300;authored.channels->inletQuality.reset();prep.input=authored;
  const auto sc=solveAdaptiveChannels(prep,{}, {},supercritical());check(sc.ok,"supercritical adaptive coupled solve completes");if(!sc.ok&&sc.error)std::cerr<<*sc.error<<'\n';
  if(sc.ok){ledger(sc,310000,authored.channels->mdotTotal);check(warning(sc,"SC_EXPERIMENTAL"),"supercritical experimental applicability warning retained");}
  auto tinyReference=supercritical();tinyReference.ipc=std::numeric_limits<double>::denorm_min();
  const auto invalidDiagnostic=solveAdaptiveChannels(prep,{}, {},tinyReference);
  check(!invalidDiagnostic.ok && !invalidDiagnostic.adaptive && !invalidDiagnostic.channels &&
        warning(invalidDiagnostic,"E16_FIELD_INVALID"),
        "finite SC reference enthalpy causing derived deterioration overflow refuses after solid solve without publishing a field");
  const auto noTable=solveAdaptiveChannels(prep,{});check(!noTable.ok&&warning(noTable,"E16_PREPARATION_INVALID"),"missing phase table retains its invalid-input cause without uniform substitution");
  const auto cancelled=solveAdaptiveChannels(prep,{}, {},supercritical(),[]{return true;});
  check(!cancelled.ok&&!cancelled.adaptive&&!cancelled.warnings.empty()&&cancelled.warnings.front().code=="E16_CANCELLED",
        "cancelled solve publishes no new result and retains its typed cancellation cause");
  auto bad=prep;bad.input.channels->outlet=bad.input.channels->inlet;check(!prepareAdaptiveChannels(bad).ok(),"overlapping physical ports refuse");
  auto multiple=input(true);const auto multiPrep=prepareAdaptivePlate(multiple,*multiple.discretization->adaptive);
  check(multiPrep.ok(),"parallel channel plate prepares");
  if(multiPrep.ok()){const auto multi=solveAdaptiveChannels(multiPrep,{},liquid());check(multi.ok,"parallel single-phase adaptive split solve completes");if(multi.ok){check(multi.channels->channels.size()==2,"parallel channels retain separate flow paths");double total=0;for(const auto& c:multi.channels->channels)total+=c.mdot;check(near(total,multiple.channels->mdotTotal,1e-12),"parallel split preserves total mass flow");ledger(multi,41800,multiple.channels->mdotTotal);}else if(multi.error)std::cerr<<*multi.error<<'\n';}
  double referenceLength=0;auto curved=curvedInput(referenceLength);
  const auto curvedPrep=prepareAdaptivePlate(curved,*curved.discretization->adaptive);
  check(curvedPrep.ok(),"closed monotone curved duct plate prepares");
  if(!curvedPrep.ok()&&curvedPrep.refusal&&curvedPrep.refusal->error)std::cerr<<*curvedPrep.refusal->error<<'\n';
  if(curvedPrep.ok()) {
    const auto mapped=prepareAdaptiveChannels(curvedPrep);check(mapped.ok(),"physical CAD sections parameterize curved duct without grid-metric length bias");
    if(!mapped.ok())std::cerr<<mapped.error<<'\n';
    if(mapped.ok()) {
      const auto& channel=mapped.channels.front();
      check(channel.curved && channel.centerline.size()>100,"curved channel carries physical centreline evidence");
      check(std::abs(channel.bins.L-referenceLength)<1e-4*referenceLength,"curved arclength matches independent authored polyline within 0.01%");
      double accounted=0;for(double A:channel.bins.A)accounted+=A*channel.bins.ds;
      check(near(accounted,channel.bins.volume,1e-12),"curved equal-arclength bins conserve actual adaptive void volume");
      std::cout<<"curved length="<<channel.bins.L<<" m, authored reference="<<referenceLength<<" m\n";
      // E17 P2 (D-E17-12): each section of this duct is the rectangle between
      // the interpolated side walls a(x), b(x) and z=0.007f..0.009f, so its
      // exact centroid is ((a(x)+b(x))/2, (z0+z1)/2). Sections now run in
      // double-double on every platform, and the published centreline is that
      // exact centroid correctly rounded. With long double sections, x87
      // (Windows) published some of these coordinates one double ulp off.
      // The reference is exact and shares no arithmetic with the code under
      // test (which uses DoubleDouble): with t=(x-x0)/(x1-x0), F=a0+b0 and
      // G=a1+b1, the centroid is y=N/M with N=F(x1-x0)+(x-x0)(G-F) and
      // M=2(x1-x0), and a double c is its correct rounding iff the exact signs
      // of N-hM at the two half-ulp neighbours h of c bracket zero. Expansion
      // sums and products are error-free (Shewchuk 1997).
      size_t roundedWrong=0;
      using detail::Expansion;
      const auto correctlyRounded=[](double c,const Expansion& n,const Expansion& m) {
        const double below=c-std::nextafter(c,-INFINITY),above=std::nextafter(c,INFINITY)-c;
        const int low=(n-(Expansion(c)-Expansion(below/2))*m).sign(),high=(n-(Expansion(c)+Expansion(above/2))*m).sign();
        const bool even=(std::bit_cast<uint64_t>(c)&1)==0;
        return (low>0 || (low==0 && even)) && (high<0 || (high==0 && even));
      };
      for(size_t j=1;j+1<channel.centerline.size();++j) {
        const auto& p=channel.centerline[j];
        const auto ring=[](size_t i){const double t=static_cast<double>(i)/8,y=0.008+0.0015*std::sin(std::numbers::pi*t);
          return std::array<float,3>{static_cast<float>(0.002+0.012*t),static_cast<float>(y-0.001),static_cast<float>(y+0.001)};};
        size_t i=0;while(i<7 && !(p[0]<=ring(i+1)[0]))++i;
        const auto lo=ring(i),hi=ring(i+1);
        const Expansion width=Expansion::difference(hi[0],lo[0]),first=Expansion(lo[1])+Expansion(lo[2]),last=Expansion(hi[1])+Expansion(hi[2]);
        const Expansion n=first*width+Expansion::difference(p[0],lo[0])*(last-first),m=Expansion(2)*width;
        if(!correctlyRounded(p[1],n,m) || !correctlyRounded(p[2],Expansion(0.007f)+Expansion(0.009f),Expansion(2)))++roundedWrong;
      }
      check(roundedWrong==0,"curved centreline points are the correctly rounded section centroids on every platform");
      if(roundedWrong)std::cerr<<"curved centreline points not correctly rounded: "<<roundedWrong<<'\n';
      for(const auto phase:{cryo::ChannelPhase::SinglePhase,cryo::ChannelPhase::TwoPhase,cryo::ChannelPhase::Supercritical}) {
        auto phasePrep=curvedPrep;phasePrep.input.channels->phase=phase;
        std::optional<cryo::SatTable> sat;std::optional<cryo::LiquidPropTable> liq;std::optional<cryo::SupercriticalPropTable> critical;
        double inletH=41800;
        if(phase==cryo::ChannelPhase::SinglePhase)liq=liquid();
        if(phase==cryo::ChannelPhase::TwoPhase){sat=saturation();inletH=220000;phasePrep.input.channels->inletQuality=0.1;phasePrep.input.channels->inletTemperature.reset();phasePrep.input.channels->refrigerant="R134a";}
        if(phase==cryo::ChannelPhase::Supercritical){critical=supercritical();inletH=310000;phasePrep.input.channels->inletPressure=8e6;phasePrep.input.channels->refrigerant="CO2";}
        const auto result=solveAdaptiveChannels(phasePrep,sat,liq,critical);
        check(result.ok,"curved channel phase closes coupled physical heat/enthalpy ledger");
        if(!result.ok&&result.error)std::cerr<<*result.error<<'\n';
        if(result.ok)ledger(result,inletH,phasePrep.input.channels->mdotTotal);
      }
    }
  }
  // E17 P1. Curved-section convexity must not read rounding as a corner.
  // Ruled square ducts: with crossings interpolated from the lower-id end, the
  // rung and diagonal crossings of one side wall came out up to one ulp off
  // collinear and these were refused as nonconvex (amplitude 0.0015 under
  // binary128 and x87, 0.002 under double and x87). Tilted diamond duct: its
  // walls are exactly planar but the crossings on one wall come from edges
  // with different endpoints, so no orientation makes them bit-collinear; it
  // was refused under all three formats until the tolerance carried the
  // point-error term. Centroids are checked against the ring interpolation.
  const double half=std::ldexp(1.0,-9); // exact in float next to 0.008, so diamond walls are exactly planar
  const std::vector<std::array<double,2>> square{{-0.001,-0.001},{0.001,-0.001},{0.001,0.001},{-0.001,0.001}};
  const std::vector<std::array<double,2>> diamond{{0,-half},{half,0},{0,half},{-half,0}};
  struct Convex {const char* name;const std::vector<std::array<double,2>>* ring;size_t steps;double amplitude;};
  for(const auto& c:{Convex{"ruled square, amplitude 0.0015",&square,16,0.0015},Convex{"ruled square, amplitude 0.002",&square,16,0.002},
                     Convex{"planar diamond",&diamond,6,0.001}}) {
    const auto duct=sweptDuct(*c.ring,c.steps,c.amplitude);
    const auto prepared=prepareAdaptivePlate(duct.input,*duct.input.discretization->adaptive);
    check(prepared.ok(),"swept convex duct plate prepares");
    if(!prepared.ok()){if(prepared.refusal&&prepared.refusal->error)std::cerr<<c.name<<": "<<*prepared.refusal->error<<'\n';continue;}
    const auto mapped=prepareAdaptiveChannels(prepared);
    check(mapped.ok(),"convex swept duct sections are accepted despite collinear crossing roundoff");
    if(!mapped.ok()){std::cerr<<c.name<<": "<<mapped.error<<'\n';continue;}
    const double error=centrelineError(duct,mapped.channels.front());
    check(mapped.channels.front().curved && error<1e-12,"convex swept duct section centroids follow the interpolated ring centres");
    std::cout<<c.name<<": centreline points="<<mapped.channels.front().centerline.size()<<", worst centroid error="<<error<<" m\n";
  }
  // A truly concave (L-shaped) section is still refused, straight and curved.
  // Its reflex corner turns by about 5.6e-7 m^2, over 1e12 times the tolerance
  // even with the epsilon of double.
  const double arm=0.0015;
  const std::vector<std::array<double,2>> lShape{{0,0},{0,arm},{-arm,arm},{-arm,-arm},{arm,-arm},{arm,0}}; // reflex vertex first for the cap fan
  for(double amplitude:{0.0,0.0015}) {
    const auto duct=sweptDuct(lShape,8,amplitude);
    const auto prepared=prepareAdaptivePlate(duct.input,*duct.input.discretization->adaptive);
    check(prepared.ok(),"L-section duct plate prepares, so the refusal below comes from the section test");
    if(!prepared.ok()){if(prepared.refusal&&prepared.refusal->error)std::cerr<<*prepared.refusal->error<<'\n';continue;}
    const auto mapped=prepareAdaptiveChannels(prepared);
    check(!mapped.ok() && mapped.status==AdaptiveChannelStatus::UnsupportedTopology &&
          mapped.error=="Curved channel section is nonconvex; branch/pocket topology is unqualified.","concave L-section channel is refused as nonconvex");
    if(mapped.ok() || mapped.error!="Curved channel section is nonconvex; branch/pocket topology is unqualified.")std::cerr<<"L-section: "<<mapped.error<<'\n';
  }
  auto emptyLiquid=liquid();emptyLiquid.T.clear();check(!solveAdaptiveChannels(prep,{},emptyLiquid).ok,"empty liquid table explicitly refuses before interpolation");
  auto malformedLiquid=liquid();malformedLiquid.h[1]=malformedLiquid.h[0];
  auto liquidPrep=prep;liquidPrep.input.channels->phase=cryo::ChannelPhase::SinglePhase;liquidPrep.input.channels->inletPressure=300000;
  check(!solveAdaptiveChannels(liquidPrep,{},malformedLiquid).ok,"nonascending enthalpy table refuses before inverse interpolation");
  auto unknown=liquidPrep;unknown.input.channels->phase=static_cast<cryo::ChannelPhase>(99);
  check(!solveAdaptiveChannels(unknown,saturation(),liquid(),supercritical()).ok,"unknown typed channel phase explicitly refuses");
  for(bool extremeFlow:{false,true}) {
    auto hostile=liquidPrep;auto hostileTable=liquid();
    if(extremeFlow)hostile.input.channels->mdotTotal=std::numeric_limits<double>::max();
    else for(double& k:hostileTable.k)k=std::numeric_limits<double>::max();
    const auto rejected=solveAdaptiveChannels(hostile,{},hostileTable);
    check(!rejected.ok && !rejected.adaptive && !rejected.channels && rejected.T.empty() &&
          (warning(rejected,"E16_FIELD_INVALID") || warning(rejected,"E16_PREPARATION_INVALID")),
          "finite but unrepresentable channel data gives typed no-field refusal");
  }
  for(double offset:{0.0,0.0001}) {
    std::array<double,3> first{},last{};size_t bins=0,levels=0;
    for(double h:{0.001,0.0005,0.00025}) {
      double reference=0;auto model=curvedInput(reference);
      // Move only the internal curved feature inside a fixed plate. Translating
      // the whole model would preserve grid phase and miss alignment sensitivity.
      for(size_t p=108;p<model.mesh.positions.size();++p)if(p%3==1)model.mesh.positions[p]+=static_cast<float>(offset);
      model.discretization->adaptive->minCellSize=h;model.discretization->adaptive->maxCells=600000;
      const auto prepared=prepareAdaptivePlate(model,*model.discretization->adaptive);
      check(prepared.ok(),"curved area/refinement/offset geometry prepares");
      if(!prepared.ok()){if(prepared.refusal&&prepared.refusal->error)std::cerr<<*prepared.refusal->error<<'\n';continue;}
      const auto mapped=prepareAdaptiveChannels(prepared);check(mapped.ok(),"curved area/refinement/offset physical channel maps");
      if(!mapped.ok()){std::cerr<<mapped.error<<'\n';continue;}
      const auto errors=areaErrors(prepared,mapped);
      ++levels;
      if(h==0.001){first=errors;bins=static_cast<size_t>(mapped.channels.front().bins.nBins);}
      check(static_cast<size_t>(mapped.channels.front().bins.nBins)==bins,"physical fluid-bin count independent of solid refinement");
      last=errors;
      std::cout<<"curved area h="<<h<<", offset="<<offset<<": total="<<errors[0]
               <<", max orientation="<<errors[1]<<", max physical bin="<<errors[2]<<'\n';
    }
    check(levels==3,"all three curved area refinement levels were actually measured");
    check(last[0]<0.05 && last[1]<0.25 && last[2]<0.2,"finest candidate CAD exchange-area discrepancy stays bounded globally and by orientation/bin");
    // Global signed geometric errors can cancel accidentally at a coarse level;
    // no monotone global sequence/Richardson claim is justified. The local-bin
    // worst discrepancy is the refinement comparison used by this candidate rig.
    check(last[2]<first[2],"curved worst physical-bin area discrepancy decreases from coarse to fine");
  }
  // This exact alignment puts a whole-cell boundary centre on an ambiguous
  // nearest CAD edge/corner. Refuse rather than select an arbitrary owner normal.
  double ignoredLength=0;auto ambiguous=curvedInput(ignoredLength);
  for(size_t p=108;p<ambiguous.mesh.positions.size();++p)if(p%3==1)ambiguous.mesh.positions[p]+=0.000125f;
  ambiguous.discretization->adaptive->minCellSize=0.00025;ambiguous.discretization->adaptive->maxCells=600000;
  const auto refusedNormal=prepareAdaptivePlate(ambiguous,*ambiguous.discretization->adaptive);
  check(!refusedNormal.ok()&&refusedNormal.refusal&&warning(*refusedNormal.refusal,"E16_GEOMETRY_UNRESOLVED")&&!refusedNormal.refusal->adaptive,
        "ambiguous CAD-normal alignment explicitly refuses without publishing substitute physics");
  return failures?1:0;
}
