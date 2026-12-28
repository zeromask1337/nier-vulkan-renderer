#version 460
#extension GL_EXT_control_flow_attributes : require

// One vertex per 16x16 cell. A geometry stage emits only occupied
// rectangles or one full-screen triangle when the image is busy.
layout(set=0, binding=0) uniform sampler2D particles;
layout(location=0) flat out ivec3 tile;
const vec2 invHalf=1.0/vec2(1280,720);

// A bilinear footprint at the boundary can reach a half texel in the
// neighboring square. Include the one-texel halo on all sides. Gathering
// alpha at a texel corner tests all four values without averaging them.
bool occupied(ivec2 origin) {
    // All non-discarded fog samples write strictly positive alpha. Over
    // a transparent clear, source-over blending cannot cancel opacity.
    [[branch]] if (any(notEqual(textureGather(particles, vec2(origin+4)*invHalf,3),vec4(0)))) return true;
    vec4 coverage=vec4(0);
    [[unroll]] for(int y=0;y<=8;y+=2) {
        [[unroll]] for(int x=0;x<=8;x+=2) {
            if(x!=4 || y!=4)
                coverage+=textureGather(particles,vec2(origin+ivec2(x,y))*invHalf,3);
        }
    }
    return any(notEqual(coverage,vec4(0)));
}

// Every vertex probes the same immutable texels. Hitting a probe chooses
// the original triangle, never a partial mask. A missed probe only sends
// the draw to the exhaustive tile test, even for an isolated, dim speck.
bool rowHit(int x,int y) {
    vec4 a=vec4(texelFetch(particles,ivec2(x,y),0).a,
                texelFetch(particles,ivec2(x+320,y),0).a,
                texelFetch(particles,ivec2(x+640,y),0).a,
                texelFetch(particles,ivec2(x+960,y),0).a);
    return any(notEqual(a,vec4(0)));
}

void main() {
    gl_Position=vec4(0,0,0,1);
    [[branch]] if (rowHit(160,360) || rowHit(96,180) || rowHit(224,540)) {
        tile=ivec3(0,0,gl_VertexIndex==0 ? -1 : 0);
        return;
    }
    ivec2 cell=8*ivec2(gl_VertexIndex%160,gl_VertexIndex/160);
    tile=ivec3(cell,occupied(cell) ? 8 : 0);
}
