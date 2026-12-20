#version 460
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_demote_to_helper_invocation : require
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require

#ifdef CUTOUT_SKIN
#define TRANSFORM 4
#else
#define TRANSFORM 3
#endif
layout(set=0,binding=0) uniform sampler filters[];
layout(set=1,binding=0) uniform texture2D opacity;
layout(set=2,binding=TRANSFORM,std140) uniform Transform {
    layout(offset=16) vec2 scroll;
};
layout(push_constant,std430) uniform Push { uint16_t slot; };
layout(location=1) in vec2 uv;
void main() {
    if (texture(sampler2D(opacity,filters[slot]),uv+scroll).a < 0.8) demote;
}
