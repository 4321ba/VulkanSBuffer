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

// SSBO {TRANSPARENCY}
layout(set = 0, binding = 2) buffer ABuffer {
    vec4 extent;
    uint count[]; // fragments are stored here as they are rasterized. Size is determined by the bound buffer
};

struct PixelCD {
    vec4 color;
    float depth;
};

layout(set = 0, binding = 3) buffer SBuffer {
    PixelCD pixelcds[];
};

#endif//TRANSPARENCY_COMMON_GLSL
