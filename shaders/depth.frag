#version 460
// Perspective-correct clip Z/W is evaluated once per covered pixel.
// The fixed-function D24S8 attachment still retains eight independent samples.
layout(location=1) in vec4 clip;
layout(set=0, binding=2, std140) uniform Lens { layout(offset=96) vec4 lens; };
layout(set=0, binding=3, std140) uniform Encoding { vec4 range; };
layout(location=0) out float encoded;
void main() {
#ifdef NEGATIVE
    encoded = 0.0;
#else
    float z = clamp(clip.z / clip.w, 0.0, 1.0);
    float linearZ = lens.w / (z + lens.z);
    float result = (linearZ - range.x) * (1.0 / range.y);
    encoded = result;
#endif
}
