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
    uint pixelIndex = uint(gl_FragCoord.y) * perFrame.windowSize.x + uint(gl_FragCoord.x);
    uint a = 0;
    if (pixelIndex > 0)
        a = count[pixelIndex-1];
    outColor = vec4((count[pixelIndex]-a) / 10.0, 0,0,1);
}
