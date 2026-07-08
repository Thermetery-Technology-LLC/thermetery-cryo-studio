// ============================================================================================
// workshop_lambert.frag — N8 V1 Lambert shading (workshop_renderer.hpp contract). Linear
// Lambert: shade = ambient + (1 - ambient) * max(0, dot(n, -lightDir)); ambient 0.55 folds
// the web fill light into the ambient term (recorded deviation per the contract). Color =
// vertexColor * instanceRGBA * shade, alpha straight from the instance.
// ============================================================================================
#version 450

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec4 vColor;

layout(set = 0, binding = 0) uniform SceneUbo {
  mat4 viewProj;
  vec4 lightDir;
  vec4 params;
} ubo;

layout(location = 0) out vec4 outColor;

void main() {
  vec3 n = normalize(vNormal);
  float ambient = ubo.params.x;
  float shade = ambient + (1.0 - ambient) * max(0.0, dot(n, -ubo.lightDir.xyz));
  outColor = vec4(vColor.rgb * shade, vColor.a);
}
