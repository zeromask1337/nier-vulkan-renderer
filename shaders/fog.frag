#version 460
// Separable seven-tap bilateral filter. Four sampled pairs cover an
// eight-pixel span shared by neighboring fragments in the same quad.
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_KHR_shader_subgroup_quad : require
layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=0) uniform texture2D source;
layout(set=1,binding=1) uniform texture2D z;
layout(set=2,binding=0,std140) uniform Range { vec4 filterParams; };
layout(set=2,binding=1,std140) uniform Extent { vec4 halfStepSize; };
layout(push_constant) uniform Samplers { uint16_t colorSlot; uint16_t depthSlot; };
layout(location=1) in vec2 uv;
layout(location=0) out vec4 result;

#if defined(FOG_CELL_H) || defined(FOG_CELL_V)
// Read the same depth site the reduced ray used. Only the final vertical
// pass uses the full-resolution destination depth to reject neighboring taps.
vec4 pairAt(ivec2 cell) {
    ivec2 at=clamp(cell,ivec2(0),ivec2(2559,1439));
    vec3 rgb=texelFetch(sampler2D(source,filters[uint(colorSlot)]),at,0).xyz;
    float d=texelFetch(sampler2D(z,filters[uint(depthSlot)]),at,0).x;
    return vec4(rgb,d);
}
float edge(float a,float b) {
    float w=clamp(fma(-abs(a-b),filterParams.x,1.0),0.0,1.0);
    return filterParams.y==1.0 ? w : exp2(log2(w)*filterParams.y);
}
void addTap(vec4 t,float d,float s,inout vec3 c,inout float sum){
    float w=edge(t.w,d)*s;
    c=fma(t.xyz,vec3(w),c);
    sum+=w;
}
ivec2 clampCell(ivec2 p) { return clamp(p,ivec2(0),ivec2(2558,1438)); }
void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    ivec2 cell=p&(~1);
    vec3 total;
    float count;
#ifdef FOG_CELL_H
    vec4 center=pairAt(cell);
    total=center.xyz;
    count=1.0;
    addTap(pairAt(clampCell(cell-ivec2(2,0))),center.w,0.8,total,count);
    addTap(pairAt(clampCell(cell+ivec2(2,0))),center.w,0.8,total,count);
#else
    float guide=texelFetch(sampler2D(z,filters[uint(depthSlot)]),p,0).x;
    vec4 center=pairAt(cell);
    total=center.xyz;
    count=1.0;
    addTap(pairAt(clampCell(cell-ivec2(0,2))),guide,0.8,total,count);
    addTap(pairAt(clampCell(cell+ivec2(0,2))),guide,0.8,total,count);
#endif
    result=vec4(total/count,1);
}
#else
#ifdef FOG_H
#define XY(x) ivec2(x,0)
#define ALONG(v) v.x
#define FLIP(x) subgroupQuadSwapHorizontal(x)
#else
#define XY(x) ivec2(0,x)
#define ALONG(v) v.y
#define FLIP(x) subgroupQuadSwapVertical(x)
#endif
#define SOURCE sampler2D(source,filters[uint(colorSlot)])
#define Z sampler2D(z,filters[uint(depthSlot)])
vec4 point(int i){
    vec2 p=uv+vec2(XY(i))/halfStepSize.zw;
    return vec4(textureLod(SOURCE,p,0).xyz,textureLod(Z,p,0).x);
}
#define AT(i) point(i)


float weight(float a,float b){
    float w=clamp(fma(-abs(a-b),filterParams.x,1.0),0.0,1.0);
    return exp2(log2(w)*filterParams.y);
}
void stepFilter(vec4 p,float z0,float s,inout vec3 c,inout float sum){
    float w=weight(p.w,z0);
    precise float k=w*s;
    c=fma(p.xyz,vec3(k),c);
    sum=fma(w,s,sum);
}
// A quad can share odd-offset taps if both fragments use the same
// single-mip texel grid. A helper next to a triangle boundary must vote too.
// The layer verifies both images and their samplers. A nonstandard UV
// mapping uses the three direct taps on the same single mip.
void main() {
    vec2 dim=halfStepSize.zw;
    bool odd=(int(ALONG(gl_FragCoord))&1)!=0;
    vec4 a=AT(-3), c=AT(-1), e=AT(1), g=AT(3);
    vec4 b=FLIP(odd?a:c),d=FLIP(odd?c:e),f=FLIP(odd?e:g);
    bool ok=all(equal(dim,vec2(textureSize(SOURCE,0)))) && all(lessThan(abs(uv*dim-gl_FragCoord.xy),vec2(0.125)));
    int lane=int(ALONG(gl_FragCoord));
    int partner=FLIP(ok?lane:-1);
    if(!ok || partner!=(lane^1)) {
        b=AT(-2);
        d=AT(0);
        f=AT(2);
    }
    vec3 outColor=d.xyz;
    float sum=1.0;
    stepFilter(a,d.w,0.1,outColor,sum);
    stepFilter(b,d.w,0.4,outColor,sum);
    stepFilter(c,d.w,0.8,outColor,sum);
    stepFilter(e,d.w,0.8,outColor,sum);
    stepFilter(f,d.w,0.4,outColor,sum);
    stepFilter(g,d.w,0.1,outColor,sum);
    result=vec4(outColor/sum,1);
}
#endif
