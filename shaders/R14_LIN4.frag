#version 460
#extension GL_EXT_samplerless_texture_functions : require
layout(set=0,binding=1) uniform sampler lin;
layout(set=1,binding=0) uniform texture2D src;
layout(location=0) out float result;

void main(){
    vec2 d=vec2(0,1);
#ifdef SCENE_GRID
    vec2 inv=1.0/vec2(textureSize(src,0));
    result=0.25*(textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(-3.5))*inv,0).r+
        textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(-1.5))*inv,0).r+
        textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(0.5))*inv,0).r+
        textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(2.5))*inv,0).r);
#else
    result=0.25*(textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(-3.5))/vec2(1280,720),0).r+
        textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(-1.5))/vec2(1280,720),0).r+
        textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(0.5))/vec2(1280,720),0).r+
        textureLod(sampler2D(src,lin),(gl_FragCoord.xy+d*(2.5))/vec2(1280,720),0).r);
#endif
}
