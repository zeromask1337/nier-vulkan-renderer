#version 460
#extension GL_EXT_control_flow_attributes : require

// Native 2560x1440 only. Composite linear premultiplied RGBA with
// ONE, ONE_MINUS_SRC_ALPHA. Keep sample shading and alpha-to-coverage off.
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
    // All four bilinear weights are positive. Empty premultiplied footprints
    // need neither depth lookups nor an eight-sample read/modify/write.
    [[branch]] if (all(equal(filtered, vec4(0.0)))) discard;

    // Half texel i was shaded against full depth at trunc(2*(i+0.5)).
    // The owning site and its neighbor always carry 3/4 and 1/4 per axis.
    ivec2 c = p | 1;
    ivec2 n = clamp(c + (p & 1) * 4 - 2, ivec2(1), extent - 1);
    float guide = depthAt(p);
    vec4 z = vec4(depthAt(c), depthAt(ivec2(n.x,c.y)),
                  depthAt(ivec2(c.x,n.y)), depthAt(n));
    vec4 error = abs(z - guide);
    float tolerance = max(1e-6, abs(guide) * (1.0 / 64.0));
    bvec4 same = lessThanEqual(error, vec4(tolerance));
    [[branch]] if (all(same)) {
        result = filtered;
        return;
    }

    // Preserve interpolation along a matching edge. An odd site divided
    // by the full extent lands exactly on the corresponding half texel.
    vec2 site;
    if      (same.x && same.y) site = vec2(pixel.x, c.y);
    else if (same.x && same.z) site = vec2(c.x, pixel.y);
    else if (same.z && same.w) site = vec2(pixel.x, n.y);
    else if (same.y && same.w) site = vec2(n.x, pixel.y);
    else {
        // Prefer the closest compatible depth, breaking ties toward the
        // owning texel. A thin foreground object can miss all four sites.
        // In that case do not put a background sprite on top of it.
        vec4 cost = mix(vec4(1e30), error, lessThanEqual(z, vec4(guide + tolerance)));
        float best = min(min(cost.x, cost.y), min(cost.z, cost.w));
        if (best == 1e30) discard;
        ivec2 nearest = best == cost.x ? c : best == cost.y ? ivec2(n.x,c.y)
                       : best == cost.z ? ivec2(c.x,n.y) : n;
        site = vec2(nearest);
    }
    result = textureLod(particles, site * invExtent, 0.0);
}
