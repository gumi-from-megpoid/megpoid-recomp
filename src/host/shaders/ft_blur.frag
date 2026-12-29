#version 450
layout(set = 2, binding = 0) uniform sampler2D src0;
layout(set = 3, binding = 0) uniform Effect {
    vec4 fx_proj;
    vec4 fx_viewport;
    vec4 fx_source_size;
} fx;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
void main() {
    vec3 c = vec3(0.0);
#if UP
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)
        c += texture(src0, v_uv + vec2(x, y) * fx.fx_source_size.zw).rgb * float((2 - abs(x)) * (2 - abs(y))) / 16.0;
    o_color = vec4(c * 0.85, 1.0);
#else
    c = texture(src0, v_uv).rgb * 4.0;
    for (int i = 0; i < 4; i++)
        c += texture(src0, v_uv + (vec2(i & 1, i >> 1) * 2.0 - 1.0) * fx.fx_source_size.zw).rgb;
    o_color = vec4(c / 8.0, 1.0);
#endif
}
