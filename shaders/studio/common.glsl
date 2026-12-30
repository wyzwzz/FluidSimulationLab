#ifdef RAY_QUERY
#extension GL_EXT_ray_query : require
layout(binding = 120) uniform accelerationStructureEXT worldAS;
#endif
struct Diffuse {
    vec4 pos, vel, attr;
};
struct Particle {
    vec4 pos, vel, cx, cy, cz;
};
struct Body {
    vec4 center, velocity, quaternion, spin, halfSize;
};
struct Triangle {
    vec4 a, b, c, na, nb, nc, uv;
};
struct Node {
    vec4 lo, hi;
};
struct Material {
    vec4 base, params, atlas;
};
layout(std140, binding = 0) uniform Config {
#define V4(name) vec4 name;
#define I4(name) ivec4 name;
#include "params.inc"
#undef V4
#undef I4
} u;
layout(push_constant) uniform Kernel {
    ivec4 work;
    vec4 dt;
} pc;
// Compute builds the mesh. Raster stages only consume it and do not
// require vertexPipelineStoresAndAtomics or fragmentStoresAndAtomics.
#if defined(GL_VERTEX_SHADER) || defined(GL_FRAGMENT_SHADER)
#define STORAGE_ACCESS readonly
#else
#define STORAGE_ACCESS
#endif
#define IMG2(i, n, f, x, y) layout(binding = i, f) STORAGE_ACCESS uniform image2D n;
#define IMG3(i, n, f, x, y, z) layout(binding = i, f) STORAGE_ACCESS uniform image3D n;
#define BUF(i, n, t, bytes)                                                                                    \
    layout(binding = i, std430) STORAGE_ACCESS buffer Block_##n { t n[]; };
#define SAMP2(i, n, src) layout(binding = i) uniform sampler2D n;
#define SAMP3(i, n, src) layout(binding = i) uniform sampler3D n;
#include "slots.inc"
#undef STORAGE_ACCESS
#undef IMG2
#undef IMG3
#undef BUF
#undef SAMP2
#undef SAMP3
#define SCENE(i, id, key, title, e, w, g, h, y, p, d) const int id = i;
#include "catalog.inc"
#undef SCENE

#define WORD(name, index) const int name = index;
#include "counters.inc"
#undef WORD
const float PI = 3.14159265359;
const vec3 HALF = vec3(.5);
const vec3 TANK = vec3(96, 80, 64);
const ivec3 X = ivec3(1, 0, 0), Y = ivec3(0, 1, 0), Z = ivec3(0, 0, 1);
#define sceneID u.scene.x
#define envID u.scene.y
#define frameIndex u.sizes.z
#define L u.grid.xyz
#define dx u.water.x
#define duration pc.dt.x
#define elapsed u.film.z
#define viewport u.sizes.xy
#define hasWater (u.scene.z != 0)
#define hasGas (u.scene.w != 0)
float sat(float x) { return clamp(x, 0., 1.); }
float sq(float a) { return a * a; }
float lum(vec3 c) { return dot(c, vec3(.2126, .7152, .0722)); }
bool enabled(int bit) { return (u.features.x & bit) != 0; }
vec3 norm(vec3 v) { return v * inversesqrt(max(dot(v, v), 1e-12)); }
vec3 rcp(vec3 v) { return mix(vec3(-1), vec3(1), greaterThanEqual(v, vec3(0))) / max(abs(v), vec3(1e-8)); }
vec2 boxHit(vec3 o, vec3 d, vec3 lo, vec3 hi) {
    vec3 a = (lo - o) * rcp(d), b = (hi - o) * rcp(d);
    vec3 m = min(a, b), n = max(a, b);
    return vec2(max(max(m.x, m.y), m.z), min(min(n.x, n.y), n.z));
}
float hash(float p) {
    p = fract(p * .1031);
    p *= p + 33.33;
    p *= p + p;
    return fract(p);
}
float hash3(vec3 p) {
    p = fract(p * .1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3. - 2. * f);
    vec4 k = vec4(0, 1, 157, 158) + i.x + 157. * i.y + 113. * i.z;
    vec4 a = fract(k * .1031), b = fract((k + 113.) * .1031);
    a *= a + 33.33;
    b *= b + 33.33;
    vec4 v = mix(fract(2. * a * a), fract(2. * b * b), f.z);
    return mix(mix(v.x, v.y, f.x), mix(v.z, v.w, f.x), f.y);
}
vec4 blue(ivec2 p) {
    return fract(imageLoad(blueMap, p & 127) +
                 float(frameIndex % 256) * vec4(.61803399, .41421356, .75487766, .5698403));
}
vec3 rayAt(vec2 uv) {
    vec2 q = uv * 2. - 1.;
    return norm(u.forward.xyz + q.x * u.right.xyz - q.y * u.up.xyz);
}
vec3 primary(ivec2 p) { return rayAt((vec2(p) + .5 + u.film.xy) / vec2(viewport)); }
vec2 projectPoint(vec3 v, vec3 f, vec3 r, vec3 t) {
    return .5 + .5 * vec2(dot(v, r) / dot(r, r), -dot(v, t) / dot(t, t)) / max(.001, dot(v, f));
}
vec2 screenUV(vec3 world) { return projectPoint(world - u.eye.xyz, u.forward.xyz, u.right.xyz, u.up.xyz); }
vec3 sky(vec3 d) {
    vec2 uv = vec2(.5 + atan(d.z, d.x + .000001) / (2. * PI), acos(clamp(d.y, -1., 1.)) / PI);
    return textureLod(skyTex, uv, 0).rgb;
}
