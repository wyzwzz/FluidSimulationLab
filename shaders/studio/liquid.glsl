#include "solid.glsl"
const int tileCapacity = STUDIO_TILE_CAPACITY;
int tileID(ivec3 c) { return c.x + (L.x / 4) * (c.y + (L.y / 4) * c.z); }
int cellCount() { return L.x * L.y * L.z; }
float restMass() { return 8. * dx * dx * dx; }
vec3 quadratic(vec3 d) {
    vec3 a = abs(d);
    return mix(.75 - a * a, .5 * (1.5 - a) * (1.5 - a), greaterThan(a, vec3(.5)));
}
vec3 staggered(sampler3D tex, vec3 p) {
    return clamp(p / dx, vec3(0), vec3(1)) * vec3(textureLod(tex, (p - .5 * dx * X) / TANK, 0).x,
                                                  textureLod(tex, (p - .5 * dx * Y) / TANK, 0).y,
                                                  textureLod(tex, (p - .5 * dx * Z) / TANK, 0).z);
}
float density(ivec3 c) { return imageLoad(rawMAC, clamp(c, ivec3(0), L - 1)).w; }
float fieldTemp(ivec3 c) { return imageLoad(fluidData, clamp(c, ivec3(0), L - 1)).y; }
float fillAt(vec3 p) { return textureLod(rawTex, p / TANK, 0).w; }
vec3 linearForce(ivec3 c) { return imageLoad(rawMAC, clamp(c, ivec3(0), L - 1)).xyz; }
vec3 waterNormal(ivec3 c) {
    vec3 grad =
        vec3(density(c - X) - density(c + X), density(c - Y) - density(c + Y), density(c - Z) - density(c + Z));
    return grad / max(.025, length(grad));
}
vec3 faceVelocity(ivec3 c) { return validCell(c) ? imageLoad(forceMAC, c).xyz : vec3(0); }
float solidSpeed(ivec3 c, int axis) {
    vec3 p = cellPosition(c);
    p[axis] += .5 * dx;
    if (activeBody() && bodyDistance(p, obstacles[0]) < dx)
        return bodyFlow(p, obstacles[0])[axis];
    return 0.;
}
vec3 boundaries(ivec3 c, vec3 v) {
    bool self = liquidSolid(c) < 0.;
    for (int j = 0; j < 3; j++) {
        ivec3 b = c;
        b[j]++;
        if (b[j] >= L[j])
            v[j] = 0.;
        else if (self || liquidSolid(b) < 0.)
            v[j] = solidSpeed(c, j);
    }
    return v;
}
void collide(inout vec3 p, inout vec3 v, float radius, float mass) {
    for (int k = 0; k < 3; k++) {
        if (p[k] < radius || p[k] > TANK[k] - radius) {
            float normal = p[k] < radius ? 1. : -1.;
            v[k] -= min(0., normal * v[k]) * normal * 1.04;
            p[k] = clamp(p[k], radius, TANK[k] - radius);
        }
    }
    float d = sceneSDF(p);
    if (d < radius) {
        vec3 n = sceneGradient(p);
        bool moving = activeBody() && bodyDistance(p, obstacles[0]) < radius + .01;
        vec3 wall = vec3(0);
        if (moving) {
            n = bodyNormal(p, obstacles[0]);
            wall = bodyFlow(p, obstacles[0]);
        }
        if (dot(n, n) < .1)
            n = vec3(0, 1, 0);
        vec3 relative = v - wall;
        vec3 dv = -1.04 * min(dot(relative, n), 0.) * n;
        dv -= .025 * (relative - dot(relative, n) * n);
        v += dv;
        if (moving)
            bodyImpulse(p, -dv * mass);
        p = clamp(p + (radius - d) * n, vec3(radius), TANK - radius);
    }
}
float particleSeed(uint i) {
    i ^= i >> 16;
    i *= 0x7feb352du;
    i ^= i >> 15;
    i *= 0x846ca68bu;
    i ^= i >> 16;
    return float(i >> 8) * (1. / 16777216.);
}
vec3 randomVector(uint id) {
    return vec3(particleSeed(id), particleSeed(id + 54326u), particleSeed(id + 754571u));
}
Particle createParticle(vec3 p, vec3 v, float mass, float heat) {
    Particle s;
    s.pos = vec4(p, mass);
    s.vel = vec4(v, heat);
    s.cx = s.cy = s.cz = vec4(0);
    return s;
}
float particleMass() { return 1048576. / float(u.grid.w); }
bool continuous() {
    return sceneID == Falls || sceneID == Tap || sceneID == Pour || sceneID == River || sceneID == Wheel ||
           sceneID == Quench;
}
