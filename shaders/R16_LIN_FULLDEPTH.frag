#version 460
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=1) uniform sampler lin;
layout(set=1,binding=0) uniform texture2D src;
layout(location=0) out float result;
layout(set=1,binding=1) uniform texture2D depthTex;
#ifdef SCENE_GRID
#define GRID vec2(textureSize(depthTex,0))
#else
#define GRID vec2(2560,1440)
#endif
void main(){
    uvec2 p=uvec2(gl_FragCoord.xy);
    bool farZ=floatBitsToUint(texelFetch(depthTex,ivec2(p),0).r)>0x3ba38392u;
    result=farZ?1.:textureLod(sampler2D(src,lin),gl_FragCoord.xy/GRID,0.).r;
}
