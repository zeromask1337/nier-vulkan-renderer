#version 450
layout(location=0) in vec4 tint;
layout(location=1) in vec2 texcoord;
layout(location=2) flat in uint id;
layout(location=0) out vec4 result;
void main() {
    uint bits=id*2654435761u;
    vec3 palette=vec3(bits&255u,(bits>>8u)&255u,(bits>>16u)&255u)/255.0;
    vec3 shade=mix(tint.rgb,palette,0.55)*vec3(texcoord*0.5+0.5,1.0);
    result=vec4(shade,tint.a);
}
