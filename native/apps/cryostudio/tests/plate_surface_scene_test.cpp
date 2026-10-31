#include "plate_surface_scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

#include "cryo/plate/viz.hpp"
#include "ui/platelab/slice_heightfield.hpp"

namespace {
int failures=0;
void check(bool condition,const char* message) {
  if (!condition) {++failures;std::fprintf(stderr,"FAIL: %s\n",message);}
}
bool near(double a,double b,double tolerance=1e-6) {return std::abs(a-b)<tolerance;}
using namespace cryostudio;
using namespace cryostudio::ui;
using Vec3=std::array<double,3>;

cryo::PlateSimResult cube(int nx,int ny,int nz,double dx=1) {
  cryo::PlateSimResult result;
  result.ok=true;
  result.grid.nx=nx;result.grid.ny=ny;result.grid.nz=nz;result.grid.dx=dx;
  const auto cells=static_cast<std::size_t>(nx)*static_cast<std::size_t>(ny)*static_cast<std::size_t>(nz);
  result.solid.assign(cells,1);result.T.assign(cells,300);
  return result;
}
bool sameGeometry(const SurfaceScene& a,const SurfaceScene& b) {
  if (a.indices!=b.indices||a.vertices.size()!=b.vertices.size()) return false;
  for (std::size_t i=0;i<a.vertices.size();++i)
    if (a.vertices[i].position!=b.vertices[i].position||a.vertices[i].normal!=b.vertices[i].normal)
      return false;
  return true;
}
bool sameScene(const SurfaceScene& a,const SurfaceScene& b) {
  if (!sameGeometry(a,b)||a.draws.size()!=b.draws.size()||a.clearColor!=b.clearColor||a.ambient!=b.ambient)
    return false;
  for (std::size_t i=0;i<a.vertices.size();++i) if (a.vertices[i].color!=b.vertices[i].color) return false;
  for (std::size_t i=0;i<a.draws.size();++i) {
    const auto& x=a.draws[i];const auto& y=b.draws[i];
    if (x.firstIndex!=y.firstIndex||x.indexCount!=y.indexCount||x.rgba!=y.rgba||
        x.translucent!=y.translucent||x.center!=y.center) return false;
  }
  return true;
}
bool validBuffers(const SurfaceScene& scene) {
  for (const auto i:scene.indices) if (i>=scene.vertices.size()) return false;
  for (const auto& draw:scene.draws)
    if (draw.indexCount%3||static_cast<std::size_t>(draw.firstIndex)+draw.indexCount>scene.indices.size())
      return false;
  for (const auto& v:scene.vertices) {
    for (float x:v.position) if (!std::isfinite(x)) return false;
    for (float x:v.normal) if (!std::isfinite(x)) return false;
    for (float x:v.color) if (!std::isfinite(x)||x<0||x>1) return false;
  }
  return true;
}

void exposedFacesAndBounds() {
  auto result=cube(1,1,1,0.01);result.grid.origin={0.123,-0.456,0.789};
  const auto scene=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature);
  check(scene.vertices.size()==24&&scene.indices.size()==36&&scene.draws.size()==1,
        "one solid voxel emits six indexed quads in one opaque batch");
  check(!scene.draws[0].translucent&&scene.draws[0].indexCount==36&&validBuffers(scene),
        "voxel draw is opaque and its indices/attributes are valid");
  std::array<int,6> normalCounts{};
  for (const auto& vertex:scene.vertices) {
    for (int a=0;a<3;++a)
      check(vertex.position[a]>=result.grid.origin[a]-1e-7&&
            vertex.position[a]<=result.grid.origin[a]+0.01+1e-7,
            "voxel vertices preserve the world SI grid bounds");
    for (int dir=0;dir<6;++dir)
      if (vertex.normal[dir/2]==(dir%2?1.0f:-1.0f)) ++normalCounts[static_cast<std::size_t>(dir)];
  }
  check(std::all_of(normalCounts.begin(),normalCounts.end(),[](int n){return n==4;}),
        "every exposed face carries its outward axis normal");
  for (std::size_t i=0;i+2<scene.indices.size();i+=3) {
    const auto& a=scene.vertices[scene.indices[i]];
    const auto& b=scene.vertices[scene.indices[i+1]];
    const auto& c=scene.vertices[scene.indices[i+2]];
    const Vec3 u{b.position[0]-a.position[0],b.position[1]-a.position[1],b.position[2]-a.position[2]};
    const Vec3 v{c.position[0]-a.position[0],c.position[1]-a.position[1],c.position[2]-a.position[2]};
    const Vec3 cross{u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0]};
    check(cross[0]*a.normal[0]+cross[1]*a.normal[1]+cross[2]*a.normal[2]>0,
          "triangle winding agrees with the outward face normal");
  }
  result=cube(2,1,1);
  const auto adjacent=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature);
  check(adjacent.indices.size()==10*6,"adjacent solid cells omit their shared interior face");
  result=cube(60,60,8,0.001);
  const auto dense=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature);
  check(dense.vertices.size()==9120*4&&dense.draws.size()==1,
        "dense sample-sized plate uploads only its shell, without per-voxel draw calls");
}

void cutsAndVoids() {
  auto result=cube(3,3,3);
  result.T[13]=320;
  const auto full=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature);
  const auto cut=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature,2);
  check(full.indices.size()==54*6&&cut.indices.size()==42*6,
        "cutoff reconstructs the shell of the retained solid");
  bool interiorCutFace=false;
  for (std::size_t q=0;q+3<cut.vertices.size();q+=4) {
    bool match=true;
    for (std::size_t c=0;c<4;++c) {
      const auto& v=cut.vertices[q+c];
      match&=v.normal==std::array<float,3>{0,0,1}&&v.position[2]==2&&
          v.position[0]>=1&&v.position[0]<=2&&v.position[1]>=1&&v.position[1]<=2;
    }
    interiorCutFace|=match;
  }
  check(interiorCutFace,"newly exposed center cut face is actual geometry, not an unpainted interior cell");
  check(buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature,0).indices.size()==30*6,
        "zero cutoff retains one layer, matching the existing view convention");
  check(sameScene(full,buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature,99)),
        "cutoff beyond the grid is exactly the uncut scene");
  result.solid[13]=0;
  check(buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature).indices.size()==60*6,
        "an enclosed void contributes its six real cavity faces");
  result=cube(2,1,2);result.T={300,350,400,500};
  const auto coloredCut=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature,1);
  const auto expected=cryo::plate::viz::tempColor(0.25);
  check(std::any_of(coloredCut.vertices.begin(),coloredCut.vertices.end(),[&](const auto& v) {
          return near(v.color[0],expected[0])&&near(v.color[1],expected[1])&&near(v.color[2],expected[2]);
        }),"cutoff colors keep the whole-result legend range rather than rescaling the visible cells");
}

void colorsAndSceneStability() {
  auto result=cube(2,1,1);result.T={300,400};
  const auto original=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature);
  bool blue=false,red=false;
  for (const auto& vertex:original.vertices) {
    blue|=vertex.color==std::array<float,3>{0,0,1};
    red|=vertex.color==std::array<float,3>{1,0,0};
  }
  check(blue&&red,"thermal vertices use the existing unlit blue-to-red temperature ramp");
  auto next=result;next.T={400,400};
  const auto changed=buildPlateSurfaceScene(&next,{},PlateSurfaceMode::Temperature);
  check(sameGeometry(original,changed)&&!sameScene(original,changed),
        "a new result refreshes temperatures while retaining exact physical geometry");
  const auto camera=makeOrbitCamera({1,0.5,0.5},2,1920,1080,120,-33);
  (void)camera;
  check(sameScene(original,buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature)),
        "camera changes cannot enter the scene extraction contract or reorder its buffers");
  result.T={std::numeric_limits<float>::quiet_NaN()};
  const auto invalidTemperatures=buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature);
  check(sameGeometry(original,invalidTemperatures)&&validBuffers(invalidTemperatures)&&
        std::all_of(invalidTemperatures.vertices.begin(),invalidTemperatures.vertices.end(),
                    [](const auto& v){return v.color==std::array<float,3>{0.35f,0.35f,0.4f};}),
        "missing and nonfinite temperatures keep solid geometry with the existing gray fallback");
  result.grid.dx=std::numeric_limits<double>::infinity();
  check(buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature).vertices.empty(),
        "nonfinite grid spacing cannot enter GPU positions");
  result=cube(2,1,1);result.solid.pop_back();
  check(buildPlateSurfaceScene(&result,{},PlateSurfaceMode::Temperature).vertices.empty(),
        "truncated solid masks are refused without out-of-range reads");
}

void cadAppearance() {
  const std::vector<float> triangle{0,0,0,0.01f,0,0,0,0.02f,0};
  const std::vector<CadSurfaceRef> cad{{&triangle,false},{&triangle,true},
      {&triangle,true,std::array<float,4>{0.8f,0.2f,0.1f,0.7f}}};
  const auto preview=buildPlateSurfaceScene(nullptr,cad,PlateSurfaceMode::CadPreview);
  check(preview.vertices.size()==9&&preview.indices.size()==9&&preview.draws.size()==3&&validBuffers(preview),
        "CAD surfaces become persistent batches without a solve or camera");
  check(near(preview.draws[0].rgba[3],0.55)&&near(preview.draws[1].rgba[3],0.12)&&
        preview.draws[2].rgba==std::array<float,4>{0.8f,0.2f,0.1f,0.7f},
        "visible opacity, hidden ghosts and overriding source-body tint are preserved");
  check(near(preview.draws[0].center[0],0.005)&&near(preview.draws[0].center[1],0.01),
        "CAD batch center is a stable world-space sorting anchor");
  auto result=cube(1,1,1);
  const auto overlay=buildPlateSurfaceScene(&result,cad,PlateSurfaceMode::TemperatureWithCad);
  check(overlay.draws.size()==4&&!overlay.draws[0].translucent&&overlay.draws[1].translucent&&
        overlay.indices.size()==36+9,
        "CAD overlays follow the opaque thermal field and keep independent alpha batches");
  check(buildPlateSurfaceScene(&result,cad,PlateSurfaceMode::Temperature).draws.size()==1,
        "plain temperature mode omits CAD overlays");
  auto invalid=triangle;
  invalid.insert(invalid.end(),{0,0,0,0,0,0,0,0,0});
  invalid.insert(invalid.end(),{0,0,0,std::numeric_limits<float>::quiet_NaN(),0,0,0,1,0});
  invalid.push_back(1);
  const auto safe=buildPlateSurfaceScene(nullptr,{{&invalid,false},{nullptr,false}},PlateSurfaceMode::CadPreview);
  check(safe.indices.size()==3&&validBuffers(safe),
        "degenerate/nonfinite CAD triangles, trailing data and null surfaces do not poison the scene");
}

void heightfieldGeometry() {
  PlateSliceData slice;slice.cols=slice.rows=2;slice.values={300,310,320,330};
  const auto mesh=buildSliceHeightfield(slice,kHeightfieldMaxQuads,kHeightfieldPlateauFrac);
  const auto scene=buildPlateHeightfieldScene(mesh,std::array<double,2>{300,360});
  check(scene.vertices.size()==4&&scene.indices.size()==6&&scene.draws.size()==1&&validBuffers(scene),
        "heightfield emits an indexed quad in one persistent opaque draw");
  const auto expected=cryo::plate::viz::tempColor((315.0-300)/60);
  check(near(scene.vertices[0].color[0],expected[0])&&near(scene.vertices[0].color[1],expected[1])&&
        near(scene.vertices[0].color[2],expected[2]),
        "heightfield flat colors use mean temperature and whole-result legend range");
  const auto first=heightfieldVertex(mesh,0,0);
  check(near(scene.vertices[0].position[0],first[0])&&near(scene.vertices[0].position[1],first[1])&&
        near(scene.vertices[0].position[2],first[2]),
        "GPU relief preserves the existing normalized heightfield geometry");
  slice.values[1]=std::numeric_limits<float>::quiet_NaN();
  const auto withVoid=buildSliceHeightfield(slice,kHeightfieldMaxQuads,kHeightfieldPlateauFrac);
  check(buildPlateHeightfieldScene(withVoid,std::nullopt).vertices.empty(),
        "a nonfinite heightfield corner leaves a real hole instead of inventing a bridge");
  auto truncated=mesh;truncated.temps.resize(1);
  check(buildPlateHeightfieldScene(truncated,std::nullopt).vertices.empty(),
        "invalid heightfield buffers do not read beyond the sample array");
}
}  // namespace

int main() {
  exposedFacesAndBounds();cutsAndVoids();colorsAndSceneStability();cadAppearance();heightfieldGeometry();

  {
    cryo::PlateSimResult adaptive;adaptive.ok=true;
    auto field=std::make_shared<cryo::AdaptivePlateField>();
    field->domainMin={0,0,0};field->domainMax={2,1,1};
    field->cells={{{0,0,0},{1,1,1},280,{},false,""},{{1,0,0},{2,1,1},320,{},false,"die"}};
    cryo::AdaptivePlatePatch left;left.a=0;left.axis=0;left.direction=-1;
    left.min={0,0,0};left.max={0,1,1};left.area=1;left.traceA=280;
    auto right=left;right.a=1;right.direction=1;right.min={2,0,0};right.max={2,1,1};right.traceA=320;
    auto contact=left;contact.b=1;contact.direction=1;contact.min={1,0,0};contact.max={1,1,1};
    contact.kind=cryo::AdaptivePatchKind::Contact;
    field->patches={left,contact,right};adaptive.adaptive=field;
    const auto scene=buildPlateSurfaceScene(&adaptive,{},PlateSurfaceMode::Temperature);
    check(scene.vertices.size()==8 && scene.indices.size()==12,
          "adaptive surface uses exact exterior patches and omits the internal contact");
    check(scene.vertices.front().position[0]==0 && scene.vertices.back().position[0]==2 &&
          scene.vertices.front().normal[0]==-1 && scene.vertices.back().normal[0]==1,
          "adaptive patch geometry and outward orientation remain physical, without a uniform grid");
  }
  return failures?1:0;
}
