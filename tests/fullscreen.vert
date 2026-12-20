#version 460
// One triangle covers every sample. The test only varies shader inputs.
#ifdef SHADOW
layout(location=1) centroid out vec2 uv;
layout(location=2) centroid out vec4 ray;
#else
layout(location=1) out vec2 uv;
#endif
void main() {
    uv=vec2((gl_VertexIndex<<1)&2,gl_VertexIndex&2);
    vec2 p=uv*2.0-1.0;
    gl_Position=vec4(p,0.5,1.0);
#ifdef SHADOW
    ray=vec4(p,1.2111111,0.90625);
#endif
}
