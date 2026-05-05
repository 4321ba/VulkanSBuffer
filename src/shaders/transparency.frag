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
    /*
    uint a = 0;
    if (pixelIndex > 0)
        a = colors[pixelIndex-1];
    outColor = vec4((colors[pixelIndex]-a) / 10.0, 0,0,1);*/
    
    
    //outColor = (colors[count[pixelIndex-2]] + colors[count[pixelIndex-2]+1])/2;
    
    
    
    
    
    
    
    
    
    
    
#define SIZ 32
    vec4 outcs[SIZ];
    float depths[SIZ];
    for (int j = 0; j < SIZ; j++) {
        outcs[j] = vec4(0,0,0,0);
        depths[j]=0;
    }
    int i = 0;
    uint cnt = count[pixelIndex-2];
    while (cnt < count[pixelIndex-1] && i < SIZ) {
        outcs[i] = pixelcds[cnt].color;
        depths[i++] = pixelcds[cnt].depth;
        cnt++;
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
    
    
    
    
    
    
}
