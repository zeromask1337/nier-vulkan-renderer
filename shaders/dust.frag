#version 460
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_EXT_control_flow_attributes : require
#extension GL_EXT_demote_to_helper_invocation : require
#ifdef DUST_LIBRARY
#define CONSTANTS 1
#define BASE 0
#define MATERIALS 6
#define OFFSET 192
#else
#define CONSTANTS 2
#define BASE 1
#define MATERIALS 3
#define OFFSET 0
#endif
layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=BASE) uniform texture2D sprite;
layout(set=1,binding=BASE+1) uniform texture2D surface;
layout(set=CONSTANTS,binding=2,std140) uniform Draw { uvec4 index; };
layout(set=CONSTANTS,binding=3,std140) uniform Exposure { vec4 exposure; };
layout(set=CONSTANTS,binding=4,std140) uniform Screen { vec2 scale; uvec2 bounds; };
layout(set=CONSTANTS,binding=5,std140) uniform Depth { vec4 range; };
struct Style {
    // Seven aligned groups expose the required lanes of a 112-byte record.
    vec4 curve, softness, treatment, spare, fadeAndGain, ease, projection;
};
layout(set=1,binding=MATERIALS,std430) readonly buffer Styles { Style style[]; };
layout(push_constant) uniform Samplers {
    layout(offset=OFFSET) uint16_t spriteSlot;
    uint16_t unused;
};
layout(location=1) in vec4 tint;
layout(location=2) in vec2 uv;
layout(location=0) out vec4 result;

float brightness(vec3 c) {
    precise float x=c.x*0.298912;
    return fma(c.z,0.114478,fma(c.y,0.586611,x));
}
float snapped(float v,float stepSize) {
    if(abs(stepSize)<1.1920929e-7)return v;
    precise float cell=floor((v-0.5)/stepSize)+0.5;
    return fma(cell,stepSize,0.5);
}
void main() {
#ifdef DUST_EMPTY
    discard;
#else
    uint i=index.x;
    vec4 curve=style[i].curve;
    vec3 controls=style[i].treatment.xyz;
    vec3 ease=style[i].ease.xyz;
    float gain=style[i].fadeAndGain.w;
    float project=style[i].projection.z;
    precise vec2 screen=gl_FragCoord.xy*scale;
    // The style comes from a uniform draw index. In the simple case there is
    // no view projection, pixelation, smoothstep, desaturation or exposure.
    bool plain=all(equal(controls,vec3(0))) && project==0 && ease.x==0 && gain==0;
    vec2 sampleUV=uv;
    [[branch]] if(!plain) {
        vec2 st=fma(vec2(project),fma(screen,vec2(2),-uv),uv);
        ivec2 extent=textureSize(sprite,0);
        float pitch=controls.z*(float(extent.y)/float(extent.x));
        sampleUV=vec2(snapped(st.x,pitch),snapped(st.y,controls.z));
    }
    vec4 texel=texture(sampler2D(sprite,filters[uint(spriteSlot)]),sampleUV);
    vec2 extent=vec2(textureSize(surface,0));
    ivec2 cell=ivec2((screen+screen)*extent);
    float z=fma(texelFetch(surface,cell,0).x,range.y,range.x);
    precise float fade=clamp(style[i].softness.x*(z-1.0/gl_FragCoord.w),0.0,1.0);
    precise float a=texel.a;
    precise float coverage=fma(style[i].fadeAndGain.x,fma(-a,a,a),a*a);
    precise float soft=coverage*fade;
    precise vec3 albedo=fma(texel.rgb,vec3(curve.y),vec3(curve.x));
    precise vec3 rgb=albedo*tint.rgb;
    [[branch]] if(!plain) {
        float t=clamp(fma(coverage,fade,-ease.y)*(1.0/(ease.z-ease.y)),0,1);
        soft=fma(ease.x,fma(fma(t,-2.0,3.0),t*t,-soft),soft);
        vec3 c=fma(vec3(controls.y),vec3(brightness(albedo))-albedo,albedo);
        vec3 modulated=fma(vec3(controls.x*brightness(c)),fma(-c,tint.rgb,c),c*tint.rgb);
        rgb=fma(vec3(abs(gain)),fma(modulated,vec3(exposure.x),-modulated)*exposure.y,modulated);
    }
    float alpha=fma(soft,curve.w,curve.z)*tint.w;
    if(alpha<=1.0e-4)demote;
    result=vec4(rgb,clamp(alpha,0.0,1.0));
#endif
}
