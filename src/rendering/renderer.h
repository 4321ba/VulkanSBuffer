#include "rendering/render_context.h"
#include "rendering/common_rendering.h"
#include "asset_managment/mesh_traits.h"
#include "constants.h"
#include "shader_manager.h"

struct RendererDependency;

class Renderer {
public:
    Renderer() : perFrameDscSetBuilder{ descriptorPoolBuilder }, perObjectDscSetBuilder{ descriptorPoolBuilder } {}
    void initialize();
    void destroy();
    void initializeSwapChainDependentComponents();
    void destroySwapChainDependentComponents();
    void render(const RenderContext& ctx);

private:
    struct CachedRenderingData {
        VulkanPipeline pipeline, pipelineCntr;
        std::array<VertexDataElem, (int)VertexDataElem::_SIZE> bindings, bindings2;

        CachedRenderingData() {
            bindings.fill(VertexDataElem::_SIZE);
            bindings2.fill(VertexDataElem::_SIZE);
        }

        void destroy()
        {
            if (pipeline) {
                pipeline.destroy();
            }
            if (pipelineCntr) {
                pipelineCntr.destroy();
            }
        }
    };

    struct PerFrameUniformData {
        glm::mat4 v;
        glm::vec4 ambientLight;
        glm::uvec2 windowSize;
    };

    struct alignas(16) PerObjectUniformData {
        glm::mat4 mv, mvp, mvInvT;
        int materialIndex;
    };

    struct alignas(16) PerPointLightUniformData {
        glm::vec4 position, power;
    };

    static const size_t MAX_POINTLIGHT_COUNT = 50;
    struct PointLightsUBO {
        glm::uvec4 lightCount_pad3;
        PerPointLightUniformData pointLights[MAX_POINTLIGHT_COUNT];
    };

    // One element of the linked list {TRANSPARENCY}
    struct alignas(16) FragmentData {
        glm::vec4 color; // color + opacity
        float depth; // for sorting
        uint32_t index; // next element
    };

    void createPipelineLayout();
    void createPipeline(const RendererDependency& dep, CachedRenderingData& comp);
    void createPipelineCounter(const RendererDependency& dep, CachedRenderingData& comp);
    void createResources();
    void createImages();
    void updateDescriptorSets();

private:
    vk::PipelineLayout pipelineLayout;
    VulkanImage depthImage;
    QueryInfo<2> query;
    std::array<VulkanBuffer, MAX_FRAMES_IN_FLIGHT> pointLightBuffers, perFrameBuffers, perObjectBuffers;
    PerObjectUniformData* aUniformData;
    vk::DeviceSize dynamicAlignment;
    DescriptorPoolBuilder descriptorPoolBuilder;
    DescriptorSetBuilder perFrameDscSetBuilder, perObjectDscSetBuilder;
    std::array<vk::DescriptorSet, MAX_FRAMES_IN_FLIGHT> perFrameDescriptorSets, perObjectDescriptorSets;
    RendererCache<CachedRenderingData> rendererCache;

    // {TRANSPARENCY}
    const size_t maxTransparentFragmentCount = 80000000; // Number of additional fragments that can be stored
    VulkanPipeline transparencyResolvePipeline, SBufferPPSPipeline, SBufferPPSPipeline2, SBufferPPSPipeline3;
    vk::PipelineLayout transparencyResolvePipelineLayout;
    VulkanBuffer aBuffer, sBuffer; // the linked list, aka A-Buffer
    

    // no dynamic rendering
    void createRenderPass();
    void createFramebuffers();
    void startRenderpass(const RenderContext& ctx);
    bool firstSwapChainCreate = true;
    vk::RenderPass renderPass;
    std::vector<vk::Framebuffer> framebuffer;
};
