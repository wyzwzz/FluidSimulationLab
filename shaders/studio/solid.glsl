#ifndef STUDIO_SOLID
#define STUDIO_SOLID
bool activeBody() { return sceneID == Crate || sceneID == Wheel; }
vec3 rotateQ(vec4 q, vec3 p) { return p + 2. * cross(q.xyz, cross(q.xyz, p) + q.w * p); }
vec4 multiplyQ(vec4 a, vec4 b) {
    return vec4(a.w * b.xyz + b.w * a.xyz + cross(a.xyz, b.xyz), a.w * b.w - dot(a.xyz, b.xyz));
}
float boxDistance(vec3 p, vec3 halfSize) {
    vec3 q = abs(p) - halfSize;
    return length(max(q, 0.)) + min(0., max(max(q.x, q.y), q.z));
}
vec3 bodyLocal(vec3 p, Body b) { return rotateQ(vec4(-b.quaternion.xyz, b.quaternion.w), p - b.center.xyz); }
float bodyDistance(vec3 p, Body b) {
    vec3 q = bodyLocal(p, b);
    if (sceneID == Wheel) {
        float d = max(length(q.xy) - 2.7, abs(q.z) - 22.);
        d = min(d, boxDistance(q, vec3(17, 1, 10)));
        d = min(d, boxDistance(q, vec3(1, 17, 10)));
        return d;
    }
    return boxDistance(q, b.halfSize.xyz);
}
vec3 bodyNormal(vec3 p, Body b) {
    const float h = .06;
    float d = bodyDistance(p, b);
    return norm(vec3(bodyDistance(p + h * X, b), bodyDistance(p + h * Y, b), bodyDistance(p + h * Z, b)) - d);
}
vec3 bodyFlow(vec3 p, Body b) { return b.velocity.xyz + cross(b.spin.xyz, p - b.center.xyz); }
float sceneSDF(vec3 p) {
    float d = textureLod(solidTex, p / TANK, 0).x;
    if (activeBody())
        d = min(d, bodyDistance(p, obstacles[0]));
    return d;
}
vec3 sceneGradient(vec3 p) {
    float e = .5 * dx;
    return norm(vec3(sceneSDF(p + X * e) - sceneSDF(p - X * e), sceneSDF(p + Y * e) - sceneSDF(p - Y * e),
                     sceneSDF(p + Z * e) - sceneSDF(p - Z * e)));
}
int linearCell(ivec3 c) { return c.x + L.x * (c.y + L.y * c.z); }
bool validCell(ivec3 c) { return all(greaterThanEqual(c, ivec3(0))) && all(lessThan(c, L)); }
vec3 cellPosition(ivec3 c) { return (vec3(c) + .5) * dx; }
float staticDistance(ivec3 c) { return imageLoad(solidField, clamp(c, ivec3(0), L - 1)).x; }
float liquidSolid(ivec3 c) {
    float d = staticDistance(c);
    if (activeBody())
        d = min(d, bodyDistance(cellPosition(c), obstacles[0]));
    return d;
}
void bodyImpulse(vec3 p, vec3 impulse) {
    vec3 torque = cross(p - obstacles[0].center.xyz, impulse);
    for (int j = 0; j < 3; j++) {
        atomicAdd(transactions[j], int(round(impulse[j] * 128.)));
        atomicAdd(transactions[3 + j], int(round(torque[j] * 8.)));
    }
}
#endif
