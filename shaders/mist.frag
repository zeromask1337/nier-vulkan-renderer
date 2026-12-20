#version 460
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_EXT_control_flow_attributes : require
#extension GL_EXT_demote_to_helper_invocation : require
layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=1) uniform texture2D sprite;
layout(set=1,binding=2) uniform texture2D surface;
layout(set=2,binding=2,std140) uniform Draw { uvec4 index; };
layout(set=2,binding=3,std140) uniform Exposure { vec4 exposure; };
layout(set=2,binding=4,std140) uniform Screen { vec2 scale; uvec2 bounds; };
layout(set=2,binding=5,std140) uniform Depth { vec4 range; };
struct Style {
    vec4 unused,softness,secondary,spare,curve,ease,projection;
};
layout(set=1,binding=3,std430) readonly buffer Styles { Style style[]; };
layout(push_constant) uniform Samplers { uint16_t slot; };
layout(location=1) in vec4 tint;
layout(location=2) in vec2 uv;
layout(location=0) out vec4 result;

// This mist has a soft intersection with scene depth. Use the same
// projection and coverage curve for every style, including nonzero gain.
void main() {
    uint i=index.x;
    float project=style[i].projection.z;
    precise vec2 screen=gl_FragCoord.xy*scale;
    vec2 sampleUV=uv;
    float gain=abs(style[i].curve.w);
    sampleUV=fma(vec2(project),fma(screen,vec2(2),-uv),uv);
    vec4 texel=texture(sampler2D(sprite,filters[uint(slot)]),sampleUV);
    vec2 extent=vec2(textureSize(surface,0));
    ivec2 cell=ivec2((screen+screen)*extent);
    float z=fma(texelFetch(surface,cell,0).x,range.y,range.x);
    precise float fade=clamp(style[i].softness.x*(z-1.0/gl_FragCoord.w),0.0,1.0);
    precise float a=texel.a;
    precise float coverage=fma(style[i].curve.x,fma(-a,a,a),a*a);
    precise float alpha=(coverage*fade)*tint.w;
    if(alpha<=1.0e-4)demote;
    precise vec3 rgb=texel.rgb*tint.rgb;
    rgb=fma(vec3(gain),fma(rgb,vec3(exposure.x),-rgb)*exposure.y,rgb);
    result=vec4(rgb,clamp(alpha,0.0,1.0));
}
