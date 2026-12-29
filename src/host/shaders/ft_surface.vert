#version 450
layout(location = 0) in vec4 a_pos;
layout(location = 1) in vec4 a_piece;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_colour;
layout(location = 4) in vec4 a_was_pos;
layout(location = 5) in vec2 a_was_uv;
layout(location = 6) in vec3 a_normal;

layout(set = 1, binding = 0) uniform Moved {
    float t;
    int move_pos;
    int move_uv;
    int clamp_depth;
    vec4 fx_proj;
    int fx_part;
    int pad0, pad1, pad2;
} m;

layout(location = 0) out vec4 v_colour;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out vec4 v_piece;
layout(location = 3) out vec3 v_position;
layout(location = 4) out vec3 v_normal;

const int PART_EYE_WHITE = 3;

void main() {
    vec4 p = m.move_pos != 0 ? mix(a_was_pos, a_pos, m.t) : a_pos;
    v_uv = m.move_uv != 0 ? mix(a_was_uv, a_uv, m.t) : a_uv;
    gl_Position = vec4(p.x / 240.0 - p.w, p.w - p.y / 136.0, p.z / 65535.0, p.w);
    if (m.clamp_depth != 0) gl_Position.z = clamp(gl_Position.z, 0.0, gl_Position.w);
    if (m.fx_part == PART_EYE_WHITE)
        gl_Position.z = (m.fx_proj.z + m.fx_proj.w / (gl_Position.w + 0.15)) * gl_Position.w;
    v_colour = a_colour;
    v_piece = a_piece;
    v_position = vec3(gl_Position.x * m.fx_proj.x, gl_Position.y * m.fx_proj.y, -gl_Position.w);
    v_normal = a_normal;
}
