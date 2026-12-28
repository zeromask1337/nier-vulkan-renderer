#version 460
#extension GL_EXT_control_flow_attributes : require
#extension GL_KHR_shader_subgroup_quad : require

// Sample shading disabled, one invocation per full-resolution pixel. Keep
// the same 2:1 premultiplied RGBA filter as half_particle.frag.
layout(set=0, binding=0) uniform sampler2D particles;
layout(set=0, binding=1) uniform sampler2D sceneDepth;
layout(location=0) out vec4 result;

const ivec2 extent = ivec2(2560, 1440);
const vec2 invExtent = 1.0 / vec2(extent);

float depthAt(ivec2 p) {
    return texelFetch(sceneDepth, p, 0).r;
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec2 pixel = vec2(p) + 0.5;
    vec4 filtered = textureLod(particles, pixel * invExtent, 0.0);

    // A transparent lane might supply a neighbor's depth. Cull only whole
    // quads until all exchanges have finished, including helper invocations.
    bool occupied = any(notEqual(filtered, vec4(0.0)));
    uint mask = occupied ? 1u : 0u;
    mask |= subgroupQuadSwapHorizontal(mask);
    mask |= subgroupQuadSwapVertical(mask);
    [[branch]] if (mask == 0u) discard;

    // Each aligned quad shares one odd/odd depth site (lane 3). The four
    // lanes load W, N, S, E respectively. A horizontal or vertical exchange
    // supplies the other side. The diagonal is private to each lane.
    ivec2 c = p | 1;
    ivec2 n = clamp(p + (p & 1) * 3 - 1, ivec2(1), extent - 1);
    bool readX = ((p.x ^ p.y) & 1) == 0;
    float guide = depthAt(p);
    float side = depthAt(readX ? ivec2(n.x,c.y) : ivec2(c.x,n.y));
    float diagonal = depthAt(n);
    float owner = subgroupQuadBroadcast(guide, 3);
    float across = subgroupQuadSwapHorizontal(side);
    float along = subgroupQuadSwapVertical(side);
    uint id = uint(p.x) | (uint(p.y) << 16);
    uint ownerId = subgroupQuadBroadcast(id, 3);
    if (!occupied) discard;

    vec4 z = vec4(owner, readX ? side : along, readX ? across : side, diagonal);
    // In a fragment quad the right and bottom lanes are adjacent to the
    // left and top lanes. A non-aligned quad cannot share the same owner.
    [[branch]] if (ownerId != (id | 0x00010001u)) {
        z.xyz = vec3(depthAt(c), depthAt(ivec2(n.x,c.y)), depthAt(ivec2(c.x,n.y)));
    }
    vec4 error = abs(z - guide);
    float tolerance = max(1e-6, abs(guide) * (1.0 / 64.0));
    bvec4 same = lessThanEqual(error, vec4(tolerance));
    [[branch]] if (all(same)) {
        result = filtered;
        return;
    }

    // Preserve edge interpolation, stable ties and thin foreground discard.
    vec2 site;
    if      (same.x && same.y) site = vec2(pixel.x, c.y);
    else if (same.x && same.z) site = vec2(c.x, pixel.y);
    else if (same.z && same.w) site = vec2(pixel.x, n.y);
    else if (same.y && same.w) site = vec2(n.x, pixel.y);
    else {
        vec4 cost = mix(vec4(1e30), error, lessThanEqual(z, vec4(guide + tolerance)));
        float best = min(min(cost.x, cost.y), min(cost.z, cost.w));
        if (best == 1e30) discard;
        ivec2 nearest = best == cost.x ? c : best == cost.y ? ivec2(n.x,c.y)
                       : best == cost.z ? ivec2(c.x,n.y) : n;
        site = vec2(nearest);
    }
    result = textureLod(particles, site * invExtent, 0.0);
}
