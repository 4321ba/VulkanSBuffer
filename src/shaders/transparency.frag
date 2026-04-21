#version 450

#include "transparency_common.glsl"
#include "utility.glsl"
#include "shading.glsl"

layout(set = 0, binding = 0) uniform PerFrameUBO {
    PerFrameUniformBufferObject perFrame;
};

const int MAX_POINTLIGHT_COUNT = 50;
layout(set = 0, binding = 1) uniform PointLightsUBO {
    ivec4 lightCount_pad3;
    PointLight pointLights[MAX_POINTLIGHT_COUNT];
} plubo;

layout(location = 0) out vec4 outColor;

void main() {
#define SIZ 32
    uint pixelIndex = uint(gl_FragCoord.y) * perFrame.windowSize.x + uint(gl_FragCoord.x);
    vec4 outcs[SIZ];
    float depths[SIZ];
    for (int j = 0; j < SIZ; j++) {
        outcs[j] = vec4(0,0,0,0);
        depths[j]=0;
    }
    int i = 0;
    while (pixelIndex != 0 && i < SIZ) {
        outcs[i] = fragments[pixelIndex].color;
        depths[i++] = fragments[pixelIndex].depth;
        pixelIndex = fragments[pixelIndex].index;
    }
    for (int j = 0; j < SIZ; j++) {
        for (int k = 0; k < SIZ-1; k++) {
            if (depths[k] < depths[k+1]) {
                float tmp = depths[k];
                depths[k] = depths[k+1];
                depths[k+1] = tmp;
                vec4 tmp2 = outcs[k];
                outcs[k] = outcs[k+1];
                outcs[k+1] = tmp2;
            }
        }
    }
    vec3 outc = vec3(0,0,0);
    for (int j = 0; j < SIZ; j++) {
        vec4 thisc = outcs[j];
        outc = outc * (1-thisc.a) + thisc.rgb * thisc.a;
    }
    outColor = vec4(outc, 1);
    /*
    vec3 outc = vec3(0,0,0);
    while (pixelIndex != 0) {
        vec4 thisc = fragments[pixelIndex].color;
        outc = outc * (1-thisc.a) + thisc.rgb * thisc.a;
        pixelIndex = fragments[pixelIndex].index;
    }
    outColor = vec4(outc, 1); // LABTODO: read, sort, aggregate
    */
}
