#version 460
// Full-resolution participating media. The per-pixel Bayer phase determines
// the first sample in each cascade. Preserve fp32 accumulation and the
// original cascade boundaries, including nonintegral sample counts.
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_control_flow_attributes : require

layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=0) uniform texture2D cameraDepth;
layout(set=1,binding=1) uniform texture2D shadowDepth;
layout(set=1,binding=2) uniform texture2D attenuation;
layout(set=2,binding=0,std140) uniform Camera {
    layout(offset=64) vec4 projection[2];
    layout(offset=192) vec4 world[3];
};
layout(set=2,binding=1,std140) uniform Fog {
    vec4 bounds[4];
    vec4 tint[4];
    vec4 light;
    vec4 phase;
};
layout(set=2,binding=2,std140) uniform Sun {
    layout(offset=112) vec4 projector[16];
};
layout(set=2,binding=3,std140) uniform Frame {
    layout(offset=8) vec2 extent;
};
layout(set=2,binding=4,std140) uniform Range { vec4 limits; };
layout(push_constant,std430) uniform Slots {
    uint16_t depthSlot;
    uint16_t shadowSlot;
    uint16_t curveSlot;
    uint16_t padding;
};
layout(location=1) in vec2 uv;
layout(location=0) out vec4 scattering;

float dp(vec3 point,vec3 axis) {
    precise float x=point.x*axis.x;
    return fma(point.z,axis.z,fma(point.y,axis.y,x));
}
float affine(vec3 point,vec4 axis) {
    return dp(point,axis.xyz)+axis.w;
}
vec3 worldPosition(vec3 ray,float z) {
    precise vec3 p=ray*z;
    return vec3(affine(p,world[0]),affine(p,world[1]),affine(p,world[2]));
}
vec3 project(vec3 p,int i) {
    return vec3(fma(affine(p,projector[4*i]),0.5,0.5),
                fma(affine(p,projector[4*i+1]),-0.5,0.5),
                affine(p,projector[4*i+2]));
}
float density(float z) {
    return textureLod(sampler2D(attenuation,filters[uint(curveSlot)]),vec2(z*light.w,0),0).x;
}
uint bayer(ivec2 p) {
    // Four low bits of the 4x4 permutation as a scalar register lookup.
    uint index=uint((p.x&3)|((p.y&3)<<2));
    uint packedRow=index<8u ? 0x6e4ca280u : 0x5d7f91b3u;
    return bitfieldExtract(packedRow,int((index&7u)*4u),4);
}

void main() {
#ifdef VOLUME_HALF
    // A reduced target covers one cell per 2x2 block. Take the depth of
    // the block's first pixel, which also guides both reconstruction passes.
    ivec2 raster=ivec2(gl_FragCoord.xy);
    vec2 site=vec2(2*raster)+vec2(0.5);
    vec2 coord=(site-vec2(0.25*bounds[0].w))/extent;
    if(abs(dFdx(uv.x))*extent.x<1.5 || any(notEqual(extent,vec2(textureSize(sampler2D(cameraDepth,filters[uint(depthSlot)]),0)))))
        coord=fma(-vec2(0.25)/extent,vec2(bounds[0].w),uv);
#else
    vec2 coord=fma(-vec2(0.25)/extent,vec2(bounds[0].w),uv);
#endif
    float depth=texture(sampler2D(cameraDepth,filters[uint(depthSlot)]),coord).r;
    float end=fma(depth,limits.y,limits.x);
    precise vec3 ray=vec3(fma(coord,vec2(2,-2),vec2(-1,1))/vec2(projection[0].x,projection[1].y),-1);
#ifdef VOLUME_HALF
    float jitter=float(bayer(ivec2(gl_FragCoord.xy)))*(1.0/16.0);
#else
    float jitter=float(bayer(ivec2(coord*extent)))*(1.0/16.0);
#endif
    precise vec3 direction=ray*inversesqrt(dp(ray,ray));
    float lobe=abs(fma(phase.z,dp(direction,light.xyz),phase.y));
    precise float intensity=phase.x/exp2(log2(lobe)*1.5);
    vec3 outColor=vec3(0);
    vec3 start=worldPosition(ray,bounds[0].x);

    [[unroll]] for(int i=0;i<4;i++) {
        if(i>=int(tint[0].w))break;
        vec3 b=bounds[i].xyz;
        precise float stepZ=(b.y-b.x)/b.z;
        precise float cut=min(end,b.y)-0.1;
        float z=fma(jitter,stepZ,b.x);
        if(i>0 && bounds[i-1].y!=b.x)start=worldPosition(ray,b.x);
        vec3 finish=worldPosition(ray,b.y);

        if(z<cut) {
            vec3 a=project(start,i);
            precise vec3 delta=(project(finish,i)-a)/b.z;
            vec3 p=fma(vec3(jitter),delta,a);
            vec2 tile=vec2(i&1,i>>1)*0.5;
            precise float sum=0;
            // After leaving the atlas, the rest of the ray is unoccluded.
            // Schedule the first density fetch independently of the shadow
            // lookup. A short ray may end after this step. Keep subsequent
            // density reads conditional and accumulate in increasing Z order.
            bool outside=false;
            {
                outside=outside || any(lessThan(p.xy,vec2(0))) || any(greaterThan(p.xy,vec2(1)));
                vec2 at=fma(p.xy,vec2(0.5),tile);
                float d=textureLod(sampler2D(shadowDepth,filters[uint(shadowSlot)]),at,0).x;
                float weightZ=density(z);
                sum+=(z<cut && (outside || p.z<d)) ? weightZ : 0.0;
                z+=stepZ;
                p+=delta;
            }
            if(z<cut) {
                do {
                    outside=outside || any(lessThan(p.xy,vec2(0))) || any(greaterThan(p.xy,vec2(1)));
                    vec2 at=fma(p.xy,vec2(0.5),tile);
                    float d=textureLod(sampler2D(shadowDepth,filters[uint(shadowSlot)]),at,0).x;
                    sum+=(outside || p.z<d) ? density(z) : 0.0;
                    z+=stepZ;
                    p+=delta;
                } while(z<cut);
            }
            precise vec3 weight=intensity*tint[i].xyz;
            outColor=fma(vec3(sum),weight,outColor);
        }
        start=finish;
    }
    scattering=vec4(outColor,0);
}
