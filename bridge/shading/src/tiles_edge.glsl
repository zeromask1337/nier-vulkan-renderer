#extension GL_EXT_control_flow_attributes : require
#extension GL_KHR_memory_scope_semantics : require
#define WG gl_ScopeWorkgroup,gl_StorageSemanticsNone,gl_SemanticsRelaxed
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_KHR_shader_subgroup_basic : require
#extension GL_KHR_shader_subgroup_arithmetic : require
// An independent tiled nearest-two search for the specific 96-byte record layout.
// The large-input path is uniform. Every invocation on the tiled path passes
// the same barriers. Iterate set bits by increasing index for equal distances.
layout(local_size_x=32, local_size_y=9) in;
layout(binding=0) uniform texture2D depthTex;
layout(binding=1,std140) uniform Projection { vec4 unused[4]; vec4 lensX,lensY; };
layout(binding=2,std140) uniform Dispatch { uvec2 size; uint pixels; };
layout(binding=3,std140) uniform Depth { vec4 range; };
struct Box { vec4 state,x,y,z,pad,extent; };
layout(binding=4,std430) readonly buffer InputBoxes { Box boxes[]; };

layout(binding=5,std430) writeonly buffer Neighbors { uvec2 outputs[]; };

const uint bins=2u;
shared uint masks[4*bins], lo[bins], hi[bins], nearest[bins], second[bins];
const float farLimit=10000.0;
const uint none=0xffffffffu;
uint key(float f) {
    uint u=floatBitsToUint(f);
    return (u>>31)!=0u ? ~u : (u^0x80000000u);
}
float unkey(uint u) {
    return uintBitsToFloat((u>>31)!=0u ? (u^0x80000000u) : ~u);
}
bool finite3(vec3 a) {
    // The magnitude bits of every finite float are below +infinity.
    return all(lessThan(floatBitsToUint(a)&uvec3(0x7fffffffu),uvec3(0x7f800000u)));
}
float projectBox(vec4 row,vec3 p) {
    precise float a=p.x*row.x;
    precise float b=fma(p.y,row.y,a);
    precise float c=fma(p.z,row.z,b);
    precise float d=fma(1.0,row.w,c);
    return d;
}
float metric(vec3 a) {
    precise float x=a.x*a.x;
    precise float y=fma(a.y,a.y,x);
    precise float z=fma(a.z,a.z,y);
    precise float score=z+1.0;
    return score;
}
// The extremal corner for each row can be different. Use the same ordered
// operations as the exact pixel test at both corners, including rounding.
vec2 interval(vec4 row,vec3 l,vec3 h) {
    bvec3 pos=greaterThanEqual(row.xyz,vec3(0));
    return vec2(projectBox(row,mix(h,l,pos)),projectBox(row,mix(l,h,pos)));
}
shared vec4 rows[4*128];
shared uint longList;
shared uint possible[bins], following[bins], seed[bins];
shared uvec2 fixedPair[bins];
shared uint activeIDs[128], activeCount;
float distanceScore(uint i,vec3 p) {
    uint q=i;
    vec4 x=rows[q], y=rows[q+128], z=rows[q+256];
    vec3 v=vec3(projectBox(x,p),projectBox(y,p),projectBox(z,p));
    vec3 e=(rows[q+384]).xyz;
    precise vec3 diff=max(abs(v)-e,0.0);
    return metric(diff);
}
void consider(uint i,vec3 p,inout vec2 scores,inout uvec2 ids) {
    float score=distanceScore(i,p);
    bool wins=score<scores.x;
    bool next=score<scores.y;
    ids=uvec2(wins?i:ids.x,wins?ids.x:(next?i:ids.y));
    scores=vec2(wins?score:scores.x,wins?scores.x:(next?score:scores.y));
}
void considerRunnerUp(uint i,vec3 p,inout vec2 scores,inout uvec2 ids) {
    float score=distanceScore(i,p);
    if(score<scores.y) { scores.y=score; ids.y=i; }
}
void extra(uint i,vec3 p,inout vec2 scores,inout uvec2 ids) {
    vec4 x=boxes[i].x,y=boxes[i].y,z=boxes[i].z;
    vec3 v=vec3(projectBox(x,p),projectBox(y,p),projectBox(z,p));
    vec3 e=boxes[i].extent.xyz;
    precise vec3 diff=max(abs(v)-e,0.0);
    float score=metric(diff);
    bool wins=score<scores.x;
    bool next=score<scores.y;
    ids=uvec2(wins?i:ids.x,wins?ids.x:(next?i:ids.y));
    scores=vec2(wins?score:scores.x,wins?scores.x:(next?score:scores.y));
}
const uvec2 stepXY=uvec2(2u,2u);

uvec2 winner(uvec2 pixel,float d, vec2 scale,vec2 proj) {
    if(!(d<2000.0))return uvec2(0x01800000u);
    uint bin=uint(d>=14.0);
    if(fixedPair[bin].x!=0u)return fixedPair[bin];
    precise vec2 uv=fma(vec2(pixel),vec2(scale.x,-scale.y),vec2(-1,1));
    precise vec3 p=vec3(proj*(d*uv),-d);
    uvec2 ids=uvec2(0);
    vec2 scores=vec2(farLimit);
    for(uint word=0u;word<(longList!=0u?4u:1u);word++){
        uint m=masks[4u*bin+word];
        while(m!=0u){
            uint i=word*32u+uint(findLSB(m));
            m&=m-1u;
            consider(i,p,scores,ids);
        }
    }
    vec2 weight=vec2(1,0);
    if(scores.y<farLimit){
        float sum=max(scores.x+scores.y,0.01);
        vec2 ratio=scores/sum;
        precise float tail=1.0-ratio.y;
        weight=vec2(1.0-ratio.x,tail);
    }
    return (floatBitsToUint(vec2(weight.x,1.0-weight.y))&0x01ffffffu)|(ids<<25u);
}
uvec2 pos(uvec2 anchor,uint i){return min(anchor+uvec2(i&1u,i>>1u),size-1u);}
void swapIf(inout float a,inout float b,inout uint i,inout uint j){
    if(a>b){float h=a;a=b;b=h;uint k=i;i=j;j=k;}
}
void main() {
    uvec2 grid=(size+stepXY-1u)/stepXY;
    if(any(greaterThanEqual(gl_WorkGroupID.xy,(grid+uvec2(31u,17u))/uvec2(32u,18u))))return;

    uint n=uint(boxes.length()), t=gl_LocalInvocationIndex;


    // Reserve the second half of the 32-byte allocation for full pairs when
    // a seven-bit index cannot represent every input. The first word is then
    // an out-of-range weight sentinel, the second is a uvec2 offset.
    if(n>128u) {
      precise vec2 scale=vec2(1.0)/(vec2(size)*0.5);
      precise vec2 proj=vec2(1.0)/vec2(lensX.x,lensY.y);
      for(uint sub=0u;sub<2u;sub++){
    uvec2 cell=gl_WorkGroupID.xy*uvec2(32u,18u)+uvec2((t%16u)+sub*16u,t/16u);
        uvec2 pixel=cell*stepXY;
    uint fullIndex=pixel.y*size.x+pixel.x;
        uint address=cell.y*grid.x+cell.x;
    bool valid=fullIndex<pixels && all(lessThan(pixel,size));
    float d=valid ? fma(texelFetch(depthTex,ivec2(pixel),0).r,range.y,range.x) : 2000.0;
    bool visible=valid && d<2000.0;
    precise vec2 uv=fma(vec2(pixel),vec2(scale.x,-scale.y),vec2(-1,1));
    precise vec3 p=vec3(proj*(d*uv),-d);

    uint bin=uint(d>=14.0);

        if(!valid)continue;
        uvec2 ids=uvec2(none);
        vec2 scores=vec2(farLimit);
        if(visible) for(uint i=0u;i<n;++i) if(boxes[i].state.w!=0.0) extra(i,p,scores,ids);
    vec2 weight=vec2(1,0);
    if(ids.y!=none) {
        float sum=max(scores.x+scores.y,0.01);
        vec2 ratio=scores/sum;
        // Keep the second subtraction separately rounded on this driver.
        precise float tail=1.0-ratio.y;
        weight=vec2(1.0-ratio.x,tail);
    }

        uvec2 indexes=mix(ids,uvec2(0),equal(ids,uvec2(none)));
        uint spill=(pixels+address)*2u;
        outputs[spill]=floatBitsToUint(vec2(indexes));
        outputs[spill+1u]=floatBitsToUint(weight);
        outputs[address]=uvec2(0x3dffffffu,spill);
      }
      return;
    }
    if(t<4u*bins) masks[t]=0u;
    if(t<bins) {
        lo[t]=none;
        hi[t]=0u;
        nearest[t]=second[t]=floatBitsToUint(farLimit);
        possible[t]=following[t]=none;
    }
    if(t==0u) {
        longList=activeCount=0u;
    }
    barrier();
    // Read each flag just once. Compaction order is immaterial because
    // both the tie certificates and the candidate masks use original IDs.
    if(t<n && boxes[t].state.w!=0.0) {
        uint slot=atomicAdd(activeCount,1u,WG);
        activeIDs[slot]=t;
        rows[t]=boxes[t].x;
        rows[t+128]=boxes[t].y;
        rows[t+256]=boxes[t].z;
        rows[t+384]=boxes[t].extent;
    }
    const uint repetitions=2u;
    vec4 zs[repetitions];
    uvec2 nearKey=uvec2(none), farKey=uvec2(0u);
    precise vec2 scale=vec2(1.0)/(vec2(size)*0.5);
    precise vec2 proj=vec2(1.0)/vec2(lensX.x,lensY.y);
    [[unroll]]for(uint sub=0u;sub<repetitions;++sub){
        uvec2 cell=gl_WorkGroupID.xy*uvec2(32u,18u)+uvec2((t%16u)+sub*16u,t/16u);
        uvec2 pixel=cell*stepXY;
        uint fullIndex=pixel.y*size.x+pixel.x;
        uint address=cell.y*grid.x+cell.x;
        bool valid=fullIndex<pixels && all(lessThan(pixel,size));
        uvec2 anchor=pixel;
        [[unroll]] for(uint lane=0u;lane<4u;lane++){
        pixel=pos(anchor,lane);
        float d=valid ? fma(texelFetch(depthTex,ivec2(pixel),0).r,range.y,range.x) : 2000.0;
        bool visible=valid && d<2000.0;
        precise vec2 uv=fma(vec2(pixel),vec2(scale.x,-scale.y),vec2(-1,1));
        precise vec3 p=vec3(proj*(d*uv),-d);

        uint bin=uint(d>=14.0);
        zs[sub][lane]=d;
        bool usable=visible && finite3(p);
        // Zero sorts below every finite key. It carries an unsafe flag
        // through the near-bin minimum, even for an unsafe far point.
        if(visible && !usable) nearKey.x=0u;
        uint k=key(d);
        bvec2 useBin=bvec2(usable && bin==0u,usable && bin==1u);
        nearKey=min(nearKey,mix(uvec2(none),uvec2(k),useBin));
        farKey=max(farKey,mix(uvec2(0u),uvec2(k),useBin));
    }
    }
    // Every lane participates. The empty values are identities for the
    // unsigned reductions, including the shared updates by the nine leaders.
    nearKey=subgroupMin(nearKey);
    farKey=subgroupMax(farKey);
    if(subgroupElect()) {
        [[unroll]]for(uint j=0u;j<bins;++j) {
            atomicMin(lo[j],nearKey[j],WG);
            atomicMax(hi[j],farKey[j],WG);
        }
    }
    barrier();
    uint slot=t%128u, cluster=t/128u;
    // The test is uniform after the barrier and excludes unsafe tiles.
    // If any visible point was unsafe, retain every enabled candidate
    // in both bins and do not issue any enclosure certificates.
    bool enabled=cluster<bins && slot<activeCount && (lo[0]==0u || lo[cluster]!=none);
    uint tid=enabled ? activeIDs[slot] : 0u;
    bool encloses=false;
    float lower=0.0;
    if(enabled && lo[0]!=0u) {
        float d0=unkey(lo[cluster]),d1=unkey(hi[cluster]);
        uvec2 origin=gl_WorkGroupID.xy*uvec2(32u,18u)*stepXY;
        precise vec2 uv0=fma(vec2(origin),vec2(scale.x,-scale.y),vec2(-1,1));
        precise vec2 uv1=fma(vec2(origin+uvec2(63u,35u)),vec2(scale.x,-scale.y),vec2(-1,1));
        precise vec2 a0=proj*(d0*uv0),a1=proj*(d0*uv1);
        precise vec2 b0=proj*(d1*uv0),b1=proj*(d1*uv1);
        vec3 a=vec3(min(min(a0,a1),min(b0,b1)),-d1);
        vec3 b=vec3(max(max(a0,a1),max(b0,b1)),-d0);
        vec2 x=interval(rows[tid],a,b), y=interval(rows[tid+128],a,b), z=interval(rows[tid+256],a,b);
        vec3 l=vec3(x.x,y.x,z.x), h=vec3(x.y,y.y,z.y), e=rows[tid+384].xyz;
        if(finite3(l) && finite3(h) && finite3(e) && all(greaterThanEqual(e,vec3(0)))) {
            encloses=all(greaterThanEqual(l,-e)) && all(lessThanEqual(h,e));
            precise vec3 left=max(-h-e,vec3(0)),right=max(l-e,vec3(0));
            lower=metric(max(left,right));
            precise vec3 farthest=max(max(abs(l),abs(h))-e,vec3(0));
            uint upper=floatBitsToUint(metric(farthest));
            // Each insertion passes the displaced minimum or the new value to
            // the next slot. Two distinct records with equal scores both count.
            uint old=atomicMin(nearest[cluster],upper,WG);
            atomicMin(second[cluster],max(old,upper),WG);
        }
    }
    // Keep the first two IDs that could round to 1, including unknown
    // bounds (lower=0). The low bit marks an uncertified ID. A preceding
    // near miss can tie even though the point is just outside its box.
    if(enabled && lower<=1.0) {
        uint entry=tid*2u+uint(!encloses);
        uint old=atomicMin(possible[cluster],entry,WG);
        atomicMin(following[cluster],max(old,entry),WG);
    }
    barrier();
    if(t<bins) {
        uint first=possible[t], next=following[t];
        seed[t]=(first&1u)==0u ? first>>1u : none;
        fixedPair[t]=uvec2(0u);
        if(((first|next)&1u)==0u) {
            // Both scores are exactly 1. Both packed weights are 0.5.
            uvec2 ids=uvec2(first,next)>>1u;
            fixedPair[t]=uvec2(0x01000000u)|(ids<<25u);
        }
    }
    // An equality can still change which index wins. Preserve original ordering.
    if(enabled && lower<=uintBitsToFloat(second[cluster])) {
        atomicOr(masks[(tid>>5)+cluster*4u],1u<<(tid&31u),WG);
        if(tid>=32u)atomicOr(longList,1u,WG);
    }
    barrier();

    [[unroll]] for(uint sub=0u;sub<2u;sub++){
        uvec2 cell=gl_WorkGroupID.xy*uvec2(32u,18u)+uvec2((t%16u)+sub*16u,t/16u);
        uvec2 anchor=cell*2u;
        if(any(greaterThanEqual(anchor,size)))continue;
        uint q=cell.y*grid.x+cell.x;
        vec4 z=zs[sub];
        vec2 l=min(z.xy,z.zw),h=max(z.xy,z.zw);
        bool edge=max(h.x,h.y)-min(l.x,l.y)>=0.1;
        uint address=grid.x*grid.y+COUNT*q;
        uint bits=0u;
        uvec4 order=uvec4(0,1,2,3);
#if COUNT==2
        if(edge){
            swapIf(z.x,z.y,order.x,order.y);
            swapIf(z.y,z.z,order.y,order.z);
            swapIf(z.x,z.y,order.x,order.y);
            swapIf(z.z,z.w,order.z,order.w);
            swapIf(z.y,z.z,order.y,order.z);
            swapIf(z.x,z.y,order.x,order.y);
            vec3 gap=z.yzw-z.xyz;
            uint cut=gap.x>=max(gap.y,gap.z)?1u:(gap.y>=gap.z?2u:3u);
            bits=(1u<<order.w)|(cut<=2u?1u<<order.z:0u)|(cut==1u?1u<<order.y:0u);
            order.xy=uvec2(order[(cut-1u)/2u],order[(cut+3u)/2u]);
        }
#endif
        if(edge)outputs[q]=uvec2(0x3cffffffu,address|(bits<<28u));
        [[dont_unroll]] for(uint r=0u;r<(edge?uint(COUNT):1u);r++){
            uint ix=order[r];
            outputs[edge?address+r:q]=winner(pos(anchor,ix),zs[sub][ix],scale,proj);
        }
    }
}
