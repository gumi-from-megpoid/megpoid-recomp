#version 450
layout(set = 2, binding = 0) uniform sampler2D src0;
layout(set = 2, binding = 1) uniform sampler2D norm_t;
layout(set = 3, binding = 0) uniform Effect {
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
} fx;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
const float GAMMA = 2.2;
void main() {
    float dancer = clamp(texture(norm_t, v_uv).z * 4.0, 0.0, 1.0);
    float threshold = mix(fx.fx_bloom_threshold_stage, fx.fx_bloom_threshold, dancer);
    vec3 sum = vec3(0.0);
    float total = 0.0;
    for (int i = 0; i < 4; i++) {
        vec2 uv = v_uv + (vec2(i & 1, i >> 1) - 0.5) * 2.0 * fx.fx_source_size.zw;
        vec3 c = min(pow(max(texture(src0, uv).rgb, vec3(0.0)), vec3(GAMMA)), vec3(12.0));
        float w = 1.0 / (1.0 + dot(c, LUMA));
        sum += c * w; total += w;
    }
    vec3 c = sum / total;
    float high = max(c.r, max(c.g, c.b)), knee = threshold * 0.5, x = clamp(high - threshold + knee, 0.0, 2.0 * knee);
    o_color = vec4(c * max(high - threshold, x * x / (4.0 * knee + 1e-4)) / max(high, 1e-4), 1.0);
}
