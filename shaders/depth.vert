#version 460
// Geometry pass. Rows are stored in the game's camera and object descriptor slots.
// Keep the per-lane evaluation order stable for the later equal-depth color pass.
layout(location=0) in vec3 position;
layout(set=0, binding=0, std140) uniform Camera { vec4 view[4]; vec4 projection[4]; };
#if defined(RIGID)
layout(set=0, binding=1, std140) uniform Object { vec4 object[4]; };
#elif defined(INSTANCED) || defined(SKINNED)
layout(set=0, binding=1, std140) uniform Palette { vec4 object[4096]; };
#else
#error Pick one vertex stream.
#endif
#ifdef SKINNED
layout(location=1) in uvec4 joints;
layout(location=2) in vec4 weights;
#endif
layout(location=1) out vec4 clip;

float project(vec4 p, vec4 row) {
    return fma(p.w, row.w, fma(p.z, row.z, fma(p.y, row.y, p.x * row.x)));
}
vec4 combine(vec4 x, vec4 y, vec4 z, vec4 w, vec4 coefficients) {
    return fma(w, vec4(coefficients.w),
           fma(z, vec4(coefficients.z),
           fma(x, vec4(coefficients.x), y * coefficients.y)));
}
#ifdef SKINNED
vec4 boneRow(uint axis) {
    uvec4 index = 3u * joints + axis;
    return combine(object[index.x], object[index.y], object[index.z], object[index.w], weights);
}
#endif
void main() {
    vec4 local = vec4(position, 1.0);
    vec4 eye;
#ifdef SKINNED
    vec4 x = boneRow(0u), y = boneRow(1u), z = boneRow(2u);
#else
#ifdef INSTANCED
    uint base = uint(gl_InstanceIndex - gl_BaseInstance) * 4u;
#else
    const uint base = 0u;
#endif
    vec4 x = object[base], y = object[base+1u], z = object[base+2u], w = object[base+3u];
#endif
    for (int i=0; i<4; ++i) {
#ifdef SKINNED
        vec4 row = fma(z, vec4(view[i].z), fma(x, vec4(view[i].x), y * view[i].y));
        row.w += view[i].w;
#else
        vec4 row = combine(x, y, z, w, view[i]);
#endif
        eye[i] = project(local, row);
    }
    vec4 p = vec4(project(eye,projection[0]),project(eye,projection[1]),
                  project(eye,projection[2]),project(eye,projection[3]));
    gl_Position = p;
    clip = p;
}
