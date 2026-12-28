#version 460

// Keep one occupancy test per tile, but rasterize ordinary triangles.
// Integer endpoints shared by adjacent tiles use the same transform.
layout(points) in;
layout(triangle_strip, max_vertices=4) out;
layout(location=0) flat in ivec3 tile[];

void main() {
    ivec3 t=tile[0];
    if(t.z==0) return;
    if(t.z<0) {
        gl_Position=vec4(-1,-1,0,1); EmitVertex();
        gl_Position=vec4( 3,-1,0,1); EmitVertex();
        gl_Position=vec4(-1, 3,0,1); EmitVertex();
        EndPrimitive();
        return;
    }
    for(int i=0;i<4;i++) {
        ivec2 edge=t.xy+t.z*ivec2(i&1,i>>1);
        gl_Position=vec4(vec2(edge)*vec2(2.0/1280.0,-2.0/720.0)+vec2(-1,1),0,1);
        EmitVertex();
    }
    EndPrimitive();
}
