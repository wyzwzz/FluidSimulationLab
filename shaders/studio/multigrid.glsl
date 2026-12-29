// Cell-centred pressure in velocity units. rhs = divergence, signed
// distance estimate, occupancy (solid = -1, air = 0, liquid = 1), raw div.
vec4 rhsAt(ivec3 c, int level) {
    if (any(lessThan(c, ivec3(0))) || any(greaterThanEqual(c, L >> level)))
        return vec4(0, 0, -1, 0);
    if (level == 0)
        return imageLoad(rhs0, c);
    if (level == 1)
        return imageLoad(rhs1, c);
    return imageLoad(rhs2, c);
}
float pressureAt(ivec3 c, int level, bool alt) {
    c = clamp(c, ivec3(0), (L >> level) - 1);
    if (level == 0)
        return alt ? imageLoad(temp0, c).x : imageLoad(p0, c).x;
    if (level == 1)
        return alt ? imageLoad(temp1, c).x : imageLoad(p1, c).x;
    return alt ? imageLoad(temp2, c).x : imageLoad(p2, c).x;
}
void setPressure(ivec3 c, int level, bool alt, float value) {
    vec4 v = vec4(value);
    if (level == 0) {
        if (alt)
            imageStore(temp0, c, v);
        else
            imageStore(p0, c, v);
    }
    if (level == 1) {
        if (alt)
            imageStore(temp1, c, v);
        else
            imageStore(p1, c, v);
    }
    if (level == 2) {
        if (alt)
            imageStore(temp2, c, v);
        else
            imageStore(p2, c, v);
    }
}
float airFactor(float insidePhi, float outsidePhi) {
    return 1. + min(3., max(0., outsidePhi) / max(.1, -insidePhi));
}
vec2 stencil(ivec3 c, int level, bool alt, float phi) {
    float sum = 0., degree = 0.;
    for (int i = 0; i < 6; i++) {
        ivec3 d = c;
        d[i / 2] += 1 - 2 * (i % 2);
        vec4 b = rhsAt(d, level);
        if (b.z > .5) {
            sum += pressureAt(d, level, alt);
            degree += 1.;
        } else if (b.z == 0.)
            degree += airFactor(phi, b.y);
    }
    return vec2(sum, max(1., degree));
}
void solve(ivec3 c, int l, bool alt) {
    vec4 r = rhsAt(c, l);
    float pressure = 0.;
    if (r.z > 0.) {
        vec2 A = stencil(c, l, alt, r.y);
        pressure = mix(pressureAt(c, l, alt), (A.x - r.x) / A.y, .82);
    }
    setPressure(c, l, !alt, pressure);
}
void restrictResidual(ivec3 c, int l) {
    float sum = 0., count = 0., solid = 0.;
    for (int k = 0; k < 8; k++) {
        ivec3 d = c * 2 + (ivec3(k, k >> 1, k >> 2) & 1);
        vec4 r = rhsAt(d, l - 1);
        if (r.z < 0.)
            solid++;
        if (r.z <= 0.)
            continue;
        vec2 A = stencil(d, l - 1, false, r.y);
        sum += r.x - (A.x - A.y * pressureAt(d, l - 1, false));
        count++;
    }
    // Restrict over the entire parent volume. Treat thin/disconnected
    // fragments on fine levels only, never bridge across air gaps.
    bool bulk = count >= 4. && count + solid >= 6.;
    vec4 restricted = vec4(bulk ? .5 * sum : 0., bulk ? -.5 : .5, bulk ? 1. : solid >= 6. ? -1. : 0., 0);
    if (l == 1)
        imageStore(rhs1, c, restricted);
    else
        imageStore(rhs2, c, restricted);
    setPressure(c, l, false, 0.);
}
void prolong(ivec3 c, int l) {
    if (rhsAt(c, l).z <= 0.)
        return;
    vec3 uv = (vec3(c) + .5) / vec3(L >> l);
    float corr = l == 0 ? textureLod(pTex1, uv, 0).x : textureLod(pTex2, uv, 0).x;
    setPressure(c, l, false, pressureAt(c, l, false) + .62 * corr);
}
vec3 pressureGradient(ivec3 c) {
    vec4 a = rhsAt(c, 0);
    float p = pressureAt(c, 0, false);
    vec3 grad = vec3(0);
    for (int j = 0; j < 3; j++) {
        ivec3 b = c;
        b[j]++;
        vec4 r = rhsAt(b, 0);
        float q = pressureAt(b, 0, false);
        if (a.z > 0. && r.z > 0.)
            grad[j] = q - p;
        if (a.z > 0. && r.z == 0.)
            grad[j] = -p * airFactor(a.y, r.y);
        if (a.z == 0. && r.z > 0.)
            grad[j] = q * airFactor(r.y, a.y);
    }
    return grad;
}
