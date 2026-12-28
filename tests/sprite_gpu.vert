#version 450
layout(location=0) in vec2 position;
layout(location=1) in vec4 color;
layout(location=2) in vec2 uv;
layout(location=3) in uint packedId;
layout(push_constant) uniform Draw {uint batch; uint selector;} draw;
layout(location=0) out vec4 tint;
layout(location=1) out vec2 texcoord;
layout(location=2) flat out uint id;
void main() {
    id=draw.batch!=0u ? packedId : draw.selector;
    vec2 shift=vec2(id&7u,(id>>5u)&7u)/64.0;
    gl_Position=vec4(position+shift,0.5,1.0);
    tint=color;
    texcoord=uv;
}
