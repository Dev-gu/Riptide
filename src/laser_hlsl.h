// The laser eyes' shader (laser.cpp), compiled as the game runs. Everything is in metres round the camera.
#pragma once
static const char kLaserHlsl[] = R"HLSL(
cbuffer C : register(b0) {
    float4 right, up, fwd;     // the camera's axes; w: tan of half the view across, down, the near plane
    float4 size;               // the picture's width and height, the far plane, depth: 1 the hardware's, 0 metres already
    float4 grid;               // the depth picture's part in use (width, height), debug view, seconds
    float4 eye[2];             // where each beam starts; w: how far it has got, 0 to 1
    float4 hit;                // where they end; w: 1 when something is there
    float4 normal;             // of what is hit; w: power, 0 to 1
    float4 look;               // the core's radius m, brightness, glow, light on what is round
    float4 cloud;              // the middle of the burnt line and how far it reaches
    float4 count;              // points in it
    float4 ring;               // the middle of the ring round the target; w: how much of it is there, 0 to 1
    float4 ringSize;           // half its width and height, how far the target stands out in front of it, its heat 0 to 1
    float4 ringMore;           // its flash as it snaps on, 0 to 1; how high the ground under the target is (-1e5: none near)
    float4 boom;               // the cone of cloud round somebody breaking the sound barrier: their middle; w: how much of it is there, 0 to 1
    float4 boomWay;            // the way they fly; w: seconds since
    float4 area;               // the part of the picture to draw on: its first pixel, and 1 when the beams or their line are there
    float4 trail[64];          // w: heat 0 to 1, negative: a new line starts here
};
Texture2D<float> Depth : register(t0);
RWTexture2D<float4> Out : register(u0);
RWStructuredBuffer<float> Mean : register(u1);

float metres(float d) {
    if (size.w < .5) return d > 0 ? d : 1e6;
    float n = fwd.w, f = size.z;
    return n * f / max(d * (f - n) + n, 1e-9);
}
// How bright the picture is as a whole, eased over time: the beams are so many times brighter, by day and by night.
[numthreads(1, 1, 1)]
void Measure() {
    float s = 0;
    [loop] for (int y = 0; y < 9; ++y)
        [loop] for (int x = 0; x < 16; ++x) {
            float3 c = Out[uint2((float2(x, y) + .5) / float2(16, 9) * size.xy)].rgb;
            float l = dot(c, float3(.2126, .7152, .0722));
            s += log2(clamp(l, 1e-5, 1e5));
        }
    float m = exp2(s / 144), was = Mean[0];
    Mean[0] = (was > 0 && was < 1e6) ? lerp(was, m, .12) : m;
}
float hash(float n) { return frac(sin(n * 12.9898) * 43758.5453); }
float wobble(float x) { float i = floor(x), f = x - i; f = f * f * (3 - 2 * f); return lerp(hash(i), hash(i + 1), f); }
// The point of a-b nearest the line of sight d: how far off it passes, how far away, and where along a-b.
void nearest(float3 d, float3 a, float3 b, out float off, out float away, out float along) {
    float3 u = b - a;
    float uu = max(dot(u, u), 1e-8), ud = dot(u, d), au = dot(a, u), ad = dot(a, d);
    float den = uu - ud * ud;
    along = den > 1e-7 * uu ? saturate((ud * ad - au) / den) : 0;
    away = max(dot(a + u * along, d), 0);
    along = saturate((away * ud - au) / uu);
    float3 p = a + u * along;
    away = max(dot(p, d), 0);
    off = length(p - d * away);
}
)HLSL"  // (a compiler takes 16 KB at a time)
R"HLSL(
//<cloud
float speck(float3 p) { p = frac(p * float3(.1031, .1030, .0973)); p += dot(p, p.yxz + 33.33); return frac((p.x + p.y) * p.z); }
float billow(float3 p) {
    float3 i = floor(p), f = p - i;
    f = f * f * (3 - 2 * f);
    return lerp(lerp(lerp(speck(i), speck(i + float3(1, 0, 0)), f.x), lerp(speck(i + float3(0, 1, 0)), speck(i + float3(1, 1, 0)), f.x), f.y),
                lerp(lerp(speck(i + float3(0, 0, 1)), speck(i + float3(1, 0, 1)), f.x), lerp(speck(i + float3(0, 1, 1)), speck(i + float3(1, 1, 1)), f.x), f.y), f.z);
}
// One place where the line of sight goes through a sheet of cloud: its colour and how much it hides laid over what lies nearer.
float4 sheet(float4 so, float thick, float bright) {
    float a = 1 - exp(-max(thick, 0));
    return so + (1 - so.a) * a * float4(float3(.93, .97, 1) * bright, 1);
}
// Water in the air squeezed into cloud where the shock leaves the body: a hollow cone that opens behind them, torn into
// streaks, a flat ring of it that races outwards, and then it falls behind, wide and thin.
float4 vapour(float3 d, float reach, float3 c, float3 way, float power, float age, float t) {
    float4 so = float4(0, 0, 0, 0);
    float open = 1 - exp(-age * 6.5), late = max(age - .4, 0);
    float3 back = -way, tip = c + way * 1.1 + back * (late * late * 11);  // the point of the cone, a little ahead of the hands
    float far1 = 1.6 + 8.4 * open + late * 7;                             // how long it is
    float wide = lerp(.30, .60, open) + late * .35;                       // how fast it opens
    float gone = 1 - smoothstep(.5, 1.9, age), da = dot(d, back), ta = dot(tip, back);
    [loop] for (int i = 0; i < 6; ++i) {  // three cones in each other, the near side of each and then the far one
        int n = i < 3 ? i : 5 - i;
        float k = wide * (n == 0 ? 1.22 : n == 1 ? 1. : .80), kk = 1 + k * k;
        // |p|^2 = (1 + k^2) (p.back)^2 for p = d s - tip
        float A = 1 - kk * da * da, B = -dot(d, tip) + kk * da * ta, C = dot(tip, tip) - kk * ta * ta, D = B * B - A * C;
        if (D <= 0 || abs(A) < .00001) continue;
        float q = sqrt(D), s0 = (-B - q) / A, s1 = (-B + q) / A;
        float s = i < 3 ? min(s0, s1) : max(s0, s1);
        if (s < .05) continue;
        float3 p = d * s - tip;
        float x = dot(p, back);
        if (x < 0 || x > far1 * 1.3) continue;
        float r = max(k * x, .02);
        float3 o = (p - back * x) / r, N = normalize(o - back * k);
        float th = (.05 + .06 * x) * (n == 1 ? 1. : .7);
        float across = max(abs(dot(N, d)), sqrt(th / (r + th)) * .6);
        float3 u = o * 3.1 + back * (x * .32 - t * 9) + float3(n * 7.3, 0, 0), v = o * (r * 1.7) + back * (x * 1.1 - t * 21) + float3(0, n * 5.1, 0);
        float streak = billow(u * 1.9), puff = billow(v), fine = billow(v * 2.7 + 9);
        float body = saturate(streak * .70 + puff * .46 + fine * .34 - .42 - late * .20) * 1.7;
        float e = x + (puff - .5) * 3 + (streak - .5) * 2.4;
        float ends = smoothstep(.9, 5., x) * (1 - smoothstep(far1 * .62, far1, e));
        float lip = 1 + 1.5 * smoothstep(far1 * .35, far1 * .75, e);       // thickest just before it stops
        float thick = body * ends * lip * gone * power * (n == 1 ? 1.15 : .5) * th / across * 1.5 / (1 + late * 1.6) * smoothstep(.02, .42, abs(dot(N, d)));  // (its outline is soft)
        thick *= saturate((reach - s) / (th * 2)) * saturate((s - .5) / 2.);
        so = sheet(so, min(thick, 1.1), (dot(N, d) > 0 ? .98 + .10 * o.z : .88 + .26 * o.z) + .34 * (puff - .5) + .2 * (fine - .5));
    }
    // the ring
    float3 m = c + back * (.4 + late * late * 11);
    float dn = dot(d, way);
    if (abs(dn) > .04 && age < .8) {
        float s = dot(m, way) / dn;
        if (s > .05) {
            float3 p = d * s - m;
            float r = length(p), at = 1.2 + 15 * (1 - exp(-age * 3.2)), th = .14 + at * .055;
            float3 o = p / max(r, .01);
            float n = billow(o * 5 + t * 2) * .6 + billow(o * 13 + r * 1.5) * .4, h = (r - at - (n - .5) * th * 1.6) / th;
            float thick = exp(-h * h * (h > 0 ? 3. : .55)) * saturate(n * 1.7 - .3) * (1 - smoothstep(.12, .75, age)) * power * .75 / max(abs(dn), .3) * smoothstep(.05, .45, abs(dn));
            thick *= saturate((reach - s) / .4) * saturate((s - .5) / 2.);
            so = sheet(so, thick, 1.0 + .16 * o.z);
        }
    }
    return so;
}
//cloud>
)HLSL"
R"HLSL(
[numthreads(8, 8, 1)]
void Draw(uint3 cell : SV_DispatchThreadID) {
    uint2 id = cell.xy + uint2(area.xy);
    if (any(id.xy >= uint2(size.xy))) return;
    float2 uv = (id.xy + .5) / size.xy, s = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    float3 ray = fwd.xyz + right.xyz * (s.x * right.w) + up.xyz * (s.y * up.w);  // one metre deep
    float slant = length(ray);
    float3 d = ray / slant;
    // The scene's depth round this pixel: four samples, so what hides a beam has a smooth edge.
    float2 g = uv * grid.xy - .5, gi = floor(g), gf = g - gi;
    int2 top = int2(grid.xy) - 1;
    float4 z = float4(metres(Depth.Load(int3(clamp(int2(gi), 0, top), 0))), metres(Depth.Load(int3(clamp(int2(gi) + int2(1, 0), 0, top), 0))),
                      metres(Depth.Load(int3(clamp(int2(gi) + int2(0, 1), 0, top), 0))), metres(Depth.Load(int3(clamp(int2(gi) + int2(1, 1), 0, top), 0))));
    float4 w = float4((1 - gf.x) * (1 - gf.y), gf.x * (1 - gf.y), (1 - gf.x) * gf.y, gf.x * gf.y);
    float4 far4 = z * slant;  // along the line of sight
    int2 mid = clamp(int2(uv * grid.xy), 0, top);
    float zc = metres(Depth.Load(int3(mid, 0)));
    float lo4 = min(min(z.x, z.y), min(z.z, z.w)), hi4 = max(max(z.x, z.y), max(z.z, z.w));
    if (hi4 - lo4 < .02 + lo4 * .03) zc = dot(w, z);  // one surface: smooth between the samples
    float3 P = ray * zc, N = -d;
    float3 scene = Out[id.xy].rgb;
    if (grid.z > .5) {  // the lab's check: a metre grid on the world, which must stay still on the ground
        float3 q = P + count.yzw;
        float3 e = abs(frac(q + .5) - .5);
        float l = zc < 200 ? step(min(e.x, e.y), .015 + zc * .001) : 0;
        Out[id.xy] = float4(lerp(scene, float3(0, 1, .2) * Mean[0] * 6, l * .8), 1);
        return;
    }
    float t = grid.w, power = normal.w, white = look.y * pow(max(Mean[0], 1e-5), .71);  // noon is 4000 times night: less than that between the beams
    float3 add = 0;
    float veil = 0;            // how much of the green and blue behind a beam its red holds back: by day it would be pink
    float px = 2 * up.w / size.y;
    [branch] if (area.z > .5) {  // (only a ring to draw: none of this)
    [loop] for (int i = 0; i < 2; ++i) {
        float3 a = eye[i].xyz, b = hit.xyz;
        float whole = length(b - a);
        b = lerp(a, b, eye[i].w);
        float off, away, along;
        nearest(d, a, b, off, away, along);
        float m = along * whole * eye[i].w;  // metres from the eye
        float flow = wobble(m * 5 - t * 70 + i * 17) * .6 + wobble(m * 17 - t * 130 + i * 5) * .4;
        float r = look.x * lerp(.6, 1, saturate(m / .5)) * (.86 + .28 * flow);
        float wide = max(r, away * px * .8);
        float thin = sqrt(r / wide);
        float seen = dot(w, step(away - .02 - away * .002, far4));
        float x = off / wide, h = off / (look.x * 5 + away * px * 2);
        float core = exp(-x * x * 1.6), sheath = exp(-x * x * .2), halo = exp(-h * 1.5) * .10 + .012 / (1 + h * h * .5);
        add += seen * thin * (core * float3(1, .82, .74) * (2.4 + .7 * flow) + sheath * float3(1, .03, .008) * (.14 + .08 * flow) + halo * look.z * float3(1, .03, .01));
        veil = max(veil, seen * thin * (.95 * exp(-x * x * .085) + .28 * look.z * exp(-h * 1.1)));
        // The eye itself burns.
        float ea = dot(a, d), eo = length(a - d * max(ea, 0)), es = dot(w, step(ea - .035, far4)) * step(0, ea);
        float en = eo / max(.0085, ea * px);
        add += es * (exp(-en * en) * float3(1, .55, .4) * 1.4 + look.z * .10 / (1 + en * en * .35) * float3(1, .04, .015));
    }
    // What the beams light up, and the spot they burn.
    if (zc < 400) {
        int2 sx = mid.x < top.x ? int2(1, 0) : int2(-1, 0), sy = mid.y < top.y ? int2(0, 1) : int2(0, -1);
        float2 stepUv = 2 / grid.xy;
        float zx = metres(Depth.Load(int3(mid + sx, 0))), zy = metres(Depth.Load(int3(mid + sy, 0)));
        float3 at0 = ray * metres(Depth.Load(int3(mid, 0)));
        float3 Px = (ray + right.xyz * (sx.x * stepUv.x * right.w)) * zx - at0, Py = (ray - up.xyz * (sy.y * stepUv.y * up.w)) * zy - at0;
        N = normalize(cross(Px, Py) + 1e-12);
        if (dot(N, d) > 0) N = -N;
        float3 a = (eye[0].xyz + eye[1].xyz) * .5, u = (hit.xyz - a) * eye[0].w;
        float k = saturate(dot(P - a, u) / max(dot(u, u), 1e-6));
        float3 to = a + u * k - P;
        float l = max(length(to), 1e-3);
        float shine = saturate(dot(N, to) / l * .5 + .5) * .012 / (l + .10) * exp(-l * .45);
        float3 paint = .10 + .5 * scene / max(max(scene.r, max(scene.g, scene.b)), Mean[0]);
        if (hit.w > .5 && eye[0].w > .999) {
            float3 th = hit.xyz + normal.xyz * .12 - P;
            float lh = max(length(th), 1e-3);
            shine += saturate(dot(N, th) / lh + .1) * .30 / (lh * lh + .12) * exp(-lh * .25);
            float spot = length(hit.xyz - P) / max(look.x * 4.5, zc * px * 1.5);
            add += exp(-spot * spot) * float3(1, .7, .45) * 1.6 + exp(-spot * .75) * float3(1, .16, .03) * .5;
        }
        add += shine * look.w * float3(1, .07, .03) * paint;
    }
    if (hit.w > .5 && eye[0].w > .999) {  // the flash in the air there
        float3 c = hit.xyz + normal.xyz * .05;
        float ha = dot(c, d), ho = length(c - d * max(ha, 0)), hs = dot(w, step(ha - .12, far4)) * step(0, ha);
        float q = ho / (max(.10, ha * px * 3.5) + .03 * wobble(t * 40)), r2 = ho / max(.55, ha * px * 16);  // far away it stays big enough to see
        add += hs * look.z * (exp(-q * q) * float3(1, .45, .2) * .55 + .05 / (1 + r2 * r2 * 9) * float3(1, .10, .03));
    }
    add *= power, veil = saturate(veil * power);
    }
    // The line they leave: still glowing where it is fresh.
    float3 cd = P - cloud.xyz;
    if (count.x > 0 && dot(cd, cd) < cloud.w * cloud.w) {
        float heat = 0;
        [loop] for (int j = 0; j < int(count.x); ++j) {
            float3 a = trail[j].xyz, b = a;
            float ha = abs(trail[j].w), hb = ha;
            if (j + 1 < int(count.x) && trail[j + 1].w > 0) b = trail[j + 1].xyz, hb = trail[j + 1].w;
            float3 u = b - a;
            float k = saturate(dot(P - a, u) / max(dot(u, u), 1e-6)), hh = lerp(ha, hb, k);
            float3 v = a + u * k - P;
            float up1 = dot(v, N), l = length(v - N * clamp(up1, -.08, .08));  // what is hit and what is seen are a few cm apart
            float width = max(.016 + .022 * hh, zc * px * 1.2);
            heat = max(heat, hh * exp(-l * l / (width * width)) * (.75 + .25 * wobble(dot(P + cloud.xyz, float3(31, 47, 39)) * .5 + j)));
        }
        add += float3(1, .34 * heat, .05 * heat * heat) * heat * sqrt(heat) * 3.2;
        veil = max(veil, saturate(heat * 1.4));
    }
    // The ring round what they are locked on to: it faces you, turns slowly, and fills clockwise from the top as that heats up.
    float cz = dot(ring.xyz, fwd.xyz);
    if (ring.w > .002 && cz > .2) {
        float3 q3 = ray * cz - ring.xyz;
        float2 ab = ringSize.xy, q = float2(dot(q3, right.xyz), dot(q3, up.xyz));
        float f = max(length(q / ab), 1e-4), off = abs(f - 1) * f / max(length(q / (ab * ab)), 1e-5);
        float wide = max(.017, cz * px * 1.9);
        if (off < wide * 24) {
            // Its middle is the target's, so near the ground its lower edge is in the ground: that never hides it, only what stands in between does.
            float low = ringMore.y + .35 + .2 * length(P.xy - ring.xy);
            float seen = ring.w * max(dot(w, step(cz - ringSize.z, z)), P.z < low ? 1. : 0.);
            float a = frac(atan2(q.x / ab.x, q.y / ab.y) / 6.2831853 + 1);
            float mark = saturate((.13 - abs(frac((a - t * .05) * 4) - .5)) * 40), full = saturate((ringSize.w * 1.02 - a) * 60) * step(.001, ringSize.w);
            float hot = saturate(max(full, ringMore.x)), level = .28 + .5 * mark + .9 * full + 1.3 * ringMore.x;
            float edge = off / wide, thin = exp(-edge * edge * 1.2);
            add += .40 * seen * level * (thin * lerp(float3(1, .09, .04), float3(1, .5, .28), hot) + .16 * exp(-edge * .28) * float3(1, .03, .01));
            veil = max(veil, seen * thin * saturate(level * 1.6) * .9);
            scene *= 1 - .55 * seen * exp(-edge * edge * .16);  // on something bright a light line needs a dark one round it
        }
    }
    if (boom.w > .002) {
        float4 so = vapour(d, dot(w, min(far4, 1e4)), boom.xyz, boomWay.xyz, boom.w, boomWay.w, boomWay.w);  // (not the clock: the noise breaks up at numbers that big)
        if (so.a > 1e-3) scene = scene * (1 - so.a) + so.rgb * Mean[0] * 2.7, veil = max(veil, 2e-3);
    }
    if (veil > 1e-3 || any(add > 1e-5)) Out[id.xy] = float4(scene * (1 - veil * float3(.25, .92, .96)) + add * white, 1);
}
)HLSL";
