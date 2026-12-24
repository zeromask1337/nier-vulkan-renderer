#version 460
// Preserve the 31-tap blur whenever either endpoint can enter another texel.
// This material is admitted only with a point-filtered scene and one mip.
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_control_flow_attributes : require
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=0) uniform texture2D motion;
layout(set=1,binding=1) uniform texture2D color;
layout(set=2,binding=0,std140) uniform Screen { vec2 scale; uvec2 bounds; };
layout(push_constant) uniform Samplers { uint16_t velocitySlot; uint16_t colorSlot; };
layout(location=1) in vec2 uv;
layout(location=0) out vec4 result;

vec3 tap(vec2 p) {
    return textureLod(sampler2D(color,filters[uint(colorSlot)]),clamp(p,vec2(0),vec2(1)),0.0).rgb;
}
vec3 pairOfTaps(vec2 d,float t) {
    precise vec3 left=tap(fma(-d,vec2(t),uv));
    precise vec3 right=tap(fma(d,vec2(t),uv));
    return left+right;
}
void main() {
    precise vec2 velocity=texture(sampler2D(motion,filters[uint(velocitySlot)]),uv).xy;
    precise vec2 d=(velocity-vec2(0.5))*scale;

    // cb12 ends in two float dimensions in the captured material.
    // If metadata differs, use the unmodified texture extent test.
    vec2 nominal=uintBitsToFloat(bounds);
    bool mayStop=all(lessThan(abs(d)*60.0*nominal,vec2(0.4375)));
    [[branch]] if(mayStop || any(notEqual(nominal,vec2(textureSize(color,0))))) {
    vec2 dims=vec2(textureSize(color,0));
    // Keep at least 1/16 texel of guard space for roundoff and coordinate
    // precision. A straight segment inside one texel has constant point color.
    vec2 travel=abs(d)*60.0*dims;
    vec2 offset=abs(fract(uv*dims)-vec2(0.5));
    bool valid=all(lessThanEqual(dims,vec2(8192.0))) && textureQueryLevels(color)==1;
    [[branch]] if(valid && all(lessThan(travel+offset,vec2(0.4375)))) {
        discard;
    }
    }
    vec3 center=tap(uv);
    precise vec3 weights=fma(center,vec3(2.0),pairOfTaps(d,4.0));
    [[unroll]] for(int i=2;i<=15;++i) weights=weights+pairOfTaps(d,float(i)*4.0);
    result=vec4(weights*(1.0/32.0),1.0);
}
