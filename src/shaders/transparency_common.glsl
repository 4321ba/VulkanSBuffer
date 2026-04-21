#ifndef TRANSPARENCY_COMMON_GLSL
#define TRANSPARENCY_COMMON_GLSL

struct PerFrameUniformBufferObject {
    mat4 v;
    vec4 ambientLight;
    uvec2 windowSize;
};

struct PerObjectUniformBufferObject {
    mat4 mv;
    mat4 mvp;
    mat4 normal;
    int materialIndex;
};

struct PointLight {
    vec4 pos, power;
};

// shader side data strucutre {TRANSPARENCY}
struct FragmentData {
    vec4 color;
    float depth;
    uint index;
    float pad1, pad2;
};

// SSBO {TRANSPARENCY}
layout(set = 0, binding = 2) buffer ABuffer {
    uvec4 next;
    FragmentData fragments[]; // fragments are stored here as they are rasterized. Size is determined by the bound buffer
};

#endif//TRANSPARENCY_COMMON_GLSL