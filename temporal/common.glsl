// Vulkan 1.2. Both shaders use the same set. All samplers clamp to edge.
// First 96 bytes match nvr::fsr::Reproject. Vectors are previous minus
// current, in unjittered UVs. screen.xy = 1/display, .zw = input/display.
layout(push_constant) uniform Constants {
    vec4 prevX, prevY, prevW;
    vec4 ray;                      // inverse focal, camera Z sign, spare
    vec4 pixel;                    // 1/render, jitter (input pixels)
    vec4 config;                   // near, far, object scale, reset
    vec4 screen;
};
layout(binding=0) uniform sampler2D hdr;
layout(binding=1) uniform sampler2D depth;
layout(binding=2,rgba8) uniform readonly image2D objects;
layout(binding=3,rg16f) uniform writeonly image2D outVelocity;
layout(binding=4,r8) uniform writeonly image2D outMask;
layout(binding=5) uniform sampler2D velocity;
layout(binding=6) uniform sampler2D reactive;
layout(binding=7) uniform sampler2D history;
layout(binding=8,r11f_g11f_b10f) uniform writeonly image2D result;

const vec3 lumaWeights=vec3(.25,.5,.25);
float min4(vec4 x) { return min(min(x.x,x.y), min(x.z,x.w)); }

// Each gather surrounds a corner of the current texel. Smaller normalized
// distance is closer. At a depth discontinuity, evaluate the closest plane
// on the current ray. On that plane the motion is defined right at p.
vec3 motionAt(ivec2 p) {
    vec2 corner=vec2(p)*pixel.xy;
    vec4 a=textureGather(depth,corner);
    vec4 b=textureGather(depth,corner+vec2(pixel.x,0));
    vec4 c=textureGather(depth,corner+vec2(0,pixel.y));
    vec4 d=textureGather(depth,corner+pixel.xy);
    float z=min(min(min4(a),min4(b)),min(min4(c),min4(d)));
    z=clamp(z, 0.0, 1.0);
    float eye=fma(z,config.y-config.x,config.x);
    vec2 uv=(vec2(p)+.5-pixel.zw)*pixel.xy;
    vec2 xy=fma(uv,vec2(2,-2),vec2(-1,1));
    vec4 pos=vec4(xy*ray.xy*eye,ray.z*eye,1);
    float w=dot(prevW,pos);
    vec2 v=(.5-uv)+vec2(.5,-.5)*vec2(dot(prevX,pos),dot(prevY,pos))/max(w,.0001);
    // Gather order (+0,+1),(+1,+1),(+1,+0),(+0,+0).
    // If the center is behind the dilated foreground, reduce confidence.
    bool behind=a.y-z > .02*(z+config.x/(config.y-config.x));
    float mask=0.;
    if (config.z!=0.) {
        ivec2 q=p;
        if (z!=a.y) {
            ivec2 off= z==a.x ? ivec2(-1,0) : z==a.z ? ivec2(0,-1) :
                       z==b.y ? ivec2(1,0) : z==c.y ? ivec2(0,1) :
                       z==a.w ? ivec2(-1,-1) : z==b.z ? ivec2(1,-1) :
                       z==c.x ? ivec2(-1,1) : ivec2(1,1);
            q=clamp(p+off,ivec2(0),textureSize(depth,0)-1);
        }
        vec2 code=imageLoad(objects,min(q/2,imageSize(objects)-1)).rg-.5;
        float m=max(abs(code.x),abs(code.y));
        if(m>1./255.) {
            if(m<.49) {
                v+=code*vec2(-1,1)*config.z;
                mask=max(mask,.25);
            } else mask=max(mask,.65);
        }
    }
    if(config.w!=0.)return vec3(0,0,1);
    if(!(w>0.) || !all(lessThanEqual(abs(v),vec2(1)))) return vec3(0,0,1);
    // Jitter alone is not evidence that the background has been exposed.
    if(behind) {
        float speed=smoothstep(.35,2.,length(v/screen.xy));
        if(speed<1.) {
            // Search a little farther into the visible surface. This avoids
            // invalidating a static silhouette only because the current
            // jitter landed on the opposite side of the edge.
            vec2 dir=vec2(float(a.x==z)-float(b.y==z),float(a.z==z)-float(c.y==z));
            vec2 testUV=uv+v+dir*(pixel.xy*.5);
            float now=dot(texelFetch(hdr,p,0).rgb,lumaWeights);
            float old=dot(textureLod(history,testUV,0.).rgb,lumaWeights);
            float mismatch=abs(now-old)/(max(now,old)+.06);
            speed=max(speed,smoothstep(.60,.90,mismatch));
        }
        mask=max(mask,speed);
    }
    return vec3(v,mask);
}
#ifndef SPLIT
#define SPLIT 1
#endif
#if SPLIT
layout(binding=9,rgba16f) uniform writeonly image2D outA;
layout(binding=10,rgba16f) uniform writeonly image2D outB;
layout(binding=11) uniform sampler2D clipA;
layout(binding=12) uniform sampler2D clipB;
// Store the distance to one for bright, tone-mapped luminance. Storing
// values very close to one in binary16 can otherwise destroy HDR range.
float packY(float y) {return y>.5 ? y-1. : y;}
float unpackY(float y) {return y<0. ? y+1. : y;}
#endif
