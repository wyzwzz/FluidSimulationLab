#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) in vec3 normal;
layout(location = 1) in vec3 position;
layout(location = 0) out vec4 result;
void main() { result = vec4(norm(normal), length(position - u.eye.xyz)); }
