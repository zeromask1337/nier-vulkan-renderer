#version 460
// Optional spatial edge filter inserted before the scene color grade.
// The two inputs stand for the original sample and its coordinates.
// UI composition, bloom and the game's color transform remain intact.
layout(set=0,binding=0) uniform sampler2D scene;
layout(location=0) in vec2 uv;
layout(location=1) in vec4 original;
layout(location=0) out vec4 filtered;

const vec2 pixel=vec2(1./2560.,1./1440.);
float light(vec3 p) {
    return dot(p,vec3(.25,.625,.125));
}
void main() {
    vec3 n=textureLod(scene,uv-vec2(0,pixel.y),0).rgb;
    vec3 s=textureLod(scene,uv+vec2(0,pixel.y),0).rgb;
#ifdef CONTOUR_FAST
    // A lower bound for contrast, and an upper bound for slope. All
    // samples here are at explicit LOD. Reconverge before the grade.
    float vertical=abs(light(n)-light(s));
    vec3 dest=original.rgb;
    if(vertical>max(.012,max(light(n),light(s))*.1125)) {
#endif
    vec3 e=textureLod(scene,uv+vec2(pixel.x,0),0).rgb;
    vec3 w=textureLod(scene,uv-vec2(pixel.x,0),0).rgb;
    vec3 c=original.rgb;
    float l=light(c);
    float ln=light(n);
    float ls=light(s);
    float le=light(e);
    float lw=light(w);
    float top=max(l,max(max(ln,ls),max(le,lw)));
    float bottom=min(l,min(min(ln,ls),min(le,lw)));
    float range=top-bottom;
    // Favor diagonals where the signal changes in both directions.
    // Avoid smoothing single-axis ramps and straight borders.
    float slope=min(abs(ln-ls),abs(le-lw));
    float contrast=max(top*.1125,.012);
    float a=clamp((slope-contrast)*2.0/max(.001,range),0.0,1.0);
    float strength=min(1.,(.13+l*2.)/max(.001,range));
    vec3 average=(n+s+e+w)*.25;
#ifndef CONTOUR_FAST
    vec3 dest;
#endif
    dest=fma(vec3(.56*a*strength),average-c,c);
#ifdef CONTOUR_FAST
    }
#endif
    // The target instruction has precisely three RGB users.
    filtered=vec4(dest,1.0);
}
