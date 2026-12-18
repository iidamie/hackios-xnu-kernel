#version 450
layout(set=0,binding=0) uniform sampler2D source_texture;
layout(constant_id=0) const uint seed=0;
layout(location=0) out vec4 color;
void main(){
    ivec2 p=(ivec2(gl_FragCoord.xy)+ivec2(seed*3,seed*5))&15;
    color=textureLod(source_texture,(vec2(p)+0.5)/16.0,0.0);
}
