#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
layout(location = 0) out vec3 normal;
layout(location = 1) out vec3 position;
void main() {
    vec4 vertex = meshVerts[gl_VertexIndex];
    vec2 e = unpackSnorm2x16(floatBitsToUint(vertex.w));
    normal = vec3(e, 1. - abs(e.x) - abs(e.y));
    normal.xy -= clamp(-normal.z, 0., 1.) * mix(vec2(-1), vec2(1), greaterThanEqual(normal.xy, vec2(0)));
    normal = norm(normal);
    position = vertex.xyz;
    vec3 p = position - u.eye.xyz;
    float z = dot(p, u.forward.xyz);
    vec2 film =
        vec2(dot(p, u.right.xyz) / dot(u.right.xyz, u.right.xyz), -dot(p, u.up.xyz) / dot(u.up.xyz, u.up.xyz));
    gl_Position = vec4(film - 2. * u.film.xy / vec2(viewport) * z, z - .16, z);
}
