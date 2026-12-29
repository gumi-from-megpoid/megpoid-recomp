#version 450
#define TEXTURED (LOOK > 0)
#define PIECE (LOOK > 1)

#if TEXTURED
layout(set = 2, binding = 0) uniform sampler2D tex;
#endif

layout(set = 3, binding = 0) uniform State {
    vec3 env; int func;
    vec3 sfix; int talpha;
    vec2 uvscale; int twice, afunc;
    int aref, amask; float edge; int pad;
    vec4 fx_proj;
    vec4 fx_viewport;
    vec4 fx_source_size;
    float fx_shading, fx_specular, fx_rim, fx_emissive;
    float fx_bloom, fx_bloom_threshold, fx_exposure, fx_saturation;
    float fx_ao, fx_contact_shadow, fx_contrast, fx_noise_frame;
    float fx_lit, fx_additive, fx_stage_light, fx_dancer;
    float fx_hair, fx_cloth, fx_eyes;
    int fx_part;
    float fx_reflections, fx_tint, fx_bloom_threshold_stage, fx_fakehdr;
    float fx_triangle_size;
    float fx_pad0, fx_pad1, fx_pad2;
} s;

layout(location = 0) in vec4 v_colour;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in vec4 v_piece;
layout(location = 3) in vec3 v_position;
layout(location = 4) in vec3 v_normal;

layout(location = 0) out vec4 o_color;
layout(location = 1) out vec4 o_normal;

const int PART_OTHER = 0;
const int PART_IRIS = 1;
const int PART_BROW = 2;
const int PART_EYE_WHITE = 3;
const int PART_GEM = 4;
const int PART_BUCKLE = 5;
const int PART_SKIRT = 6;
const vec3 KEY_LIGHT = vec3(-0.449439, 0.619228, 0.639203);
const vec3 BACK_LIGHT = vec3(0.701057, 0.450679, -0.550830);
const float GAMMA = 2.2;

float max3(vec3 c) { return max(c.r, max(c.g, c.b)); }
float min3(vec3 c) { return min(c.r, min(c.g, c.b)); }
vec3 to_linear(vec3 c) { return pow(max(c, vec3(0.0)), vec3(GAMMA)); }
float hash1(float n) { return fract(sin(n * 12.9898) * 43758.5453); }
float value_noise1(float x) { float i = floor(x), f = x - i; return mix(hash1(i), hash1(i + 1.0), f * f * (3.0 - 2.0 * f)) * 2.0 - 1.0; }
float value_noise2(vec2 p) {
    vec2 i = floor(p), f = p - i;
    f = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    float a = i.x + i.y * 57.0;
    return mix(mix(hash1(a), hash1(a + 1.0), f.x), mix(hash1(a + 57.0), hash1(a + 58.0), f.x), f.y) * 2.0 - 1.0;
}
float hair_strands(float x, float pw) {
    float sum = 0.0, freq = 0.42, amp = 0.5;
    for (int i = 0; i < 5; i++) {
        sum += value_noise1(x * freq + float(i) * 17.3) * amp * clamp(1.6 - 2.2 * pw * freq, 0.0, 1.0);
        freq *= 2.1; amp *= 0.85;
    }
    return sum;
}
float studio_reflection(vec3 r) {
    return smoothstep(0.20, 1.00, dot(r, normalize(vec3(-0.55, 0.60, 0.58))))
         + 0.55 * smoothstep(0.35, 1.00, dot(r, normalize(vec3(0.85, 0.25, 0.45))))
         + 0.18 * smoothstep(-0.2, -0.8, r.y);
}
vec3 shade_iris(vec3 albedo, vec2 tc, vec3 n, vec3 view, float eyes) {
    vec2 mirrored = vec2(dFdx(tc.x) < 0.0 ? -1.0 : 1.0, dFdy(tc.y) > 0.0 ? -1.0 : 1.0);
    vec2 p = (tc - vec2(32.0, -32.0)) / vec2(27.0, 32.0) * mirrored;
    float edge = min(max(fwidth(p.x), fwidth(p.y)), 0.12) + 0.04;
    vec3 pupil = mix(vec3(0.012, 0.045, 0.020), vec3(0.030, 0.230, 0.030), smoothstep(0.35, -0.40, p.y));
    float pupil_mask = 1.0 - smoothstep(0.22, 0.42, length(p - vec2(0.02, 0.03)));
    albedo = mix(albedo, pupil, clamp(eyes, 0.0, 1.0) * 0.9 * pupil_mask);
    float glow = smoothstep(0.35, -0.75, p.y) * (1.0 - smoothstep(0.75, 1.0, length(p)));
    vec3 hue = mix(albedo / max(max3(albedo), 0.02), vec3(0.25, 1.0, 0.45), 0.5);
    albedo = albedo * (1.0 + 1.4 * glow * eyes) + hue * 0.20 * glow * eyes;
    float large = 1.0 - smoothstep(0.18 - edge, 0.18 + edge, length((p - vec2(0.36, 0.40)) * vec2(1.0, 0.80)));
    float small = 1.0 - smoothstep(0.09 - edge, 0.09 + edge, length(p - vec2(-0.36, -0.42)));
    float hi = large * 1.05 + small * 0.55 + 0.05 * studio_reflection(reflect(-view, n));
    return albedo * (0.85 + 0.15 * clamp(n.y + 1.0, 0.0, 1.0)) + eyes * hi;
}

void main() {
    vec4 color = v_colour;
#if TEXTURED
    vec2 uv = v_uv;
    vec4 t;
#if PIECE
    vec2 ax = dFdx(uv), ay = dFdy(uv);
    vec2 wide = clamp(max(abs(ax), abs(ay)), s.edge, 0.5);
    uv = clamp(uv, v_piece.xy - 0.5 + wide, v_piece.zw + 0.5 - wide);
    t = textureGrad(tex, uv * s.uvscale, ax * s.uvscale, ay * s.uvscale);
#else
    t = texture(tex, uv * s.uvscale);
#endif
    float a = s.talpha != 0 ? t.a * color.a : color.a;
    vec3 rgb;
    if (s.func == 0) rgb = t.rgb * color.rgb;
    else if (s.func == 1) rgb = mix(color.rgb, s.env, t.rgb);
    else if (s.func == 2) { rgb = mix(color.rgb, t.rgb, t.a); a = color.a; }
    else if (s.func == 3) { rgb = t.rgb; a = s.talpha != 0 ? t.a : color.a; }
    else rgb = clamp(t.rgb + color.rgb, 0.0, 1.0);
    color = vec4(rgb, a);
#endif
    if (s.twice != 0) color.rgb = clamp(color.rgb * 2.0, 0.0, 1.0);
    if (s.afunc >= 0) {
        int ia = int(round(color.a * 255.0)) & s.amask;
        int ir = s.aref & s.amask;
        bool pass = s.afunc == 0 ? false : s.afunc == 1 ? true : s.afunc == 2 ? ia == ir : s.afunc == 3 ? ia != ir :
                    s.afunc == 4 ? ia < ir : s.afunc == 5 ? ia <= ir : s.afunc == 6 ? ia > ir : ia >= ir;
        if (!pass) discard;
    }
    if (s.fx_additive > 0.5) { o_color = vec4(color.rgb * s.fx_emissive, color.a); o_normal = vec4(0.0); return; }
    if (s.fx_lit < 0.5) { o_color = color; o_normal = vec4(0.0); return; }
    if (dot(v_normal, v_normal) < 1e-4) { o_color = color; o_normal = vec4(0.5, 0.5, s.fx_dancer * 0.25, color.a); return; }
    vec3 view = normalize(-v_position);
    vec3 fn = normalize(cross(dFdx(v_position), dFdy(v_position)));
    vec3 n = normalize(v_normal);
    if (dot(fn, view) < 0.0) fn = -fn;
    if (dot(n, fn) < 0.0) n = -n;
    n = normalize(n + view * max(0.0, 0.05 - dot(n, view)));
    vec3 albedo = to_linear(color.rgb);
    float high = max3(albedo), low = min3(albedo);
    float sat = high > 0.0 ? (high - low) / high : 0.0;
    float skin = s.fx_dancer * smoothstep(0.0, 0.10, albedo.r - albedo.b) * smoothstep(-0.02, 0.04, albedo.r - albedo.g)
               * smoothstep(0.35, 0.6, albedo.r) * (1.0 - smoothstep(0.45, 0.70, sat));
    float face = skin * (1.0 - smoothstep(0.018, 0.022, s.fx_triangle_size));
    n = normalize(n * (1.0 - face) + view * mix(0.6 * skin, 1.0, face));
    if (s.fx_part == PART_BROW || s.fx_part == PART_EYE_WHITE) {
        bool white = low > 0.30 && sat < 0.30;
        if (white != (s.fx_part == PART_EYE_WHITE)) discard;
    }
    if (s.fx_part == PART_IRIS && s.fx_dancer > 0.5) {
        vec3 iris = shade_iris(albedo, v_uv, n, view, s.fx_eyes);
        o_color = vec4(pow(max(iris, vec3(0.0)), vec3(1.0 / GAMMA)), color.a);
        o_normal = vec4(n.xy * 0.5 + 0.5, s.fx_dancer * 0.25, color.a);
        return;
    }
    float large_tris = smoothstep(0.022, 0.030, s.fx_triangle_size);
    float hair = s.fx_dancer * large_tris * smoothstep(0.02, 0.10, albedo.g - albedo.r)
               * smoothstep(0.02, 0.08, albedo.g - albedo.b) * smoothstep(0.3, 0.5, sat);
    float cloth = s.fx_dancer * (1.0 - skin) * (1.0 - hair) * large_tris * s.fx_cloth;
    float strands = 0.0;
    if (hair > 0.0) strands = hair_strands(v_uv.x, fwidth(v_uv.x)) * hair * s.fx_hair;
    vec3 cloth_n = n;
    if (cloth > 0.0) {
        n = normalize(n + view * 0.45 * clamp(cloth, 0.0, 1.0));
        vec2 folds = vec2(value_noise2(v_uv * 0.055), value_noise2(v_uv.yx * 0.047 + 19.0));
        cloth_n = normalize(n + view * 0.35 + vec3(folds, 0.0) * 0.16 * smoothstep(0.30, 0.55, sat));
    }
    if (s.fx_part == PART_SKIRT) {
        float orange = smoothstep(0.35, 0.55, sat) * smoothstep(0.02, 0.10, albedo.r - albedo.g) * smoothstep(0.02, 0.08, albedo.g - albedo.b);
        float light = smoothstep(-0.10, 0.85, dot(n, normalize(vec3(-0.35, 0.55, 0.60))) + 0.16 * value_noise2(v_uv * 0.075 + 5.0));
        albedo *= mix(vec3(1.0), mix(vec3(0.60, 0.32, 0.15), vec3(0.98, 0.80, 0.58), light), orange * clamp(s.fx_cloth, 0.0, 1.0));
    }
    float ndl = dot(n, KEY_LIGHT), ndv = clamp(dot(n, view), 0.0, 1.0);
    float wrap = mix(0.30, 0.70, skin);
    float diff = clamp((ndl + wrap) / (1.0 + wrap), 0.0, 1.0);
    diff = diff * diff * (3.0 - 2.0 * diff);
    float wc = s.fx_dancer * smoothstep(0.55, 0.85, low);
    vec3 sh = mix(vec3(0.36, 0.36, 0.47), vec3(0.70, 0.62, 0.70), wc);
    sh = mix(sh, vec3(0.62, 0.40, 0.44), skin);
    sh = mix(vec3(0.86, 0.85, 0.90), sh, s.fx_dancer);
    vec3 lc = mix(vec3(1.04, 1.02, 0.99), vec3(1.08, 0.99, 0.985), skin);
    vec3 sky = mix(vec3(0.86, 0.84, 0.88), vec3(1.02, 1.03, 1.06), n.y * 0.5 + 0.5);
    vec3 light = mix(sh, lc, diff) * sky + skin * vec3(0.10, 0.015, 0.0) * clamp(1.0 - abs(ndl + 0.05) * 3.0, 0.0, 1.0);
    vec3 h = normalize(KEY_LIGHT + view);
    float ndh = clamp(dot(n, h), 0.0, 1.0);
    float gloss = mix(pow(ndh, 28.0) * 0.20 + pow(ndh, 110.0) * 0.35, pow(ndh, 18.0) * 0.24, clamp(cloth, 0.0, 1.0));
    vec3 tang = normalize(vec3(0.0, 1.0, 0.0) - n * n.y + 1e-4);
    float tdh = dot(tang, normalize(h + n * (0.08 + 0.22 * strands)));
    float band = pow(sqrt(clamp(1.0 - tdh * tdh, 0.0, 1.0)), 90.0) * clamp(ndl + 0.3, 0.0, 1.0);
    float bmask = s.fx_dancer * (1.0 - n.y * n.y) * smoothstep(0.35, 0.6, sat) * smoothstep(0.0, 0.08, max(albedo.g, albedo.b) - albedo.r);
    vec3 hue = albedo / max(high, 1e-3);
    vec3 spec = (gloss * mix(1.0, 0.45, skin) + band * (0.20 + 0.95 * high) * bmask) * mix(vec3(1.0), hue, mix(0.7, 0.92, hair) * bmask) * (0.35 + 0.65 * high);
    float tdh2 = dot(tang, normalize(h - n * (0.16 - 0.30 * strands)));
    spec += hair * s.fx_hair * pow(sqrt(clamp(1.0 - tdh2 * tdh2, 0.0, 1.0)), 34.0) * clamp(ndl + 0.45, 0.0, 1.0) * albedo * (0.45 + 0.65 * strands);
    if (cloth > 0.0) spec += cloth * studio_reflection(reflect(-view, cloth_n)) * (0.15 + 0.55 * pow(1.0 - ndv, 4.0)) * mix(vec3(1.0), hue, 0.35);
    float rim = pow(1.0 - ndv, 3.5) * clamp(dot(n, BACK_LIGHT) * 0.6 + 0.55, 0.0, 1.0);
    vec3 res = albedo * mix(vec3(1.0), light, s.fx_shading) + spec * s.fx_specular + rim * s.fx_rim * (0.25 + albedo) * vec3(0.92, 0.97, 1.10);
    res *= max(0.25, 1.0 + 0.72 * strands);
    res *= mix(s.fx_stage_light, 1.0, s.fx_dancer);
    res = mix(res, albedo, smoothstep(65.0, 110.0, -v_position.z));
    o_color = vec4(pow(max(res, vec3(0.0)), vec3(1.0 / GAMMA)), color.a);
    o_normal = vec4(n.xy * 0.5 + 0.5, s.fx_dancer * (0.25 + 0.75 * skin), color.a);
}
