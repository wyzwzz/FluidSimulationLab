#include "solid.glsl"
struct Hit {
    float t;
    int index;
    vec2 bary;
};
#ifndef RAY_QUERY
bool intersect(in Triangle t, vec3 o, vec3 d, inout Hit h, int id) {
    vec3 a = t.b.xyz - t.a.xyz, b = t.c.xyz - t.a.xyz;
    vec3 crossB = cross(d, b);
    float det = dot(a, crossB);
    if (abs(det) < 1e-7)
        return false;
    vec3 s = o - t.a.xyz;
    float x = dot(s, crossB) / det;
    if (x < 0. || x > 1.)
        return false;
    vec3 q = cross(s, a);
    float y = dot(d, q) / det;
    if (y < 0. || x + y > 1.)
        return false;
    float t0 = dot(b, q) / det;
    if (t0 <= .012 || t0 >= h.t)
        return false;
    h = Hit(t0, id, vec2(x, y));
    return true;
}
#endif
Hit traceWorld(vec3 o, vec3 d, float far, bool shadow) {
    Hit h = Hit(far, -1, vec2(0));
#ifdef RAY_QUERY
    rayQueryEXT query;
    uint flags = gl_RayFlagsOpaqueEXT | (shadow ? gl_RayFlagsTerminateOnFirstHitEXT : 0u);
    rayQueryInitializeEXT(query, worldAS, flags, 255, o, .012, d, far);
    while (rayQueryProceedEXT(query)) {
    }
    if (rayQueryGetIntersectionTypeEXT(query, true) == gl_RayQueryCommittedIntersectionTriangleEXT) {
        h.t = rayQueryGetIntersectionTEXT(query, true);
        h.index = rayQueryGetIntersectionPrimitiveIndexEXT(query, true);
        h.bary = rayQueryGetIntersectionBarycentricsEXT(query, true);
    }
#else
    int i = 0;
    while (i < u.options.x) {
        Node n = nodes[i];
        vec2 t = boxHit(o, d, n.lo.xyz, n.hi.xyz);
        bool hit = t.x < min(h.t, t.y) && t.y > 0.;
        if (n.lo.w < 0.)
            i = hit ? i + 1 : int(n.hi.w);
        else {
            if (hit)
                for (int j = int(n.lo.w); j < int(n.hi.w); j++)
                    if (intersect(triangles[j], o, d, h, j) && shadow)
                        return h;
            i++;
        }
    }
#endif
    if (activeBody()) {
        Body b = obstacles[0];
        vec3 eye = bodyLocal(o, b);
        vec3 dir = rotateQ(vec4(-b.quaternion.xyz, b.quaternion.w), d);
        int count = sceneID == Wheel ? 2 : 1;
        for (int i = 0; i < count; i++) {
            vec3 radius = sceneID == Wheel ? (i == 0 ? vec3(17, 1, 10) : vec3(1, 17, 10)) : b.halfSize.xyz;
            vec2 range = boxHit(eye, dir, -radius, radius);
            if (range.x > .012 && range.x < min(h.t, range.y))
                h = Hit(range.x, -2, vec2(0));
        }
        if (sceneID == Wheel) {
            float t = max(0., boxHit(eye, dir, vec3(-3, -3, -22), vec3(3, 3, 22)).x);
            for (int k = 0; k < 12 && t < h.t; k++) {
                vec3 p = eye + dir * t;
                float d0 = max(length(p.xy) - 2.7, abs(p.z) - 22.);
                if (d0 < .01) {
                    if (t > .012)
                        h = Hit(t, -2, vec2(0));
                    break;
                }
                t += d0;
            }
        }
    }
    return h;
}
vec3 hitNormal(Hit h, vec3 d) {
    Triangle t = triangles[h.index];
    vec3 n = norm(t.na.xyz * (1. - h.bary.x - h.bary.y) + t.nb.xyz * h.bary.x + t.nc.xyz * h.bary.y);
    return dot(n, d) > 0. ? -n : n;
}
vec3 halfway(vec3 a, vec3 b) { return norm(a + b); }
vec3 surfaceColor(Material m, Triangle tri, vec2 bary, vec3 p, vec3 n) {
    vec3 color = m.base.rgb;
    if (m.atlas.z > 0.) {
        vec2 uv = vec2(tri.c.w, tri.na.w) * (1. - bary.x - bary.y) + tri.uv.xy * bary.x + tri.uv.zw * bary.y;
        color *= pow(textureLod(albedoTex, m.atlas.xy + fract(uv) * m.atlas.zw, 0).rgb, vec3(2.2));
    }
    int detail = int(m.params.w);
    if (detail == 1) {
        color *= .78 + .27 * noise(p * .39) + .17 * noise(p * 2.4);
        vec2 q = abs(n.y) > .8 ? p.xz : vec2(p.x + p.z, p.y);
        vec2 edge = abs(fract(q / 24.) - .5);
        color *= 1. - .24 * smoothstep(.491, .5, max(edge.x, edge.y));
    } else if (detail == 2) {
        vec2 q = p.xz / 6.;
        vec2 border = abs(fract(q) - .5);
        color *= .78 + .36 * hash3(vec3(floor(q), 2.));
        color = mix(color, vec3(.48, .54, .52), smoothstep(.48, .5, max(border.x, border.y)));
    } else if (detail == 7) {
        float fleck = noise(p * .55) + .41 * noise(p * 2.8);
        color = mix(color, vec3(.18, .20, .072), .65 * smoothstep(.52, .99, n.y) * noise(.22 * p));
        color *= .57 + .78 * fleck;
    } else if (detail == 5) {
        color *= .32 + .64 * noise(p * 1.6) + .73 * hash3(floor(p * 4.2));
        color *= .8 + .44 * smoothstep(4., 34., p.y);
    } else if (detail == 6) {
        color *= .64 + .68 * noise(p * .16);
    } else if (detail >= 3) {
        float grain = noise(p * vec3(.25, 1.7, .43));
        color *= .52 + .7 * grain + .38 * noise(2.3 * p);
    }
    return color;
}
vec3 shadowRight() { return norm(cross(vec3(0, 0, 1), u.sun.xyz)); }
vec3 shadowUp() { return cross(u.sun.xyz, shadowRight()); }
const vec3 shadowCenter = vec3(48, 26, 32);
const float shadowWidth = 174.;
float sunVisibility(vec3 p, vec3 n) {
    if (!enabled(8))
        return 1.;
    vec3 v = p - shadowCenter + n * .19;
    vec2 st = .5 + vec2(dot(v, shadowRight()), dot(v, shadowUp())) / shadowWidth;
    if (any(lessThan(st, vec2(0))) || any(greaterThan(st, vec2(1))))
        return 1.;
    float z = 225. - dot(v, u.sun.xyz);
    float total = 0.;
    for (int i = 0; i < 9; i++) {
        vec2 delta = vec2(i % 3 - 1, i / 3 - 1) * .0015;
        float dist = textureLod(shadowTex, st + delta, 0).r;
        total += smoothstep(z - .4, z + .2, dist);
    }
#if defined(PASS_geometry) || defined(PASS_refractScene)
    if (hasGas)
        total *= textureLod(shadowTex, st, 0).g;
#endif
    return total / 9.;
}
vec3 schlick(vec3 f0, float nv) { return f0 + (1. - f0) * pow(1. - sat(nv), 5.); }
vec3 brdf(vec3 n, vec3 v, vec3 l, vec3 c, float rough, float metallic) {
    vec3 h = halfway(v, l);
    float nv = max(.002, dot(n, v)), nl = sat(dot(n, l)), nh = sat(dot(n, h));
    float a2 = max(.00006, sq(sq(rough)));
    float D = a2 / (PI * sq(nh * nh * (a2 - 1.) + 1.));
    float k = sq(rough + 1.) / 8.;
    float G = .25 / (mix(nv, 1., k) * mix(nl, 1., k));
    vec3 F = schlick(mix(vec3(.04), c, metallic), dot(h, v));
    return nl * ((1. - F) * c * ((1. - metallic) / PI) + D * G * F);
}
float invSqrtAtt(vec3 toLight) { return 1. / (36. + dot(toLight, toLight)); }
vec3 ibl(vec3 d, float rough) {
    vec2 uv = vec2(.5 + atan(d.z, d.x + .000001) / (2. * PI), acos(clamp(d.y, -1., 1.)) / PI);
    return textureLod(iblTex, vec3(uv, rough), 0).rgb;
}
vec3 materialLight(vec3 p, vec3 n, vec3 v, vec3 color, float rough, float metal, float vis) {
    vec3 f = schlick(mix(vec3(.04), color, metal), dot(v, n));
    vec3 ambient = ibl(n, .965);
    vec3 spec = ibl(reflect(-v, n), rough);
    vec3 sum =
        (min(ambient, vec3(1.4)) * color * (1. - metal) * .44 + spec * f * (1. - .58 * rough)) * u.sunColor.w;
    sum += brdf(n, v, u.sun.xyz, color, rough, metal) * u.sunColor.rgb * vis;
    vec3 point = u.point.xyz - p;
    sum += brdf(n, v, norm(point), color, rough, metal) * u.pointColor.rgb * invSqrtAtt(point);
    vec3 toPanel = u.panel.xyz - p;
    vec3 r = reflect(-v, n);
    vec3 nearest = toPanel + clamp(r * max(dot(r, toPanel), 0.) - toPanel, -u.panel.www, u.panel.www);
    float panelVisibility = 1.;
#ifdef PASS_geometry
    if (enabled(8) && envID == 0 && dot(n, toPanel) > 0.) {
        vec2 jitter = blue(ivec2(gl_GlobalInvocationID.xy)).zw * 2. - 1.;
        vec3 sampleDir = toPanel + vec3(jitter.x, 0, jitter.y) * u.panel.w;
        float far = length(sampleDir);
        Hit blocker = traceWorld(p + .038 * n, norm(sampleDir), far, true);
        panelVisibility = blocker.index == -1 ? 1. : .0;
    }
#endif
    sum += panelVisibility * brdf(n, v, norm(nearest), color, max(rough, .32), metal) * u.panelColor.rgb *
           invSqrtAtt(toPanel) * sat(norm(toPanel).y);
    return sum;
}
vec3 sceneColor(Hit h, vec3 o, vec3 d, out vec3 n) {
    n = vec3(0);
    if (h.index == -2) {
        Body b = obstacles[0];
        vec3 p = o + d * h.t;
        vec3 q = bodyLocal(p, b);
        n = bodyNormal(p, b);
        vec3 l = abs(q);
        bool band = (l.x > 6.25 && l.x < 7.15) || (l.z > 6.25 && l.z < 7.15);
        bool metal = band || sceneID == Wheel;
        vec3 tint = sceneID == Wheel ? (length(q.xy) < 2.85 ? vec3(.46, .57, .63) : vec3(.67, .28, .045))
                    : band           ? vec3(.13, .17, .2)
                                     : vec3(.50, .24, .075) * (.57 + .53 * noise(q * vec3(.18, 1.4, .54)));
        if (!metal) {
            float boards = abs(fract((abs(n.y) > .66 ? q.z : q.y) / 3.4) - .5);
            tint *= 1. - .55 * smoothstep(.45, .5, boards);
        }
        float wet = sat(textureLod(dataTex, p / TANK, 0).w * 2.);
        return materialLight(p, n, -d, tint * (1. - .45 * wet), metal ? .27 : .54 - .39 * wet, metal ? .88 : 0.,
                             sunVisibility(p, n));
    }
    if (h.index < 0)
        return sky(d);
    n = hitNormal(h, d);
    Triangle tri = triangles[h.index];
    Material m = materials[int(tri.a.w)];
    vec3 p = o + d * h.t;
    vec3 color = surfaceColor(m, tri, h.bary, p, n);
    vec3 uv = clamp((p + .38 * n) / TANK, vec3(0), vec3(1));
    bool tank = all(greaterThanEqual(p, vec3(-.1))) && all(lessThanEqual(p, TANK + .1));
    float wet = hasWater && tank ? textureLod(filmTex, uv, 0).y : 0.;
    vec3 coals = vec3(0);
    if (m.params.w == 4. && tank) {
        vec4 bed = textureLod(thermalTex, uv, 0);
        float crack =
            1. - smoothstep(.006, .038, abs(noise(p * vec3(.38, 2.1, 1.4)) + .3 * noise(p * 3.2) - .58));
        color *= 1. - .92 * smoothstep(.0, .25, bed.w);
        coals = vec3(1., .083, .002) * crack * 1.5 * smoothstep(.42, 1.35, bed.y) * (1. - bed.z);
        wet = max(wet, bed.z);
    }
    color *= 1. - .41 * wet;
    vec3 c = materialLight(p, n, -d, color, mix(m.params.x, .09, wet), m.params.y, sunVisibility(p, n)) + coals;
    if (envID == 1) {
        float haze = max(0., length(p.xz - vec2(48, 32)) - 102.) * .0046;
        c = mix(c, vec3(.93, 1.36, 1.71), 1. - exp(-haze));
    }
    return min(c + color * m.params.z, vec3(120.));
}
vec3 reflectedScene(vec3 o, vec3 d) {
    Hit h = traceWorld(o, d, 800., false);
    vec3 n;
    return sceneColor(h, o, d, n);
}
