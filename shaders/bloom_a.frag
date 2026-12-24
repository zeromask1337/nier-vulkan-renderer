#version 460
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_shader_16bit_storage : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 2, binding = 2, std140) uniform cb12_buf
{
    uvec2 _m0;
    vec2 _m1;
} cb12;

layout(set = 2, binding = 0, std140) uniform cb1_buf
{
    vec4 _m0;
    vec4 _m1;
    vec4 _m2;
    vec4 _m3;
    vec4 _m4;
    vec4 _m5;
    vec4 _m6;
    vec4 _m7;
} cb1;

layout(set = 2, binding = 1, std140) uniform cb2_buf
{
    vec4 _m0;
    vec4 _m1;
    vec4 _m2;
    vec4 _m3;
    vec4 _m4;
    vec4 _m5;
    vec4 _m6;
    vec4 _m7;
    vec4 _m8;
    vec4 _m9;
    vec4 _m10;
    vec4 _m11;
    vec4 _m12;
    vec4 _m13;
    vec4 _m14;
    vec4 _m15;
    vec4 _m16;
} cb2;

layout(push_constant, std430) uniform push_data_t
{
    uint16_t s0;
    uint16_t _m1;
} push_data;

layout(set = 1, binding = 0) uniform texture2D t0;
layout(set = 0, binding = 0) uniform sampler sampler_heap[];

layout(location = 1, component = 0) in vec2 TEXCOORD;
layout(location = 0, component = 0) out vec4 SV_Target;

#define tex sampler2D(t0, sampler_heap[uint(push_data.s0)])
void main(){
    vec2 invSize = 1.0/cb12._m1;
    if (all(lessThanEqual(abs(cb2._m1), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m2), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m15), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m16), vec4(2e-10)))) {
        if (all(lessThanEqual(abs(cb2._m3), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m4), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m5), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m12), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m13), vec4(2e-10))) &&
        all(lessThanEqual(abs(cb2._m14), vec4(2e-10)))) {
    vec4 r = texture(tex, TEXCOORD) * cb2._m0;
    r = fma(texture(tex, fma(cb1._m2.wz, invSize, TEXCOORD)), cb2._m6, r);
    r = fma(texture(tex, fma(cb1._m3.xy, invSize, TEXCOORD)), cb2._m7, r);
    r = fma(texture(tex, fma(cb1._m3.wz, invSize, TEXCOORD)), cb2._m8, r);
    r = fma(texture(tex, fma(cb1._m4.xy, invSize, TEXCOORD)), cb2._m9, r);
    r = fma(texture(tex, fma(cb1._m4.wz, invSize, TEXCOORD)), cb2._m10, r);
    r = fma(texture(tex, fma(cb1._m5.xy, invSize, TEXCOORD)), cb2._m11, r);
    SV_Target = r;
        } else {
    vec4 r = texture(tex, TEXCOORD) * cb2._m0;
    r = fma(texture(tex, fma(cb1._m1.xy, invSize, TEXCOORD)), cb2._m3, r);
    r = fma(texture(tex, fma(cb1._m1.wz, invSize, TEXCOORD)), cb2._m4, r);
    r = fma(texture(tex, fma(cb1._m2.xy, invSize, TEXCOORD)), cb2._m5, r);
    r = fma(texture(tex, fma(cb1._m2.wz, invSize, TEXCOORD)), cb2._m6, r);
    r = fma(texture(tex, fma(cb1._m3.xy, invSize, TEXCOORD)), cb2._m7, r);
    r = fma(texture(tex, fma(cb1._m3.wz, invSize, TEXCOORD)), cb2._m8, r);
    r = fma(texture(tex, fma(cb1._m4.xy, invSize, TEXCOORD)), cb2._m9, r);
    r = fma(texture(tex, fma(cb1._m4.wz, invSize, TEXCOORD)), cb2._m10, r);
    r = fma(texture(tex, fma(cb1._m5.xy, invSize, TEXCOORD)), cb2._m11, r);
    r = fma(texture(tex, fma(cb1._m5.wz, invSize, TEXCOORD)), cb2._m12, r);
    r = fma(texture(tex, fma(cb1._m6.xy, invSize, TEXCOORD)), cb2._m13, r);
    r = fma(texture(tex, fma(cb1._m6.wz, invSize, TEXCOORD)), cb2._m14, r);
    SV_Target = r;
        }
    } else {
    vec4 r = fma(texture(tex, TEXCOORD), cb2._m0, texture(tex, fma(cb1._m0.xy, invSize, TEXCOORD)) * cb2._m1);
    r = fma(texture(tex, fma(cb1._m0.wz, invSize, TEXCOORD)), cb2._m2, r);
    r = fma(texture(tex, fma(cb1._m1.xy, invSize, TEXCOORD)), cb2._m3, r);
    r = fma(texture(tex, fma(cb1._m1.wz, invSize, TEXCOORD)), cb2._m4, r);
    r = fma(texture(tex, fma(cb1._m2.xy, invSize, TEXCOORD)), cb2._m5, r);
    r = fma(texture(tex, fma(cb1._m2.wz, invSize, TEXCOORD)), cb2._m6, r);
    r = fma(texture(tex, fma(cb1._m3.xy, invSize, TEXCOORD)), cb2._m7, r);
    r = fma(texture(tex, fma(cb1._m3.wz, invSize, TEXCOORD)), cb2._m8, r);
    r = fma(texture(tex, fma(cb1._m4.xy, invSize, TEXCOORD)), cb2._m9, r);
    r = fma(texture(tex, fma(cb1._m4.wz, invSize, TEXCOORD)), cb2._m10, r);
    r = fma(texture(tex, fma(cb1._m5.xy, invSize, TEXCOORD)), cb2._m11, r);
    r = fma(texture(tex, fma(cb1._m5.wz, invSize, TEXCOORD)), cb2._m12, r);
    r = fma(texture(tex, fma(cb1._m6.xy, invSize, TEXCOORD)), cb2._m13, r);
    r = fma(texture(tex, fma(cb1._m6.wz, invSize, TEXCOORD)), cb2._m14, r);
    r = fma(texture(tex, fma(cb1._m7.xy, invSize, TEXCOORD)), cb2._m15, r);
    r = fma(texture(tex, fma(cb1._m7.wz, invSize, TEXCOORD)), cb2._m16, r);
    SV_Target = r;
    }
}
