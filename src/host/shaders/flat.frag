#version 450
/* Compiled with SOLID 0 and 1. */
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 result;
layout(set = 2, binding = 0) uniform sampler2D tex;
void main() {
    result = texture(tex, uv);
    if (SOLID == 1) result.a = 1.0;
}
