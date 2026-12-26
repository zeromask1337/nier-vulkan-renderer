#version 460
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=0) uniform texture2D source;
layout(set=1,binding=1) uniform texture2D depth;
layout(push_constant) uniform Samplers { uint16_t colorSlot; uint16_t depthSlot; };
layout(location=0) out vec4 result;
vec3 value(ivec2 cell) {
    return texelFetch(sampler2D(source,filters[uint(colorSlot)]),cell,0).rgb;
}
float distanceAt(ivec2 cell) {
    return texelFetch(sampler2D(depth,filters[uint(depthSlot)]),cell,0).r;
}
ivec2 bound(ivec2 p) {
    ivec2 size=textureSize(sampler2D(source,filters[uint(colorSlot)]),0);
    return clamp(p,ivec2(0),size/2-1);
}
#ifdef FOG_RECONSTRUCT
void main() {
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    ivec2 low=(pixel-1)>>1;
    vec2 fraction=vec2(0.75)-0.5*vec2(pixel&1);
    float guide=distanceAt(pixel);
    vec3 sum=vec3(0);
    float norm=0.0;
    for(int k=0;k<4;++k) {
        ivec2 corner=ivec2(k&1,k>>1);
        ivec2 at=bound(low+corner);
        vec2 spatial=mix(1.0-fraction,fraction,bvec2(corner));
        float w=spatial.x*spatial.y/(abs(distanceAt(at*2)-guide)+1e-22);
        sum=fma(value(at*2),vec3(w),sum);
        norm+=w;
    }
    result=vec4(sum/norm,1);
}
#else
layout(set=2,binding=0,std140) uniform Range { vec4 filterParams; };
float sensitivity(float guide,ivec2 q) {
    float w=clamp(fma(-abs(distanceAt(2*q)-guide),filterParams.x,1.0),0.0,1.0);
    return 0.8*((filterParams.y==1.0)?w:pow(w,filterParams.y));
}
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
#ifdef FOG_COMPACT_H
    const ivec2 dir=ivec2(1,0);
#else
    p >>= 1;
    const ivec2 dir=ivec2(0,1);
#endif
    float guide=distanceAt(2*p);
    ivec2 a=bound(p-dir),b=bound(p+dir);
    float left=sensitivity(guide,a);
    float right=sensitivity(guide,b);
    result=vec4(fma(value(b),vec3(right),fma(value(a),vec3(left),value(p)))/(left+right+1),1);
}
#endif
