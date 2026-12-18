#version 450
layout(location = 0) out vec4 color;
void main() {
    uvec2 pixel = uvec2(gl_FragCoord.xy);
    color = ((pixel.x ^ pixel.y) & 8u) != 0u ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
}
