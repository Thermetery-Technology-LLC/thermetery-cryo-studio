// ============================================================================================
// workshop_lambert.vert — N8 V1 instanced-Lambert vertex stage (workshop_renderer.hpp
// contract). Per-vertex pos/normal/color; per-instance column-major mat4 model (locations
// 3-6) + rgba (location 7). UBO set0 binding0 carries the Vulkan-adapted viewProj (the depth
// [0,1] fixup is premultiplied on the CPU; the Y flip is the pipeline's negative-viewport
// trick — the shader sees plain three.js-style matrices otherwise).
//
// Normals transform by mat3(model): the workshop doctrine guarantees unit-scale rigid part
// transforms (vec_math contract — decompose is total but the scene only composes scale 1),
// so the inverse-transpose collapses to the rotation itself.
// ============================================================================================
#version 450

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec4 inModel0;
layout(location = 4) in vec4 inModel1;
layout(location = 5) in vec4 inModel2;
layout(location = 6) in vec4 inModel3;
layout(location = 7) in vec4 inRgba;

layout(set = 0, binding = 0) uniform SceneUbo {
  mat4 viewProj;   // fixup * projection * view (f32 at the buffer boundary)
  vec4 lightDir;   // normalized key-light direction (light -> scene), w unused
  vec4 params;     // x = ambient (0.55, fill folded in); yzw reserved
} ubo;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec4 vColor;

void main() {
  mat4 model = mat4(inModel0, inModel1, inModel2, inModel3);
  gl_Position = ubo.viewProj * (model * vec4(inPos, 1.0));
  vNormal = mat3(model) * inNormal;
  vColor = vec4(inColor, 1.0) * inRgba;  // vertexColor × instanceRGBA; alpha from instance
}
