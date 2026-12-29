// Sparse 8^3 bricks with a one-cell apron on each side. Entries in
// pages.xy are one-based atlas IDs for the previous and current steps.
// z/w hold the previous and new non-empty flags.
#define gasN u.smoke.x
#define brickN u.smoke.y
#define atlasN u.smoke.z
#define gasH (96. / float(gasN))
#define fuelOn ((u.flags.w & 1) != 0)
#define oxygenOn ((u.flags.w & 2) != 0)
#define openTop ((u.flags.w & 4) != 0)
#define sparksOn ((u.flags.w & 8) != 0)
#define multiLight ((u.flags.w & 16) != 0)
#define turbulent ((u.flags.w & 32) != 0)
const vec3 gasOrigin = vec3(0, 0, -16);
int flatten(ivec3 p, int n) { return p.x + n * (p.y + n * p.z); }
ivec3 coord3(int i, int n) { return ivec3(i % n, i / n % n, i / (n * n)); }
int virtualPage(ivec3 c) { return flatten(c / 8, brickN); }
bool validPage(ivec3 p) { return all(greaterThanEqual(p, ivec3(0))) && all(lessThan(p, ivec3(brickN))); }
bool domain(ivec3 c) { return all(greaterThanEqual(c, ivec3(0))) && all(lessThan(c, ivec3(gasN))); }
ivec3 addressOf(ivec3 c) {
    if (!domain(c))
        return ivec3(-1);
    uint slot = pages[virtualPage(c)].y;
    if (slot == 0u)
        return ivec3(-1);
    return coord3(int(slot) - 1, atlasN) * 10 + 1 + (c & 7);
}
vec3 worldPoint(ivec3 c) { return gasOrigin + (vec3(c) + .5) * gasH; }
vec3 atlasUVAt(vec3 p, bool old, int n) {
    vec3 fine = (p - gasOrigin) * (float(n) / 96.);
    if (any(lessThan(fine, vec3(0))) || any(greaterThanEqual(fine, vec3(n))))
        return vec3(-1);
    ivec3 tile = ivec3(fine * .125);
    uvec2 pair = pages[flatten(tile, n / 8)].xy;
    uint slot = old ? pair.x : pair.y;
    if (slot == 0u)
        return vec3(-1);
    vec3 local = fine - vec3(tile * 8);
    return (vec3(coord3(int(slot) - 1, atlasN) * 10 + 1) + local) / float(10 * atlasN);
}
vec3 atlasUV(vec3 p, bool old) { return atlasUVAt(p, old, old && pc.work.y == 0 ? u.features.y : gasN); }
vec4 sampleAtlas(sampler3D field, vec3 p, bool old) {
    vec3 uv = atlasUV(p, old);
    return uv.x < 0. ? vec4(0) : textureLod(field, uv, 0);
}
// The illumination atlas shares scratch storage with the reaction pass.
// At high resolution the smooth incident radiance uses 4^3 samples per
// brick and its own one-texel apron. Extinction stays on the fine grid.
int lightRate() { return (gasN >= 256 || hasWater) ? 2 : 1; }
vec3 lightUV(vec3 uv) {
    if (lightRate() == 1 || uv.x < 0.)
        return uv;
    float n = float(10 * atlasN);
    vec3 texel = uv * n;
    vec3 page = floor(texel * .1);
    return (texel * .5 + page + .5) / n;
}
ivec3 lightAddress(ivec3 a) {
    if (lightRate() == 1 || a.x < 0)
        return a;
    return (a / 10) * 6 + ((a % 10) - 1) / 2 + 1;
}
vec3 incidentLight(vec3 p) {
    vec3 uv = lightUV(atlasUV(p, false));
    return uv.x < 0. ? vec3(0) : textureLod(lightTex, uv, 0).rgb;
}

vec3 fuelCenter() {
    if (sceneID == Torch)
        return vec3(14, 24, 32);
    if (sceneID == Candle)
        return vec3(48, 21.6, 32);
    if (sceneID == Wake)
        return vec3(8, 15, 29);
    if (sceneID == PoolFire || sceneID == OilFire)
        return vec3(48, 4, 32);
    if (sceneID == Boil)
        return vec3(48, 12, 32);
    if (sceneID == Smoke)
        return vec3(48, 3, 32);
    return vec3(48, 9, 32);
}
bool smokeOnly() { return sceneID == Smoke || sceneID == Wake; }
bool woodFire() { return sceneID == Camp || sceneID == Quench || sceneID == Room; }
float gaussian(vec3 d) { return exp(-dot(d, d)); }
float burnerWeight(vec3 p) {
    vec3 d = p - fuelCenter();
    if (sceneID == Candle)
        return gaussian(d / vec3(.95, 1.3, .95));
    if (sceneID == Torch) {
        float s = clamp(d.x, 0., 12.);
        return gaussian((d - vec3(s, .27 * s, 0)) / vec3(3.8, 2.45 + .065 * s, 2.45 + .065 * s));
    }
    if (sceneID == PoolFire || sceneID == OilFire)
        return exp(-sq(max(length(d.xz) - 13., 0.) / 3.) - sq(d.y / 1.7)) *
               (.26 + .46 * noise(vec3(d.xz * .39, elapsed * 3.)));
    if (sceneID == Wake)
        return gaussian(d / vec3(3.7, 5.8, 6.9));
    if (sceneID == Smoke)
        return gaussian(d / vec3(3.1, 2.6, 3.1));
    if (!woodFire() || abs(d.y) > 8. || dot(d.xz, d.xz) > 460.)
        return 0.;
    float weight = .08 * gaussian(d / vec3(9, 3, 9));
    for (int j = 0; j < 9; j++) {
        float angle = float(j) * 2.4;
        vec3 v = d - vec3(cos(angle), .10 * cos(elapsed * 5. + angle), sin(angle)) * (5. + float(j % 3) * 2.8);
        weight += gaussian(v / vec3(2.65, 1.75, 2.35)) * (.55 + .45 * sin(elapsed * (4. + .38 * j) + angle));
    }
    return weight;
}
vec3 blackBody(float kelvin) {
    // Planck radiance at three representative wavelengths, normalized at red.
    float k = clamp(kelvin, 640., 5100.);
    vec3 wavelengths = vec3(650., 550., 450.);
    vec3 c =
        pow(650. / wavelengths, vec3(5.)) * (exp(22135. / k) - 1.) / (exp(14388000. / (wavelengths * k)) - 1.);
    return c * vec3(1., 1.32, 1.08);
}
vec3 incandescence(vec4 g, vec4 chem) {
    if (smokeOnly() || sceneID == Boil)
        return vec3(0);
    float k = 310. + 600. * g.y;
    float light = (.145 * chem.y + .42 * g.x) * smoothstep(630., 1340., k) * min(2., pow(k / 1640., 3.));
    vec3 color = blackBody(k);
    if (sceneID == OilFire || sceneID == Quench) {
        color = blackBody(max(1480., k));
        light += (sceneID == OilFire ? .24 : .056) * chem.y * smoothstep(.7, 1.5, g.y);
    }
    if (sceneID == Torch || sceneID == Candle) {
        bool candle = sceneID == Candle;
        // Limit the blue chemiluminescent core to cool, fuel-rich gas.
        // The luminous outer shell is incandescent soot.
        float core = smoothstep(.45, .98, g.z) * (1. - smoothstep(1.04, 1.91, g.y));
        color = mix(blackBody(max(k, 1620.)), vec3(.019, .28, 1.8), core);
        light += chem.y * (candle ? .38 : .12);
    }
    return color * light * u.volume.z;
}
vec3 detailCurl(vec3 p) {
    if (!turbulent)
        return vec3(0);
    vec3 a = p * .022 + vec3(.019, -.21, .04) * elapsed;
    vec3 b = p * .069 - vec3(.065, .36, .02) * elapsed;
    return textureLod(noiseTex, fract(a), 0).xyz + .49 * textureLod(noiseTex, fract(b), 0).xyz;
}
