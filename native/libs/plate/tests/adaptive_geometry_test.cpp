// Geometry adapter tests: whole-cell approximation, not an arbitrary CAD gate.
#include "cryo/plate/adaptive_geometry.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/voxelize.hpp"
#include "adaptive_filters.hpp"
#include "double_double.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <tuple>
#include <vector>

using namespace cryo::plate;
namespace {
int failures=0;
void check(bool good,const char* text){if(!good){++failures;std::cerr<<"FAIL: "<<text<<'\n';}}
void append(cryo::TriangleMesh& a,const cryo::TriangleMesh& b,bool reversed=false) {
  for(size_t t=0;t<b.positions.size();t+=9)for(size_t v=0;v<3;++v)for(size_t d=0;d<3;++d)
    a.positions.push_back(b.positions[t+(reversed?2-v:v)*3+d]);
}
void triangle(cryo::TriangleMesh& m,const std::array<float,3>& a,const std::array<float,3>& b,const std::array<float,3>& c) {
  for(const auto& p:{a,b,c})for(float x:p)m.positions.push_back(x);
}
cryo::TriangleMesh cylinder(size_t n) {
  cryo::TriangleMesh out;std::vector<std::array<float,3>> low(n),high(n);
  for(size_t i=0;i<n;++i) {
    const double angle=2*std::numbers::pi*static_cast<double>(i)/static_cast<double>(n);
    low[i]={static_cast<float>(std::cos(angle)),static_cast<float>(std::sin(angle)),0};high[i]=low[i];high[i][2]=1;
  }
  for(size_t i=0;i<n;++i) {
    const size_t j=(i+1)%n;
    triangle(out,low[i],low[j],high[j]);triangle(out,low[i],high[j],high[i]);
    triangle(out,{0,0,0},low[j],low[i]);triangle(out,{0,0,1},high[i],high[j]);
  }
  return out;
}
cryo::TriangleMesh throughTunnel(double cx,double cy,double half) {
  cryo::TriangleMesh out;using Point=std::array<float,3>;
  const auto p=[](double x,double y,double z){return Point{static_cast<float>(x),static_cast<float>(y),static_cast<float>(z)};};
  const auto quad=[&](Point a,Point b,Point c,Point d,bool reversed=false){if(reversed){triangle(out,a,c,b);triangle(out,a,d,c);}else{triangle(out,a,b,c);triangle(out,a,c,d);}};
  const double x0=cx-half,x1=cx+half,y0=cy-half,y1=cy+half;
  for(double z:{0.,1.}) {
    const bool reverse=z==0;
    quad(p(0,0,z),p(1,0,z),p(1,y0,z),p(0,y0,z),reverse);
    quad(p(0,y1,z),p(1,y1,z),p(1,1,z),p(0,1,z),reverse);
    quad(p(0,y0,z),p(x0,y0,z),p(x0,y1,z),p(0,y1,z),reverse);
    quad(p(x1,y0,z),p(1,y0,z),p(1,y1,z),p(x1,y1,z),reverse);
  }
  quad(p(0,0,0),p(1,0,0),p(1,0,1),p(0,0,1));
  quad(p(0,1,0),p(0,1,1),p(1,1,1),p(1,1,0));
  quad(p(0,0,0),p(0,0,1),p(0,1,1),p(0,1,0));
  quad(p(1,0,0),p(1,1,0),p(1,1,1),p(1,0,1));
  quad(p(x0,y0,0),p(x0,y1,0),p(x0,y1,1),p(x0,y0,1));
  quad(p(x1,y0,0),p(x1,y0,1),p(x1,y1,1),p(x1,y1,0));
  quad(p(x0,y0,0),p(x0,y0,1),p(x1,y0,1),p(x1,y0,0));
  quad(p(x0,y1,0),p(x1,y1,0),p(x1,y1,1),p(x0,y1,1));
  return out;
}
cryo::AdaptiveDiscretizationPolicy policy(double min=0.125) {
  cryo::AdaptiveDiscretizationPolicy p;p.minCellSize=min;p.maxCellSize=0.5;p.maxCells=30000;return p;
}
void failed(const GeometryPreparation& p,GeometryStatus status) {
  check(p.status==status && !p.ok(),"failure/refusal status explicit");
  check(p.partition.cells.empty() && p.partition.faces.empty() && p.solid.empty(),"failed preparation publishes no partial geometry");
  if(status!=GeometryStatus::AllocationFailed)check(!p.diagnostics.empty(),"refusal carries structured diagnostic");
}
}
int main() {
  const auto box=makeBoxMesh({0,0,0},{1,1,1});
  const auto basic=prepareAdaptiveGeometry(box,policy());
  check(basic.ok(),"watertight outward box prepares");
  if(!basic.ok() && !basic.diagnostics.empty())std::cerr<<basic.diagnostics[0].message<<'\n';
  if(basic.ok()) {
    check(basic.solidCells==basic.partition.cells.size() && basic.solidComponents==1 && basic.enclosedVoidComponents==0,"full box occupancy and components");
    check(basic.surfaceCells>0 && basic.triangleQueries>0,"surface/BVH evidence recorded");
    check(basic.boundaryNormal.size()==basic.partition.faces.size(),"owner-specific CAD normal metadata is full-partition face-sized");
    for(size_t f=0;f<basic.partition.faces.size();++f)if(basic.partition.faces[f].b<0)
      check(basic.boundaryNormal[f] && std::abs((*basic.boundaryNormal[f])[basic.partition.faces[f].axis])==1,
            "axis-aligned cube boundary normals preserve exact exchange area");
    check(basic.partition.cells.size()==8,"already resolved aligned flat surfaces do not force all exterior leaves to the finest target");
    double exactVolume=0;for(const auto& c:basic.partition.cells)exactVolume+=c.volume;
    check(exactVolume==1,"flat-surface optimization preserves exact physical box occupancy/volume");
    const auto replay=prepareAdaptiveGeometry(box,policy());
    check(replay.ok() && replay.solid==basic.solid && replay.partition.fingerprint==basic.partition.fingerprint &&
          replay.triangleQueries==basic.triangleQueries,"geometry preparation deterministic replay");
    auto translated=box;
    const std::array<float,3> delta{3,-2,0.5};
    for(size_t p=0;p<translated.positions.size();++p)translated.positions[p]+=delta[p%3];
    const auto shifted=prepareAdaptiveGeometry(translated,policy());
    check(shifted.ok() && shifted.solid==basic.solid && shifted.partition.cells.size()==basic.partition.cells.size(),
          "anchored dyadic envelope preserves box discretization under exact physical translation");
    if(shifted.ok())check(shifted.partition.fingerprint!=basic.partition.fingerprint,"translated geometry has distinct world identity");
  }
  const auto curved=cylinder(16);
  const auto curvedResult=prepareAdaptiveGeometry(curved,policy());
  check(curvedResult.ok(),"closed curved/faceted cylinder prepares");
  if(!curvedResult.ok() && !curvedResult.diagnostics.empty())std::cerr<<curvedResult.diagnostics[0].message<<'\n';
  if(curvedResult.ok()) {
    check(curvedResult.solidCells>0 && curvedResult.solidCells<curvedResult.partition.cells.size() &&
          curvedResult.solidComponents==1 && curvedResult.enclosedVoidComponents==0,"curved occupancy distinguishes interior/exterior");
    double volume=0;for(size_t c=0;c<curvedResult.solid.size();++c)if(curvedResult.solid[c])volume+=curvedResult.partition.cells[c].volume;
    const double polygonArea=8*std::sin(2*std::numbers::pi/16);
    check(std::abs(volume-polygonArea)<0.3,"whole-cell curved volume has a bounded fixture discrepancy (not a certified error)");
    double rawArea=0,exchange=0;
    for(size_t f=0;f<curvedResult.partition.faces.size();++f)if(curvedResult.boundaryNormal[f]) {
      const auto& face=curvedResult.partition.faces[f];rawArea+=face.area;
      exchange+=face.area*std::abs((*curvedResult.boundaryNormal[f])[face.axis]);
    }
    const double cadArea=32*std::sin(std::numbers::pi/16)+2*polygonArea;
    check(std::abs(exchange-cadArea)<std::abs(rawArea-cadArea) && std::abs(exchange-cadArea)<0.05*cadArea,
          "BVH CAD-normal projected measure improves Euclidean cylinder area over raw taxicab area");
  }
  // A detached pair of boxes: narrow physical gaps must remain disconnected or
  // refuse at the requested minimum target, never silently become one body.
  for(double shift:{0.0,0.03125,0.0625}) {
    cryo::TriangleMesh pair;
    append(pair,makeBoxMesh({0,0,0},{0.5+shift,1,1}));
    append(pair,makeBoxMesh({0.51+shift,0,0},{1,1,1}));
    const auto gap=prepareAdaptiveGeometry(pair,policy());
    check((gap.ok() && gap.solidComponents==2) || gap.status==GeometryStatus::Unresolved,
          "thin gap offset preserves two solids or explicitly refuses");
    if(!gap.ok())check(!gap.diagnostics.empty(),"unresolved gap has diagnostic");
  }
  // A finite wall between two closed cavities. If the wall vanishes, the void
  // graph would merge; disconnected in-cell sheets must refuse earlier.
  cryo::TriangleMesh separator=box;
  append(separator,makeBoxMesh({0.125,0.125,0.125},{0.495,0.875,0.875}),true);
  append(separator,makeBoxMesh({0.505,0.125,0.125},{0.875,0.875,0.875}),true);
  const auto thin=prepareAdaptiveGeometry(separator,policy());
  check((thin.ok() && thin.enclosedVoidComponents==2) || thin.status==GeometryStatus::Unresolved,
        "thin separator retains two cavities or refuses rather than bridging");
  cryo::TriangleMesh cavity=box;
  append(cavity,makeBoxMesh({0.25,0.25,0.25},{0.75,0.75,0.75}),true);
  const auto hollow=prepareAdaptiveGeometry(cavity,policy(0.0625));
  check(hollow.ok(),"resolved oriented cavity prepares");
  if(!hollow.ok() && !hollow.diagnostics.empty())std::cerr<<hollow.diagnostics[0].message<<'\n';
  if(hollow.ok())check(hollow.enclosedVoidComponents==1 && hollow.surfaceComponents==2,"closed cavity identity retained");
  const auto resolvedTunnel=prepareAdaptiveGeometry(throughTunnel(0.5,0.5,0.125),policy());
  check(resolvedTunnel.ok(),"resolved genus-one through tunnel prepares");
  if(!resolvedTunnel.ok()&&!resolvedTunnel.diagnostics.empty())std::cerr<<resolvedTunnel.diagnostics[0].message<<'\n';
  if(resolvedTunnel.ok())check(resolvedTunnel.ownerEulerCharacteristic==std::vector<int64_t>{0} && resolvedTunnel.enclosedVoidComponents==0,
                             "through tunnel retains Euler characteristic zero although no enclosed cavity exists");
  bool foundLostGenus=false;
  for(double offset:{0.,0.03125,0.046875}) {
    const auto narrow=prepareAdaptiveGeometry(throughTunnel(0.3125+offset,0.4375+offset,0.005),policy());
    if(narrow.ok())check(narrow.ownerEulerCharacteristic==std::vector<int64_t>{0},"tiny through tunnel can publish only with its CAD boundary genus preserved");
    else {check(narrow.status==GeometryStatus::Unresolved,"subcell through tunnel refuses explicitly instead of silently losing genus");
      foundLostGenus=foundLostGenus||(!narrow.diagnostics.empty()&&narrow.diagnostics[0].code==GeometryDiagnosticCode::LostTopology);}
  }
  check(foundLostGenus,"offset tiny through-hole regression exercises Euler mismatch beyond simple component/cavity counts");
  // Existing procedural meshes contain exact collinear T-junctions where cap
  // strips meet larger side triangles. Normalize tessellation without moving a
  // physical vertex; legacy Uniform generator output remains byte-identical.
  auto samplePolicy=policy(0.001);samplePolicy.maxCellSize=0.008;samplePolicy.maxCells=600000;
  const auto sample=generateSamplePlate();const auto sampleBefore=sample.positions;
  const auto preparedSample=prepareAdaptiveGeometry(sample,samplePolicy);
  check(preparedSample.ok(),"existing generated SamplePlate conforms and prepares");
  if(!preparedSample.ok()&&!preparedSample.diagnostics.empty())std::cerr<<preparedSample.diagnostics[0].message<<'\n';
  check(sample.positions==sampleBefore,"surface normalization leaves original/Uniform mesh bytes unchanged");
  if(preparedSample.ok())check(preparedSample.normalizedTriangles>sample.positions.size()/9 && preparedSample.enclosedVoidComponents==5,
                              "exact T-junction subdivision preserves five sample channel cavities");
  if(preparedSample.ok()) {
    std::cout<<"procedural SamplePlate resolved-flat partition cells="<<preparedSample.partition.cells.size()<<'\n';
    check(preparedSample.partition.cells.size()<20000,"resolved flat procedural features avoid globally finest boundary discretization");
    auto finestPolicy=samplePolicy;finestPolicy.minCellSize=0.00025;
    const auto finerTarget=prepareAdaptiveGeometry(sample,finestPolicy);
    check(finerTarget.ok()&&finerTarget.partition.fingerprint==preparedSample.partition.fingerprint,
          "already represented flat CAD geometry is unchanged when global finest target tightens from1mm to0.25mm");
    const auto uniform=voxelize(sample,0.001);
    check(uniform.ok,"legacy sample geometry reference voxelizes");
    using Key=std::tuple<uint32_t,uint32_t,uint32_t,uint32_t>;
    std::map<Key,uint8_t> leaves;
    for(size_t c=0;c<preparedSample.partition.cells.size();++c){const auto& cell=preparedSample.partition.cells[c];
      leaves.emplace(Key{cell.level,cell.coordinate[0],cell.coordinate[1],cell.coordinate[2]},preparedSample.solid[c]);}
    if(uniform.ok)for(int k=0;k<uniform.grid.nz;++k)for(int j=0;j<uniform.grid.ny;++j)for(int i=0;i<uniform.grid.nx;++i) {
      const std::array<double,3> p{uniform.grid.origin[0]+(i+0.5)*uniform.grid.dx,uniform.grid.origin[1]+(j+0.5)*uniform.grid.dx,uniform.grid.origin[2]+(k+0.5)*uniform.grid.dx};
      bool found=false;uint8_t occupancy=0;
      for(uint32_t level=0;level<=20;++level){std::array<uint32_t,3> coordinate{};
        for(size_t d=0;d<3;++d)coordinate[d]=static_cast<uint32_t>(std::floor((p[d]-preparedSample.partition.domain.min[d])/
          (preparedSample.partition.domain.max[d]-preparedSample.partition.domain.min[d])*(1U<<level)));
        const auto leaf=leaves.find({level,coordinate[0],coordinate[1],coordinate[2]});if(leaf!=leaves.end()){found=true;occupancy=leaf->second;break;}}
      const size_t cell=static_cast<size_t>(i+uniform.grid.nx*(j+uniform.grid.ny*k));
      check(found&&occupancy==uniform.grid.solid[cell],"flat-feature skip preserves every existing1mm sample occupancy probe (test reference only)");
    }
  }
  const auto water=generateWaterblockMesh(0.02,0.02,0.008,0.004,0.002,0.018,0.002,0.006);
  const auto preparedWater=prepareAdaptiveGeometry(water,samplePolicy);
  check(preparedWater.ok(),"existing procedural Waterblock conforms and prepares");
  if(!preparedWater.ok()&&!preparedWater.diagnostics.empty())std::cerr<<preparedWater.diagnostics[0].message<<'\n';
  auto potPolicy=policy(0.002);potPolicy.maxCellSize=0.008;potPolicy.maxCells=600000;
  const auto preparedPot=prepareAdaptiveGeometry(generateBathPot(),potPolicy);
  check(preparedPot.ok(),"existing procedural BathPot conforms and prepares");
  if(!preparedPot.ok()&&!preparedPot.diagnostics.empty())std::cerr<<preparedPot.diagnostics[0].message<<'\n';
  for(const auto& corrected:{generateBathPot(),generateBathPotMesh(0.04,0.04,0.024,0.006,0.006)}) {
    auto legacy=corrected;
    // Reconstruct the EXACT previous four quad emissions: corrected a,d,c,a,c,b
    // becomes legacy a,b,c,a,c,d. No horizontal face or original diagonal moves.
    const size_t base=legacy.positions.size()-72;
    for(size_t q=0;q<4;++q)std::swap_ranges(legacy.positions.begin()+static_cast<std::ptrdiff_t>(base+q*18+3),
      legacy.positions.begin()+static_cast<std::ptrdiff_t>(base+q*18+6),legacy.positions.begin()+static_cast<std::ptrdiff_t>(base+q*18+15));
    const auto newGrid=voxelize(corrected,0.002),oldGrid=voxelize(legacy,0.002);
    check(newGrid.ok&&oldGrid.ok&&newGrid.grid.solid==oldGrid.grid.solid&&newGrid.solidCount==oldGrid.solidCount&&
          newGrid.grid.origin==oldGrid.grid.origin&&newGrid.grid.nx==oldGrid.grid.nx&&newGrid.grid.ny==oldGrid.grid.ny&&
          newGrid.grid.nz==oldGrid.grid.nz&&newGrid.warnings.size()==oldGrid.warnings.size(),
          "BathPot winding correction leaves exact Uniform voxel input and warning presence unchanged");
    const auto badEmbedded=prepareAdaptiveGeometry(legacy,potPolicy);
    check(!badEmbedded.ok()&&!badEmbedded.diagnostics.empty()&&badEmbedded.diagnostics[0].code==GeometryDiagnosticCode::InconsistentOrientation,
          "legacy embedded pot with inconsistent winding explicitly refuses Adaptive rather than auto-repairing imported geometry");
  }
  const std::vector<GeometrySolid> touching{
    {"plate",box},{"source-component",makeBoxMesh({0.25,0.25,-1},{0.75,0.75,0})}};
  const auto assembly=prepareAdaptiveGeometry(touching,policy());
  check(assembly.ok(),"independent touching source/plate meshes prepare without welding contact surfaces");
  if(!assembly.ok() && !assembly.diagnostics.empty())std::cerr<<assembly.diagnostics[0].message<<'\n';
  if(assembly.ok()) {
    check(assembly.ownerIds==std::vector<std::string>{"plate","source-component"},"stable physical owner IDs carried");
    bool interface=false;
    for(const auto& face:assembly.partition.faces)if(face.b>=0 && assembly.owner[face.a] &&
        assembly.owner[static_cast<size_t>(face.b)] && assembly.owner[face.a]!=assembly.owner[static_cast<size_t>(face.b)]) {
      interface=true;check(face.axis==2 && face.center[2]==0,"cross-owner adjacency lies on actual touching contact plane");
    }
    check(interface && assembly.solidComponents==1,"touching owners share exposed interface and one connected union");
    for(size_t c=0;c<assembly.owner.size();++c)check((assembly.owner[c]!=0)==(assembly.solid[c]!=0),"owner and solid mask agree");
  }
  auto overlapping=touching;overlapping[1].mesh=makeBoxMesh({0.25,0.25,-1},{0.75,0.75,0.125});
  const auto guarded=prepareAdaptiveGeometry(overlapping,policy());
  failed(guarded,GeometryStatus::Unresolved);
  check(!guarded.diagnostics.empty() && guarded.diagnostics[0].code==GeometryDiagnosticCode::BodyBoundsOverlap,
        "positive AABB-overlap unsupported subset diagnosed, not claimed to prove interference");
  const float sharedPlane=1.5f;
  const std::vector<GeometrySolid> translatedContact{
    {"left",makeBoxMesh({1,2,3},{sharedPlane,2.5,3.5})},
    {"right",makeBoxMesh({sharedPlane,2,3},{2,2.5,3.5})}};
  const auto exactTranslated=prepareAdaptiveGeometry(translatedContact,policy());
  check(exactTranslated.ok(),"exact common float32 contact plane remains valid away from world origin");
  auto oneUlpGap=translatedContact;
  oneUlpGap[1].mesh=makeBoxMesh({std::nextafter(sharedPlane,INFINITY),2,3},{2,2.5,3.5});
  const auto gapGuard=prepareAdaptiveGeometry(oneUlpGap,policy());
  failed(gapGuard,GeometryStatus::Unresolved);
  check(!gapGuard.diagnostics.empty() && gapGuard.diagnostics[0].code==GeometryDiagnosticCode::UnresolvedContact,
        "one representable float32 ULP physical gap cannot be bridged by grid-plane quantization tolerance");
  auto oneUlpOverlap=translatedContact;
  oneUlpOverlap[1].mesh=makeBoxMesh({std::nextafter(sharedPlane,-INFINITY),2,3},{2,2.5,3.5});
  const auto overlapGuard=prepareAdaptiveGeometry(oneUlpOverlap,policy());
  failed(overlapGuard,GeometryStatus::Unresolved);
  check(!overlapGuard.diagnostics.empty() && overlapGuard.diagnostics[0].code==GeometryDiagnosticCode::BodyBoundsOverlap,
        "one representable float32 ULP positive interior overlap is refused without tolerance healing");
  cryo::TriangleMesh pyramid;
  const std::array<std::array<float,3>,4> base{{{0.1875f,0.1875f,-1},{0.6875f,0.1875f,-1},
    {0.6875f,0.6875f,-1},{0.1875f,0.6875f,-1}}};
  const std::array<float,3> tip{0.4375f,0.4375f,0};
  triangle(pyramid,base[0],base[3],base[2]);triangle(pyramid,base[0],base[2],base[1]);
  for(size_t i=0;i<4;++i)triangle(pyramid,base[i],base[(i+1)%4],tip);
  const auto pointed=prepareAdaptiveGeometry(std::vector<GeometrySolid>{{"plate",box},{"pointed-component",pyramid}},policy());
  failed(pointed,GeometryStatus::Unresolved);
  check(!pointed.diagnostics.empty()&&pointed.diagnostics[0].code==GeometryDiagnosticCode::UnresolvedContact,
        "pyramid-tip point contact cannot create a false finite-area interface from voxel adjacency");
  const auto partial=prepareAdaptiveGeometry(std::vector<GeometrySolid>{{"plate",box},
    {"partial-component",makeBoxMesh({0.27,0.27,-1},{0.73,0.73,0})}},policy());
  failed(partial,GeometryStatus::Unresolved);
  check(!partial.diagnostics.empty()&&partial.diagnostics[0].code==GeometryDiagnosticCode::UnresolvedContact,
        "nonaligned partial contact coverage refuses until a physical cut-contact adapter is qualified");
  std::vector<GeometrySolid> layers{
    {"plate",makeBoxMesh({0,0,0},{0.008,0.008,0.008})},
    {"body",makeBoxMesh({0.002,0.002,-0.002},{0.006,0.006,0})},
    {"ihs",makeBoxMesh({0.002,0.002,-0.003},{0.006,0.006,-0.002})}};
  auto millimetrePolicy=policy(0.00025);millimetrePolicy.maxCellSize=0.004;millimetrePolicy.maxCells=100000;
  const auto threeLayers=prepareAdaptiveGeometry(layers,millimetrePolicy);
  check(threeLayers.ok(),"8mm plate plus 2mm source and 1mm IHS prepares in padded cubic domain");
  if(!threeLayers.ok() && !threeLayers.diagnostics.empty()) {
    const auto& d=threeLayers.diagnostics[0];std::cerr<<d.message<<" owner="<<d.solidId<<'\n';
    if(d.region)std::cerr<<"region "<<d.region->min[0]<<','<<d.region->min[1]<<','<<d.region->min[2]<<" -> "
      <<d.region->max[0]<<','<<d.region->max[1]<<','<<d.region->max[2]<<'\n';
  }
  if(threeLayers.ok()) {
    std::cout<<"8mm/2mm/1mm assembly: partition cells="<<threeLayers.partition.cells.size()
             <<", active="<<threeLayers.solidCells<<", triangle queries="<<threeLayers.triangleQueries<<'\n';
    std::array<bool,3> owners{};
    for(uint32_t owner:threeLayers.owner)if(owner)owners[owner-1]=true;
    check(owners[0]&&owners[1]&&owners[2],"plate, analytic body and IHS each retain physical owners");
    const auto& domain=threeLayers.partition.domain;
    check(domain.max[0]-domain.min[0]==domain.max[1]-domain.min[1] &&
          domain.max[0]-domain.min[0]==domain.max[2]-domain.min[2],"padded Cartesian root is cubic");
    check(threeLayers.cadBounds.max[2]<domain.max[2],"domain padding is recorded separately from actual CAD bounds");
  }
  // E17 P2 (D-E17-12): the predicates no longer run in long double. A
  // Waterblock rotated by a few milliradians prepared with binary128 (Linux
  // aarch64) and was refused as self-intersecting with x87 (Windows w64devkit)
  // and double (MSVC): at a vertex shared by two non-coplanar triangles the
  // crossing parameter t is exactly 0 or 1, and its rounding exceeded the 4*eps
  // excuse for the shared vertex. No floating format computes t exactly
  // (binary128 and double-double also refused some small rotations), so the
  // excuse is now an exact orientation sign. A rotated faceted cylinder is
  // likewise a valid solid; it may refuse for resolution, never as
  // self-intersecting.
  const auto rotated=[](const cryo::TriangleMesh& mesh,double ax,double ay,double az) {
    cryo::TriangleMesh out=mesh;
    for(size_t i=0;i<mesh.positions.size();i+=3) {
      double x=mesh.positions[i],y=mesh.positions[i+1],z=mesh.positions[i+2];
      double x1=x*std::cos(az)-y*std::sin(az),y1=x*std::sin(az)+y*std::cos(az);x=x1;y=y1;
      double z1=z*std::cos(ay)-x*std::sin(ay);x1=z*std::sin(ay)+x*std::cos(ay);x=x1;z=z1;
      y1=y*std::cos(ax)-z*std::sin(ax);z1=y*std::sin(ax)+z*std::cos(ax);y=y1;z=z1;
      out.positions[i]=static_cast<float>(x);out.positions[i+1]=static_cast<float>(y);out.positions[i+2]=static_cast<float>(z);
    }
    return out;
  };
  auto rotatedPolicy=policy(0.001);rotatedPolicy.maxCellSize=0.008;rotatedPolicy.maxCells=400000;
  const auto tilted=prepareAdaptiveGeometry(rotated(water,1e-3,2e-3,3e-3),rotatedPolicy);
  check(tilted.ok(),"Waterblock rotated by a few milliradians prepares on every platform (no long double predicate)");
  if(!tilted.ok() && !tilted.diagnostics.empty())std::cerr<<"rotated Waterblock: "<<tilted.diagnostics[0].message<<'\n';
  if(tilted.ok() && preparedWater.ok())check(tilted.solidComponents==preparedWater.solidComponents && tilted.enclosedVoidComponents==preparedWater.enclosedVoidComponents &&
                                            tilted.ownerEulerCharacteristic==preparedWater.ownerEulerCharacteristic,"rotated Waterblock keeps the axis-aligned topology");
  cryo::TriangleMesh smallCylinder=cylinder(24);
  for(size_t p=0;p<smallCylinder.positions.size();++p)smallCylinder.positions[p]*=p%3==2?0.006f:0.004f;
  auto cylinderPolicy=policy(0.0005);cylinderPolicy.maxCellSize=0.004;cylinderPolicy.maxCells=400000;
  const auto tiltedCylinder=prepareAdaptiveGeometry(rotated(smallCylinder,0.2,0.1,0.7),cylinderPolicy);
  check(tiltedCylinder.ok() || (!tiltedCylinder.diagnostics.empty() &&
        tiltedCylinder.diagnostics[0].code!=GeometryDiagnosticCode::SelfIntersection && tiltedCylinder.status!=GeometryStatus::Invalid),
        "rotated faceted cylinder is never reported as self-intersecting");
  if(!tiltedCylinder.ok() && !tiltedCylinder.diagnostics.empty())std::cout<<"rotated cylinder: "<<tiltedCylinder.diagnostics[0].message<<'\n';
  {
    // Small rotations about generic axes (E17 P2 review). Each case below was
    // refused as self-intersecting by at least one of binary128 (the old Linux
    // build: 1e-8 and 1e-7 about the first axis, 1e-8 and 1e-7 about the
    // second) or double-double without the exact excuse (1e-7, 1e-6, 1e-5;
    // 1e-8, 1e-6), because t at the shared vertex needs more than 106 bits.
    // The Rodrigues rotation is evaluated in double and rounded to float, the
    // same on every platform with correctly rounded sin and cos at these
    // arguments (|angle| <= 3e-5, where sin x and cos x round to x and 1-x^2/2).
    const auto aboutAxis=[](const cryo::TriangleMesh& mesh,const std::array<double,3>& k,double angle) {
      const double c=std::cos(angle),s=std::sin(angle);cryo::TriangleMesh out=mesh;
      for(size_t i=0;i<mesh.positions.size();i+=3) {
        const std::array<double,3> v{mesh.positions[i],mesh.positions[i+1],mesh.positions[i+2]};
        const std::array<double,3> kxv{k[1]*v[2]-k[2]*v[1],k[2]*v[0]-k[0]*v[2],k[0]*v[1]-k[1]*v[0]};
        const double kv=k[0]*v[0]+k[1]*v[1]+k[2]*v[2];
        for(size_t d=0;d<3;++d)out.positions[i+d]=static_cast<float>(v[d]*c+kxv[d]*s+k[d]*kv*(1-c));
      }
      return out;
    };
    for(const std::array<double,3>& axis:{std::array<double,3>{0.36,-0.48,0.8},std::array<double,3>{-0.6,0.64,0.48}})
      for(double angle:{1e-8,1e-7,1e-6,3e-6,1e-5,3e-5}) {
        const auto turned=prepareAdaptiveGeometry(aboutAxis(water,axis,angle),rotatedPolicy);
        check(turned.ok(),"Waterblock rotated by 1e-8..3e-5 rad about a generic axis prepares (exact shared-vertex excuse)");
        if(!turned.ok() && !turned.diagnostics.empty())std::cerr<<"rotated Waterblock "<<angle<<" rad: "<<turned.diagnostics[0].message<<'\n';
        if(turned.ok() && preparedWater.ok())check(turned.solidComponents==preparedWater.solidComponents &&
            turned.enclosedVoidComponents==preparedWater.enclosedVoidComponents &&
            turned.ownerEulerCharacteristic==preparedWater.ownerEulerCharacteristic,"small-rotation Waterblock keeps the axis-aligned topology");
      }
  }
  {
    // Real self-intersection next to a shared vertex is still refused. A
    // bipyramid has apexes S=(0,0,1), T=(0,0,-1) and a link L0, L1, ...; face
    // 2i is (S, Li, Li+1) and face 2i+1 is (T, Li+1, Li). Face 0 = (S, L0, L1)
    // lies in the plane x+y+z=1.
    //  - L2 pushed through face 0: face 3 = (T, L2, L1) shares only L1 with face
    //    0 and crosses it along a segment starting at L1. The exact excuse
    //    clears the edges incident to L1; the crossing is still found.
    //  - The same with L2 only 2^-20 beyond the plane.
    //  - L2 exactly in the plane: face 2 = (S, L1, L2) is exactly coplanar with
    //    face 0 and folded onto it across their shared edge (exact fold test).
    //  - A fifth link vertex L3 exactly in the plane, inside face 0: face 4 =
    //    (S, L2, L3) shares only S with face 0, and its edge S L3 lies in face
    //    0's plane inside face 0's corner at S.
    const auto bipyramid=[](const std::vector<std::array<float,3>>& link) {
      cryo::TriangleMesh out;const std::array<float,3> s{0,0,1},t{0,0,-1};
      for(size_t i=0;i<link.size();++i){triangle(out,s,link[i],link[(i+1)%link.size()]);triangle(out,t,link[(i+1)%link.size()],link[i]);}
      return out;
    };
    using Link=std::vector<std::array<float,3>>;
    const float tiny=std::ldexp(1.0f,-20);
    const std::array<std::pair<Link,std::vector<size_t>>,4> crossings{{
      {Link{{1,0,0},{0,1,0},{0.6f,-0.05f,0.5f},{0,-1,0}},{0,3}},
      {Link{{1,0,0},{0,1,0},{0.625f,-0.0625f,0.4375f+tiny},{0,-1,0}},{0,3}},
      {Link{{1,0,0},{0,1,0},{0.625f,-0.0625f,0.4375f},{0,-1,0}},{0,2}},
      {Link{{1,0,0},{0,1,0},{-1,0,0},{0.5f,0.25f,0.25f},{0,-1,0}},{0,4}}}};
    for(const auto& [link,pair]:crossings) {
      const auto crossing=prepareAdaptiveGeometry(bipyramid(link),policy());
      check(crossing.status==GeometryStatus::Invalid && !crossing.diagnostics.empty() &&
            crossing.diagnostics[0].code==GeometryDiagnosticCode::SelfIntersection && crossing.diagnostics[0].triangles==pair,
            "triangles crossing beyond their shared vertex or edge are refused as self-intersecting");
    }
    check(prepareAdaptiveGeometry(bipyramid({{1,0,0},{0,1,0},{-1,0,0},{0,-1,0}}),policy()).ok(),"undisturbed bipyramid prepares");
  }
  {
    // DoubleDouble, the predicates' arithmetic: properties that do not depend
    // on any wider type. Its measured error against a 400-bit reference is in
    // docs/design/e17-long-double-audit.md.
    using detail::DoubleDouble;
    const DoubleDouble one(1),tiny(std::ldexp(1.0,-80));
    check(static_cast<double>(((one+tiny)-one)/tiny)==1,"double-double keeps 2^-80 beside 1 exactly");
    const DoubleDouble third=one/3,root=detail::sqrt(DoubleDouble(2));
    check(detail::abs(third*3-one)<=2*DoubleDouble::relativeError && detail::abs(root*root-2)<=8*DoubleDouble::relativeError,
          "double-double division and square root stay within the documented relative error");
    // (1+2^-30)^2 = 1 + 2^-29 + 2^-60: exact as a double-double, not as a double.
    const DoubleDouble square=DoubleDouble(1+std::ldexp(1.0,-30))*(1+std::ldexp(1.0,-30));
    check(square.hi==1+std::ldexp(1.0,-29) && square.lo==std::ldexp(1.0,-60),"double-double products of two doubles are exact");
    check(std::signbit(static_cast<double>(DoubleDouble(-0.0)*DoubleDouble(5))) && !std::signbit(static_cast<double>(DoubleDouble(3)-DoubleDouble(3))) &&
          std::signbit(static_cast<double>(DoubleDouble(-0.0)+DoubleDouble(-0.0))) && !std::signbit(static_cast<double>(detail::abs(DoubleDouble(-0.0)))),
          "double-double zero signs follow IEEE double");
    check(!detail::isfinite(DoubleDouble::infinity()) && DoubleDouble(1e300)<DoubleDouble::infinity() &&
          std::min(DoubleDouble::infinity(),DoubleDouble(2))==DoubleDouble(2),"infinity sentinel compares as IEEE");
  }
  {
    // E17 P5: the filtered predicates decide in double only where a derived
    // bound proves the double-double code decides the same way, so forcing them
    // off must change nothing. Each preparation runs both ways and every field
    // is compared bit for bit, refusals and their diagnostics included. The set
    // reaches every filtered site on both of its paths: tilted and translated
    // CAD, a faceted cylinder, a pot whose nearest normals tie, a box whose cell
    // centres lie on its faces (ambiguous casts) and a multi-body contact.
    const auto translated=[](cryo::TriangleMesh mesh,double x,double y,double z) {
      for(size_t i=0;i<mesh.positions.size();i+=3) {
        mesh.positions[i]=static_cast<float>(mesh.positions[i]+x);mesh.positions[i+1]=static_cast<float>(mesh.positions[i+1]+y);
        mesh.positions[i+2]=static_cast<float>(mesh.positions[i+2]+z);
      }
      return mesh;
    };
    const auto bits=[](double a,double b){return std::memcmp(&a,&b,sizeof a)==0;};
    const auto sameBox=[&](const cryo::conduction::adaptive::Box& a,const cryo::conduction::adaptive::Box& b) {
      for(size_t d=0;d<3;++d)if(!bits(a.min[d],b.min[d]) || !bits(a.max[d],b.max[d]))return false;
      return true;
    };
    const auto identical=[&](const GeometryPreparation& a,const GeometryPreparation& b) {
      if(a.status!=b.status || a.diagnostics.size()!=b.diagnostics.size())return false;
      for(size_t i=0;i<a.diagnostics.size();++i) {
        const auto& x=a.diagnostics[i];const auto& y=b.diagnostics[i];
        if(x.code!=y.code || x.message!=y.message || x.triangles!=y.triangles || x.solidId!=y.solidId ||
           x.region.has_value()!=y.region.has_value() || (x.region && !sameBox(*x.region,*y.region)))return false;
      }
      const auto& p=a.partition;const auto& q=b.partition;
      if(!sameBox(p.domain,q.domain) || p.fingerprint!=q.fingerprint || p.completeDomain!=q.completeDomain ||
         p.cells.size()!=q.cells.size() || p.faces.size()!=q.faces.size())return false;
      for(size_t c=0;c<p.cells.size();++c)
        if(!sameBox(p.cells[c].bounds,q.cells[c].bounds) || p.cells[c].level!=q.cells[c].level ||
           p.cells[c].coordinate!=q.cells[c].coordinate || !bits(p.cells[c].volume,q.cells[c].volume))return false;
      for(size_t f=0;f<p.faces.size();++f) {
        const auto& x=p.faces[f];const auto& y=q.faces[f];
        if(x.a!=y.a || x.b!=y.b || x.axis!=y.axis || x.direction!=y.direction || !bits(x.area,y.area) || !sameBox(x.bounds,y.bounds))return false;
        for(size_t d=0;d<3;++d)if(!bits(x.center[d],y.center[d]))return false;
      }
      if(a.boundaryNormal.size()!=b.boundaryNormal.size())return false;
      for(size_t f=0;f<a.boundaryNormal.size();++f) {
        if(a.boundaryNormal[f].has_value()!=b.boundaryNormal[f].has_value())return false;
        if(a.boundaryNormal[f])for(size_t d=0;d<3;++d)if(!bits((*a.boundaryNormal[f])[d],(*b.boundaryNormal[f])[d]))return false;
      }
      return sameBox(a.cadBounds,b.cadBounds) && a.solid==b.solid && a.owner==b.owner && a.ownerIds==b.ownerIds &&
             a.solidCells==b.solidCells && a.surfaceCells==b.surfaceCells && a.surfaceComponents==b.surfaceComponents &&
             a.solidComponents==b.solidComponents && a.enclosedVoidComponents==b.enclosedVoidComponents &&
             a.triangleQueries==b.triangleQueries && a.normalizedTriangles==b.normalizedTriangles &&
             a.ownerEulerCharacteristic==b.ownerEulerCharacteristic;
    };
    auto cylinderMesh=cylinder(24);
    for(size_t p=0;p<cylinderMesh.positions.size();++p)cylinderMesh.positions[p]*=p%3==2?0.006f:0.004f;
    auto cylinderPolicy=policy(0.0005);cylinderPolicy.maxCellSize=0.004;cylinderPolicy.maxCells=400000;
    auto poolPolicy=policy(0.004);poolPolicy.maxCellSize=0.008;poolPolicy.maxCells=600000;
    // Dyadic cells of 2^-10 m from the CAD minimum: the faces at 10.5 cells pass through cell centres.
    auto onFacePolicy=policy(0x1p-10);onFacePolicy.maxCellSize=0x1p-7;onFacePolicy.maxCells=400000;
    struct Case {const char* name;std::vector<GeometrySolid> solids;cryo::AdaptiveDiscretizationPolicy policy;};
    const std::vector<Case> cases{
      {"tilted box at 12.5 m",{{"plate",translated(rotated(makeBoxMesh({0,0,0},{0.008,0.008,0.008}),1e-5,-2e-5,3e-5),12.5,-6.25,3.125)}},rotatedPolicy},
      {"tilted cylinder",{{"plate",rotated(cylinderMesh,0.2,0.1,0.7)}},cylinderPolicy},
      {"cylinder at 100 m",{{"plate",translated(cylinderMesh,100,-50,25)}},cylinderPolicy},
      {"tilted Waterblock",{{"plate",rotated(water,1e-3,2e-3,3e-3)}},rotatedPolicy},
      {"SamplePlate at 1 m",{{"plate",translated(sample,1,-0.5,0.25)}},samplePolicy},
      {"tilted pool",{{"plate",rotated(generateBathPotMesh(.06,.06,.016,.006,.006),1e-3,-1e-3,2e-3)}},poolPolicy},
      {"cell centres on faces",{{"plate",makeBoxMesh({0,0,0},{10.5f*0x1p-10f,10.5f*0x1p-10f,10.5f*0x1p-10f})}},onFacePolicy},
      {"three layers",layers,millimetrePolicy},
    };
    detail::resetPredicateFilterCounts();
    for(const auto& c:cases) {
      const auto on=prepareAdaptiveGeometry(c.solids,c.policy);
      detail::setPredicateFiltersForTesting(false);
      const auto off=prepareAdaptiveGeometry(c.solids,c.policy);
      detail::setPredicateFiltersForTesting(true);
      check(identical(on,off),"filtered predicates leave every preparation field bit-identical (filters on against forced off)");
      if(!identical(on,off))std::cerr<<"filter identity: "<<c.name<<'\n';
    }
    const auto counts=detail::predicateFilterCounts();
    for(size_t s=0;s<detail::filterSiteCount;++s)
    {
      check(counts.decided[s]>0 && counts.fellBack[s]>0,"every filtered site both decides in double and falls back to double-double");
      if(!(counts.decided[s]>0 && counts.fellBack[s]>0))std::cerr<<"filter site "<<s<<": decided "<<counts.decided[s]<<", fell back "<<counts.fellBack[s]<<'\n';
    }
    detail::setPredicateFiltersForTesting(false);detail::resetPredicateFilterCounts();
    (void)prepareAdaptiveGeometry(box,policy());
    const auto silent=detail::predicateFilterCounts();
    bool none=true;for(size_t s=0;s<detail::filterSiteCount;++s)none=none && silent.decided[s]==0 && silent.fellBack[s]==0;
    check(none,"forced off, no filter runs");
    detail::setPredicateFiltersForTesting(true);
  }
  auto invalid=box;invalid.positions.resize(invalid.positions.size()-9);
  failed(prepareAdaptiveGeometry(invalid,policy()),GeometryStatus::Invalid);
  invalid=box;std::swap_ranges(invalid.positions.begin(),invalid.positions.begin()+3,invalid.positions.begin()+6);
  failed(prepareAdaptiveGeometry(invalid,policy()),GeometryStatus::Invalid);
  invalid=box;invalid.positions[0]=NAN;failed(prepareAdaptiveGeometry(invalid,policy()),GeometryStatus::Invalid);
  invalid=box;std::copy_n(invalid.positions.begin(),3,invalid.positions.begin()+3);
  failed(prepareAdaptiveGeometry(invalid,policy()),GeometryStatus::Invalid);
  invalid=box;append(invalid,makeBoxMesh({0.5,0.5,0.5},{1.5,1.5,1.5}));
  failed(prepareAdaptiveGeometry(invalid,policy()),GeometryStatus::Invalid);
  invalid={};append(invalid,box,true);failed(prepareAdaptiveGeometry(invalid,policy()),GeometryStatus::Invalid);
  auto badPolicy=policy();badPolicy.minCellSize=0;failed(prepareAdaptiveGeometry(box,badPolicy),GeometryStatus::Invalid);
  badPolicy=policy();badPolicy.maxCells=7;failed(prepareAdaptiveGeometry(box,badPolicy),GeometryStatus::BudgetExceeded);
  GeometryPreparationLimits low;low.maxTriangleQueries=1;
  failed(prepareAdaptiveGeometry(box,policy(),{}, {},low),GeometryStatus::BudgetExceeded);
  low={};low.maxTriangles=1;failed(prepareAdaptiveGeometry(box,policy(),{}, {},low),GeometryStatus::BudgetExceeded);
  failed(prepareAdaptiveGeometry(box,policy(),{},[]{return true;}),GeometryStatus::Cancelled);
  int observed=0;const auto counted=prepareAdaptiveGeometry(box,policy(),{},[&]{++observed;return false;});
  check(counted.ok(),"noncancelling execution control preserves preparation");
  int visited=0;failed(prepareAdaptiveGeometry(box,policy(),{},[&]{return ++visited==observed-1;}),GeometryStatus::Cancelled);
  return failures?1:0;
}
