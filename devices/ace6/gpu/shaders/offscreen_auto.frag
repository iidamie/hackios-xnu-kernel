#version 450
layout(constant_id = 0) const uint palette = 0u;
layout(location = 0) out vec4 color;
void main() {
    uvec2 pixel = uvec2(gl_FragCoord.xy);
    bool alternate = ((pixel.x ^ pixel.y) & 8u) != 0u;
    if (palette != 0u)
        color = alternate ? vec4(1.0, 1.0, 0.0, 1.0) : vec4(0.0, 0.0, 1.0, 1.0);
    else
        color = alternate ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
}
