#version 450
/* See gpu_metal.m, which has the same and says why. Compiled with LOOK from 0 to 3: gpu.h. */
#define TEXTURED (LOOK > 0)
#define PIECE (LOOK > 1)
#define SMOOTH (LOOK > 2)
layout(location = 0) in vec4 colour;
layout(location = 1) in vec2 at_uv;
layout(location = 2) flat in vec4 piece;
layout(location = 0) out vec4 result;
layout(set = 3, binding = 0, std140) uniform state { vec3 env; int func; vec3 sfix; int talpha; vec2 uvscale; int twice, afunc, aref, amask; float edge; int pad; } s;
#if TEXTURED
layout(set = 2, binding = 0) uniform sampler2D tex;
#endif
#if SMOOTH
vec4 texel(vec2 at) {
    vec4 c = texelFetch(tex, ivec2(clamp(at, piece.xy, piece.zw)), 0);
    return vec4(c.rgb * c.a, c.a);
}
float light(vec4 c) { return dot(c, vec4(0.5, 1.0, 0.25, 1.0)); }
void feel(inout vec2 dir, inout float len, float w, float up, float left, float mid, float right, float down) {
    vec2 d = vec2(right - left, down - up);
    vec2 most = max(abs(vec2(right, down) - mid), abs(mid - vec2(left, up)));
    vec2 f = clamp(abs(d) / max(most, vec2(1e-5)), 0.0, 1.0);
    dir += d * w;
    len += dot(f * f, vec2(w));
}
void weigh(inout vec4 sum, inout float all, vec2 off, vec2 dir, vec2 len, float lob, float clip, vec4 c) {
    vec2 v = vec2(dot(off, dir), dot(off, vec2(-dir.y, dir.x))) * len;
    float d2 = min(dot(v, v), clip);
    float a = 0.4 * d2 - 1.0, b = lob * d2 - 1.0;
    float w = (1.5625 * a * a - 0.5625) * b * b;
    sum += c * w;
    all += w;
}
vec4 smooth_piece(vec2 uv) {
    vec2 at = floor(uv - 0.5) + 0.5, p = uv - at;
    vec4 b = texel(at + vec2(0, -1)), c = texel(at + vec2(1, -1));
    vec4 e = texel(at + vec2(-1, 0)), f = texel(at), g = texel(at + vec2(1, 0)), h = texel(at + vec2(2, 0));
    vec4 i = texel(at + vec2(-1, 1)), j = texel(at + vec2(0, 1)), k = texel(at + vec2(1, 1)), l = texel(at + vec2(2, 1));
    vec4 n = texel(at + vec2(0, 2)), o = texel(at + vec2(1, 2));
    float B = light(b), C = light(c), E = light(e), F = light(f), G = light(g), H = light(h);
    float I = light(i), J = light(j), K = light(k), L = light(l), N = light(n), O = light(o);
    vec2 dir = vec2(0.0);
    float len = 0.0;
    feel(dir, len, (1.0 - p.x) * (1.0 - p.y), B, E, F, G, J);
    feel(dir, len, p.x * (1.0 - p.y), C, F, G, H, K);
    feel(dir, len, (1.0 - p.x) * p.y, F, I, J, K, N);
    feel(dir, len, p.x * p.y, G, J, K, L, O);
    float size = dot(dir, dir);
    dir = size < 1.0 / 32768.0 ? vec2(1.0, 0.0) : dir / sqrt(size);
    len = len * 0.5;
    len *= len;
    float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 - 0.29 * len, clip = 1.0 / lob;
    vec4 sum = vec4(0.0);
    float all = 0.0;
    weigh(sum, all, vec2(0, -1) - p, dir, len2, lob, clip, b);
    weigh(sum, all, vec2(1, -1) - p, dir, len2, lob, clip, c);
    weigh(sum, all, vec2(-1, 0) - p, dir, len2, lob, clip, e);
    weigh(sum, all, -p, dir, len2, lob, clip, f);
    weigh(sum, all, vec2(1, 0) - p, dir, len2, lob, clip, g);
    weigh(sum, all, vec2(2, 0) - p, dir, len2, lob, clip, h);
    weigh(sum, all, vec2(-1, 1) - p, dir, len2, lob, clip, i);
    weigh(sum, all, vec2(0, 1) - p, dir, len2, lob, clip, j);
    weigh(sum, all, vec2(1, 1) - p, dir, len2, lob, clip, k);
    weigh(sum, all, vec2(2, 1) - p, dir, len2, lob, clip, l);
    weigh(sum, all, vec2(0, 2) - p, dir, len2, lob, clip, n);
    weigh(sum, all, vec2(1, 2) - p, dir, len2, lob, clip, o);
    vec4 r = clamp(sum / all, min(min(f, g), min(j, k)), max(max(f, g), max(j, k)));
    return vec4(r.a > 0.0 ? r.rgb / r.a : vec3(0.0), r.a);
}
#endif
void main() {
    vec4 c = colour;
#if TEXTURED
    vec2 uv = at_uv;
    vec4 t;
#if PIECE
    vec2 ax = dFdx(uv), ay = dFdy(uv);
    vec2 wide = clamp(max(abs(ax), abs(ay)), s.edge, 0.5);
    uv = clamp(uv, piece.xy - 0.5 + wide, piece.zw + 0.5 - wide);
    t = textureGrad(tex, uv * s.uvscale, ax * s.uvscale, ay * s.uvscale);
#else
    t = texture(tex, uv * s.uvscale);
#endif
#if SMOOTH
    vec2 onward = abs(ax) + abs(ay);
    if (max(onward.x, onward.y) < 0.9) t = smooth_piece(at_uv);
#endif
    float a = s.talpha != 0 ? t.a * c.a : c.a;
    vec3 rgb;
    if (s.func == 0) rgb = t.rgb * c.rgb;
    else if (s.func == 1) rgb = s.talpha != 0 ? mix(c.rgb, t.rgb, t.a) : t.rgb;
    else if (s.func == 2) rgb = mix(c.rgb, s.env, t.rgb);
    else if (s.func == 3) rgb = t.rgb;
    else rgb = t.rgb + c.rgb;
    if (s.func == 1) a = c.a;
    else if (s.func == 3) a = s.talpha != 0 ? t.a : c.a;
    if (s.twice != 0) rgb *= 2.0;
    c = vec4(clamp(rgb, 0.0, 1.0), a);
#endif
    if (s.afunc >= 0) {
        int a = int(c.a * 255.0 + 0.5) & s.amask, r = s.aref & s.amask;
        bool ok = s.afunc == 1;
        if (s.afunc == 2) ok = a == r;
        else if (s.afunc == 3) ok = a != r;
        else if (s.afunc == 4) ok = a < r;
        else if (s.afunc == 5) ok = a <= r;
        else if (s.afunc == 6) ok = a > r;
        else if (s.afunc == 7) ok = a >= r;
        if (!ok) discard;
    }
    result = vec4(c.rgb * s.sfix, c.a);
}
