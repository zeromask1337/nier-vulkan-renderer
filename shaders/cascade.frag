#version 460
#ifdef CASCADE_C4
#define CASCADE_FAST
#endif
#if defined(CASCADE_FAST) && !defined(CASCADE_PROJECTED)
#extension GL_EXT_samplerless_texture_functions : require
#endif
// Screen-space shadow evaluation with fixed cascade projections.
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_control_flow_attributes : require

layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=0) uniform texture2D cameraDepth;
layout(set=1,binding=1) uniform texture2D atlas;
layout(set=2,binding=1,std140) uniform Camera {
    layout(offset=192) vec4 world[3];
};
layout(set=2,binding=2,std140) uniform Shadows {
    vec4 depthScale;
    vec4 offsetScale;
    vec4 texelPitch;
    layout(offset=112) vec4 planes[16];
};
layout(set=2,binding=3,std140) uniform Distance { vec4 limits; };
layout(push_constant) uniform Samplers {
    layout(offset=0) uint16_t linearSlot;
    uint16_t testSlot;
};
#ifdef CASCADE_PROJECTED
layout(location=1) centroid in vec2 uv;
layout(location=2) centroid in vec4 ray;
#else
layout(location=1) in vec2 uv;
layout(location=2) in vec4 ray;
#endif
layout(location=0) out vec4 mask;

float project(vec4 p,vec4 axis) {
    precise float a=p.x*axis.x;
    return fma(p.w,axis.w,fma(p.z,axis.z,fma(p.y,axis.y,a)));
}

bool inside(vec4 p,int i,out vec3 q) {
    int k=i*4;
    float w=project(p,planes[k+3]);
    precise float bias=depthScale[i]*offsetScale[i];
    q=vec3(project(p,planes[k])/w,project(p,planes[k+1])/w,
           fma(-bias,0.1,project(p,planes[k+2])/w));
    return max(max(abs(q.z),abs(q.y)),abs(q.x))<=0.99;
}

float visibility(vec3 q,vec2 origin,float stepSize) {
    vec2 p=fma(vec2(q.x+1.0,1.0-q.y),vec2(0.25),origin);

    // Each gather returns four individual depth comparisons. At half a
    // texel per step the extreme positions are 1.5 texels apart. Their
    // two 2x2 footprints along each axis overlap or touch, so all 17 taps
    // are covered by the four gathers. Filtered corner values alone are
    // unsafe since the hardware can round a partial coverage to zero.
#if defined(CASCADE_FAST) && !defined(CASCADE_PROJECTED)
    // The host verified the single-level, 2048-square D32 view.
    bool valid=stepSize==0.5/2048.0;
#else
    ivec2 extent=textureSize(sampler2DShadow(atlas,filters[uint(testSlot)]),0);
    bool valid=all(equal(extent,ivec2(2048))) && stepSize==0.5/2048.0;
#endif
    #define TEXELS(X,Y) textureGather(sampler2DShadow(atlas,filters[uint(testSlot)]), \
        fma(vec2(X,Y),vec2(stepSize),p),q.z)
#if (defined(CASCADE_SAFE9) || defined(CASCADE_FAST)) && !defined(CASCADE_PROJECTED)
    // At 0.75 the extreme footprints can have a gap. Add the middle
    // row and column only if all four corners agree. Adjacent centers
    // are 1.125 texels apart, covering all 17 filtered footprints.
    bool wide=
#ifndef CASCADE_FAST
              all(equal(extent,ivec2(2048))) &&
#endif
              stepSize==0.75/2048.0 && all(lessThanEqual(abs(q),vec3(0.99)));
    if(valid || wide){
#else
    if(valid){
#endif
#ifdef CASCADE_C4
        // Opt-in approximation for the validated native depth path.
        #define L(P) textureLod(sampler2DShadow(atlas,filters[uint(testSlot)]),vec3(P,q.z),0.0)
        vec2 b=floor(p*2048.0+0.5)/2048.0;
        float n=(L(b+vec2(-1,-1)*(1.0/2048.0))+L(b+vec2(-1,1)*(1.0/2048.0))+L(b+vec2(1,-1)*(1.0/2048.0))+L(b+vec2(1,1)*(1.0/2048.0)))*.25;
        #undef L
        if(n==0.0 || n==1.0)return 1.0-n;
#else
        vec4 lo=TEXELS(-1.5,-1.5)+TEXELS(1.5,-1.5);
        vec4 hi=TEXELS(-1.5, 1.5)+TEXELS(1.5, 1.5);
        float n=dot(lo+hi,vec4(0.0625));
        if(valid && (n==0.0 || n==1.0))return 1.0-n;
#if (defined(CASCADE_SAFE9) || defined(CASCADE_FAST)) && !defined(CASCADE_PROJECTED)
        if(wide && (n==0.0 || n==1.0)){
            vec4 m=TEXELS(0.0,-1.5)+TEXELS(0.0,1.5)+TEXELS(-1.5,0.0)+TEXELS(1.5,0.0)+TEXELS(0.0,0.0);
            // All ones leave a small residual after the ordered sum and
            // separately rounded multiply. Preserve its exact float bits.
            if(dot(m,vec4(1))==20.0*n)return n==0.0 ? 1.0 : uintBitsToFloat(0x34400000u);
        }
#endif
#endif
    }
    #undef TEXELS
    // Keep comparison sampling, evaluation order, and the zero test intact.
    #define TAP(X,Y) textureLod(sampler2DShadow(atlas,filters[uint(testSlot)]), \
        vec3(fma(vec2(X,Y),vec2(stepSize),p),q.z),0.0)
    float s=textureLod(sampler2DShadow(atlas,filters[uint(testSlot)]),vec3(p,q.z),0.0);
    s=fma(TAP( 0.5, 0.5),0.8,s);
    s=fma(TAP(-0.5,-0.5),0.8,s);
    s=fma(TAP(-0.5, 0.5),0.8,s);
    s=fma(TAP( 0.5,-0.5),0.8,s);
    s=fma(TAP(-1.5, 0.5),0.45,s);
    s=fma(TAP( 1.5,-0.5),0.45,s);
    s=fma(TAP(-0.5, 1.5),0.45,s);
    s=fma(TAP( 0.5,-1.5),0.45,s);
    if(s==0.0) return 1.0;
    s=fma(TAP( 1.5, 1.5),0.15,s);
    s=fma(TAP(-1.5,-1.5),0.15,s);
    s=fma(TAP(-1.5, 1.5),0.15,s);
    s=fma(TAP( 1.5,-1.5),0.15,s);
    s=fma(TAP( 1.5, 0.5),0.45,s);
    s=fma(TAP(-1.5,-0.5),0.45,s);
    s=fma(TAP( 0.5, 1.5),0.45,s);
    s=fma(TAP(-0.5,-1.5),0.45,s);
    #undef TAP
    precise float factor=s*0.1190476194024086;
    return 1.0-factor;
}

#ifdef CASCADE_PROJECTED
// Four independent projectors write the four components of the mask.
// An out-of-range projection contributes zero to just its own component.
float light(vec4 p,int i,vec2 origin) {
    int k=i*4;
    float w=project(p,planes[k+3]);
    vec2 xy=vec2(project(p,planes[k]),project(p,planes[k+1]))/w;
    if(any(greaterThan(abs(xy),vec2(0.99))))return 0.0;
    float z=fma(-offsetScale.x,0.25,project(p,planes[k+2])/w);
    return visibility(vec3(xy,z),origin,texelPitch.x);
}
#endif
void main() {
#if defined(CASCADE_FAST) && !defined(CASCADE_PROJECTED)
    float z=texelFetch(cameraDepth,ivec2(gl_FragCoord.xy),0).r;
#else
    float z=texture(sampler2D(cameraDepth,filters[uint(linearSlot)]),uv).r;
#endif
    float d=fma(z,limits.y,limits.x);
    precise vec2 xy=(d*ray.xy)*ray.zw;
    vec4 camera=vec4(xy,-d,1.0);
    vec4 p=vec4(project(camera,world[0]),project(camera,world[1]),project(camera,world[2]),1.0);
#ifdef CASCADE_PROJECTED
    mask=vec4(light(p,0,vec2(0.0,0.0)), light(p,1,vec2(0.5,0.0)),
              light(p,2,vec2(0.0,0.5)), light(p,3,vec2(0.5,0.5)));
#else
    vec3 q;
    vec2 origin;
    float pitch;
    if(inside(p,0,q))      { origin=vec2(0,0);     pitch=texelPitch.x; }
    else if(inside(p,1,q)) { origin=vec2(0.5,0);   pitch=texelPitch.y; }
    else if(inside(p,2,q)) { origin=vec2(0,0.5);   pitch=texelPitch.z; }
    else if(inside(p,3,q)) { origin=vec2(0.5,0.5); pitch=texelPitch.w; }
    else { mask=vec4(1);return; }
    mask=vec4(visibility(q,origin,pitch));
#endif
}
