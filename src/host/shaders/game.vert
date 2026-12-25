#version 450
/* See gpu_metal.m, which has the same and says why. */
layout(location = 0) in vec4 now_pos;
layout(location = 1) in vec4 now_piece;
layout(location = 2) in vec2 now_uv;
layout(location = 3) in vec4 now_colour;
layout(location = 4) in vec4 was_pos;
layout(location = 5) in vec2 was_uv;
layout(set = 1, binding = 0, std140) uniform moved { float t; int pos, uv, clamped; } m;
layout(location = 0) out vec4 colour;
layout(location = 1) out vec2 uv;
layout(location = 2) flat out vec4 piece;
void main() {
    vec4 p = m.pos != 0 ? mix(was_pos, now_pos, m.t) : now_pos;
    uv = m.uv != 0 ? mix(was_uv, now_uv, m.t) : now_uv;
    gl_Position = vec4(p.x / 240.0 - p.w, p.w - p.y / 136.0, p.z / 65535.0, p.w);
    /* For a GPU that cannot keep a depth out of range by itself. */
    if (m.clamped != 0 && p.w > 0.0) gl_Position.z = clamp(gl_Position.z, 0.0, p.w);
    colour = now_colour;
    piece = now_piece;
}
