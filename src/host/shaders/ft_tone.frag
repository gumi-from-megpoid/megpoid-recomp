#version 450
layout(set = 2, binding = 0) uniform sampler2D src0;
layout(set = 2, binding = 1) uniform sampler2D bloom_t;
layout(set = 3, binding = 0) uniform Effect {
    vec4 fx_proj;
    vec4 fx_viewport;
    vec4 fx_source_size;
    float fx_shading, fx_specular, fx_rim, fx_emissive;
    float fx_bloom, fx_bloom_threshold, fx_exposure, fx_saturation;
    float fx_ao, fx_contact_shadow, fx_contrast, fx_noise_frame;
} fx;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
const float GAMMA = 2.2;
float luma(vec3 c) { return dot(c, LUMA); }
float max3(vec3 c) { return max(c.r, max(c.g, c.b)); }
float min3(vec3 c) { return min(c.r, min(c.g, c.b)); }
float interleaved_noise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }
float tone_curve(float x) {
    const float shoulder = 0.58, white = 0.985;
    return x < shoulder ? x : shoulder + (white - shoulder) * (1.0 - exp(-(x - shoulder) / (white - shoulder)));
}
void main() {
    vec3 scene = texture(src0, v_uv).rgb;
    vec2 p = gl_FragCoord.xy - fx.fx_viewport.xy;
    if (any(lessThan(p, vec2(0.0))) || any(greaterThanEqual(p, fx.fx_viewport.zw))) { o_color = vec4(scene, 1.0); return; }
    vec3 c = pow(max(scene, vec3(0.0)), vec3(GAMMA));
    c = c * fx.fx_exposure + texture(bloom_t, v_uv).rgb * fx.fx_bloom;
    float br = max(luma(c), 1e-5);
    c = mix(c * (tone_curve(br) / br), vec3(tone_curve(c.r), tone_curve(c.g), tone_curve(c.b)), 0.65);
    float sat = (max3(c) - min3(c)) / max(max3(c), 1e-4);
    float skin = smoothstep(0.0, 0.05, c.r - c.b) * step(c.b, c.g + 0.02) * (1.0 - smoothstep(0.40, 0.65, sat));
    c = max(mix(vec3(luma(c)), c, 1.0 + (fx.fx_saturation - 1.0) * (1.0 - 0.65 * skin)), vec3(0.0));
    c = pow(c, vec3(1.0 / GAMMA));
    c = mix(c, c * c * (3.0 - 2.0 * clamp(c, 0.0, 1.0)), fx.fx_contrast);
    c += (interleaved_noise(gl_FragCoord.xy + fx.fx_noise_frame) - 0.5) / 255.0;
    o_color = vec4(clamp(c, 0.0, 1.0), 1.0);
}
