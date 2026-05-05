#include "pch.h"
#include "rendering/renderer.h"
#include "shader_manager.h"
#include "rendering/common_rendering.h"
#include "window_manager.h"
#include "vulkan_layer.h"
#include "gui/gui_manager.h"
#include "scene/game_object.h"
#include "scene/lights.h"
#include "scene/game_scene.h"
#include "asset_managment/asset_manager.h"
#include "camera/perspective_camera.h"
#include "utility/utility.hpp"
#include "rendering/renderer_dependency_provider.h"

void Renderer::initialize()
{
    query.create();
    createPipelineLayout();
    createResources();
}

void Renderer::destroy()
{
    query.destroy();
    theVulkanLayer.device.destroy(pipelineLayout);
    theVulkanLayer.device.destroy(transparencyResolvePipelineLayout); // {TRANSPARENCY}
    transparencyResolvePipeline.destroy(); // {TRANSPARENCY}
    SBufferPPSPipeline.destroy();
    SBufferPPSPipeline2.destroy();
    SBufferPPSPipeline3.destroy();
    descriptorPoolBuilder.destroy();
    perFrameDscSetBuilder.destroyLayout();
    perObjectDscSetBuilder.destroyLayout();
    for (auto& it : perObjectBuffers) it.destroy();
    for (auto& it : perFrameBuffers) it.destroy();
    for (auto& it : pointLightBuffers) it.destroy();
    rendererCache.destroy();
    free(aUniformData);
    if (!theVulkanLayer.dynamicRenderingAvailable) {
        theVulkanLayer.device.destroy(renderPass);
    }
}

void Renderer::initializeSwapChainDependentComponents()
{
    createImages();
    updateDescriptorSets();
    if (!theVulkanLayer.dynamicRenderingAvailable) {
        if (firstSwapChainCreate) {
            createRenderPass();
            firstSwapChainCreate = false;
        }
        createFramebuffers();
    }
}

void Renderer::destroySwapChainDependentComponents()
{
    depthImage.destroy();
    aBuffer.destroy(); // {TRANSPARENCY}
    sBuffer.destroy();
    if (!theVulkanLayer.dynamicRenderingAvailable) {
        for (auto& it : framebuffer) {
            theVulkanLayer.device.destroy(it);
        }
    }
}

void Renderer::render(const RenderContext& ctx)
{
    auto& vl = theVulkanLayer;
    auto& wm = theWindowManager;

    // timestamp query
    query.query();
    theGUIManager.addStatistic("Renderer", std::make_tuple("Frame time: ", (query.results[1] - query.results[0]) * vl.timestampPeriod / 1e6, " ms"));
    
    auto vp = vk::Viewport{ 0, 0, (float)wm.swapChainExtent.width, (float)wm.swapChainExtent.height, 0.0, 1.0 };
    auto projectionMx = ctx.cam->P(vp.width / vp.height);

    // Update uniforms

    // per frame uniforms
    PerFrameUniformData fud = {}; // prepare uniform data on CPU
    fud.v = ctx.cam->V();
    fud.windowSize = wm.getResolution();
    fud.ambientLight = glm::vec4{ ctx.pGameScene->ambientLight.color, ctx.pGameScene->ambientLight.power };
    memcpy(perFrameBuffers[ctx.frameID].allocationInfo.pMappedData, &fud, sizeof(PerFrameUniformData)); // upload to GPU through mapped pointer
    perFrameBuffers[ctx.frameID].flush(); // ensure visibility

    // point lights
    {
        PointLightsUBO plUbo = {}; // this will be uploaded to the uniform buffer
        uint32_t idx = 0;
        for (auto& pl : ctx.pGameScene->pointLights) { // iterate over all pointlights and set values
            plUbo.pointLights[idx].position = glm::vec4{ pl.position, 1.0 };
            plUbo.pointLights[idx].power = glm::vec4{ pl.color, pl.power };
            idx++;
        }
        plUbo.lightCount_pad3.x = idx; // number of lights
        memcpy(pointLightBuffers[ctx.frameID].allocationInfo.pMappedData, &plUbo, sizeof(plUbo)); // copy
        pointLightBuffers[ctx.frameID].flush(); // ensure visibility
    }

    // per object uniforms
    {
        uint32_t idx = 0;
        char* uniformChar = (char*)aUniformData;
        for (auto& it : ctx.pGameScene->gameObjects) {
            for (int i = 0; i < it.mesh->meshHandlers.size(); ++i) {
                PerObjectUniformData ud = {};
                ud.mv = fud.v * it.transform.M() * it.mesh->getTransform(i);
                ud.mvp = projectionMx * ud.mv;
                ud.mvInvT = glm::transpose(glm::inverse(ud.mv));
                ud.materialIndex = it.mesh->getMaterialIndex(i);
                memcpy(&uniformChar[idx * dynamicAlignment], &ud, sizeof(PerObjectUniformData));
                idx++;
            }
        }

        if (idx != 0) {
            memcpy(perObjectBuffers[ctx.frameID].allocationInfo.pMappedData, uniformChar, dynamicAlignment * idx);
            perObjectBuffers[ctx.frameID].flush();
        }
    }

    
    /*
    perFrameDscSetBuilder.update(perFrameDescriptorSets)
        .writeBuffer(0, perFrameBuffers)
        .writeBuffer(1, pointLightBuffers)
        .writeBuffer(2, aBuffer);
    sBuffer.destroy();
    */
    
    
    
    size_t ssiz = (theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height) * (sizeof(glm::vec4)+sizeof(float)) * 20;
    /*
    sBuffer = theVulkanLayer.createBuffer(ssiz,
        vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst, vma::MemoryUsage::eAutoPreferDevice
    );
    perFrameDscSetBuilder.update(perFrameDescriptorSets)
        .writeBuffer(0, perFrameBuffers)
        .writeBuffer(1, pointLightBuffers)
        .writeBuffer(2, aBuffer)
        .writeBuffer(3, sBuffer);
    */
    
    
    query.beginFrame(ctx.cmd); // reset query
    query.write(ctx.cmd, vk::PipelineStageFlagBits::eTopOfPipe); // write timestamp

    // LABTODO: empty render pass
    vk::RenderingAttachmentInfo colorInfo = { // color attachment (render target)
        .imageView = wm.swapChainImageViews[ctx.imageID],
        .imageLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .clearValue = vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 1.0f }
    };

    vk::RenderingAttachmentInfo depthInfo = { // depth attachment
        .imageView = depthImage.view,
        .imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eDontCare,
        .clearValue = vk::ClearDepthStencilValue{ 1.0f, 0 }
    };

    vk::RenderingInfo renderingInfo = {
        .renderArea = {{0, 0}, wm.swapChainExtent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorInfo,
        .pDepthAttachment = &depthInfo
    };

    //LABTOD: clear a-buffer
    // help: ctx.cmd.fillBuffer(...);
    size_t siz = sizeof(glm::vec4) + (theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height) * sizeof(uint);
    ctx.cmd.fillBuffer(aBuffer.buffer, 0, siz, 0);

    vk::BufferMemoryBarrier2 bar = {
        .srcStageMask = vk::PipelineStageFlagBits2::eTransfer,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderWrite,
        .buffer = aBuffer.buffer,
        .size = siz
    };
    vk::DependencyInfo dep = {};
    dep.bufferMemoryBarrierCount = 1;
    dep.pBufferMemoryBarriers = &bar;
    ctx.cmd.pipelineBarrier2(dep);
    
        
    // start render pass
    if (vl.dynamicRenderingAvailable) {
        ctx.cmd.beginRendering(renderingInfo);
    } else {
        startRenderpass(ctx);
    }

    // main render pass
    ctx.cmd.bindDescriptorSets(
        vk::PipelineBindPoint::eGraphics, pipelineLayout,
        0, { perFrameDescriptorSets[ctx.frameID], theAssetManager.materialDescriptorSet }, nullptr
    );

    for (uint32_t idx = 0; auto& it : ctx.pGameScene->gameObjects) {
        for (int i = 0; i < it.mesh->meshHandlers.size(); ++i) {
            auto& cache = rendererCache.initializeElement(it.mesh->getDependencyIndex(i), [&](auto& cache) {
                createPipelineCounter(theRendererDependencyProvider[it.mesh->getDependencyIndex(i)], cache);
                createPipeline(theRendererDependencyProvider[it.mesh->getDependencyIndex(i)], cache);
            });

            ctx.cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, cache.pipelineCntr);
            ctx.cmd.setViewport(0, vp);
            ctx.cmd.setScissor(0, renderingInfo.renderArea);

            uint32_t dynamicOffset = idx++ * static_cast<uint32_t>(dynamicAlignment);
            ctx.cmd.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, pipelineLayout,
                2, perObjectDescriptorSets[ctx.frameID], dynamicOffset
            );

            auto vertexBuffers = it.mesh->getVertexBindingInfo(i);
            auto [bufs, offsets, count] = extractVertexBufferBindingInfo(vertexBuffers, cache.bindings2);
            ctx.cmd.bindVertexBuffers(0, count, bufs.data(), offsets.data());

            if (it.mesh->getIndexBindingInfo(i).buffer.valid()) {
                auto info = it.mesh->getIndexBindingInfo(i);
                ctx.cmd.bindIndexBuffer(info.buffer->buffer.buffer, info.offset, info.type);
                ctx.cmd.drawIndexed(it.mesh->getIndexCount(i), 1, 0, 0, 0);
            } else {
                ctx.cmd.draw(it.mesh->getIndexCount(i), 1, 0, 0);
            }
        }
    }

    if (vl.dynamicRenderingAvailable) {
        ctx.cmd.endRendering();
    } else {
        ctx.cmd.endRenderPass();
    }

    //LABTOD: resolve the a-buffer
    
    vk::BufferMemoryBarrier2 bar2 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
        .buffer = aBuffer.buffer,
        .size = siz
    };
    vk::DependencyInfo dep2 = {};
    dep2.bufferMemoryBarrierCount = 1;
    dep2.pBufferMemoryBarriers = &bar2;
    ctx.cmd.pipelineBarrier2(dep2);
    
    
    
    
    
    
    
    
    
    ctx.cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pipelineLayout, 0, 1, &perFrameDescriptorSets[ctx.frameID], 0, nullptr);

    const unsigned int Nwg = 1024; // Workgroup Size
    ctx.cmd.bindPipeline(vk::PipelineBindPoint::eCompute, SBufferPPSPipeline);
    ctx.cmd.dispatch(theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height / Nwg, 1, 1);
    
    
    vk::BufferMemoryBarrier2 bar18 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
        .buffer = aBuffer.buffer,
        .size = siz
    };
    vk::DependencyInfo dep18 = {};
    dep18.bufferMemoryBarrierCount = 1;
    dep18.pBufferMemoryBarriers = &bar18;
    ctx.cmd.pipelineBarrier2(dep18);
    
    ctx.cmd.bindPipeline(vk::PipelineBindPoint::eCompute, SBufferPPSPipeline2);
    ctx.cmd.dispatch(theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height / Nwg / Nwg + 1, 1, 1);
    //ctx.cmd.dispatch(1, 1, 1);
    
    vk::BufferMemoryBarrier2 bar19 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
        .buffer = aBuffer.buffer,
        .size = siz
    };
    vk::DependencyInfo dep19 = {};
    dep19.bufferMemoryBarrierCount = 1;
    dep19.pBufferMemoryBarriers = &bar19;
    ctx.cmd.pipelineBarrier2(dep19);
    
    
    ctx.cmd.bindPipeline(vk::PipelineBindPoint::eCompute, SBufferPPSPipeline3);
    ctx.cmd.dispatch(theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height / Nwg, 1, 1);
    
    
    
    vk::BufferMemoryBarrier2 bar8 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead,
        .buffer = aBuffer.buffer,
        .size = siz
    };
    vk::DependencyInfo dep8 = {};
    dep8.bufferMemoryBarrierCount = 1;
    dep8.pBufferMemoryBarriers = &bar8;
    ctx.cmd.pipelineBarrier2(dep8);
    
    
    
    
    
    
    
    // TODO innen
    // ehhez barrier ??? h a cpu kód akkor fusson itt le, amikor az előző kód már a gpu-n is lefutott !?
    //void* bm = aBuffer.map();
    //printf("%d\n", ((uint*)bm)[10]);
    //aBuffer.unmap();
    
    vk::BufferMemoryBarrier2 bar48 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageRead,
        .dstStageMask = vk::PipelineStageFlagBits2::eTransfer,
        .dstAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .buffer = sBuffer.buffer,
        .size = ssiz
    };
    vk::DependencyInfo dep48 = {};
    dep48.bufferMemoryBarrierCount = 1;
    dep48.pBufferMemoryBarriers = &bar48;
    ctx.cmd.pipelineBarrier2(dep48);
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    ctx.cmd.fillBuffer(sBuffer.buffer, 0, ssiz, 0);

    vk::BufferMemoryBarrier2 bar49 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eTransfer,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .buffer = sBuffer.buffer,
        .size = ssiz
    };
    vk::DependencyInfo dep49 = {};
    dep49.bufferMemoryBarrierCount = 1;
    dep49.pBufferMemoryBarriers = &bar49;
    ctx.cmd.pipelineBarrier2(dep49);
    
        
    // start render pass
    if (vl.dynamicRenderingAvailable) {
        ctx.cmd.beginRendering(renderingInfo);
    } else {
        startRenderpass(ctx);
    }

    // main render pass
    ctx.cmd.bindDescriptorSets(
        vk::PipelineBindPoint::eGraphics, pipelineLayout,
        0, { perFrameDescriptorSets[ctx.frameID], theAssetManager.materialDescriptorSet }, nullptr
    );

    for (uint32_t idx = 0; auto& it : ctx.pGameScene->gameObjects) {
        for (int i = 0; i < it.mesh->meshHandlers.size(); ++i) {
            auto& cache = rendererCache.initializeElement(it.mesh->getDependencyIndex(i), [&](auto& cache) {
                createPipeline(theRendererDependencyProvider[it.mesh->getDependencyIndex(i)], cache);
            });

            ctx.cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, cache.pipeline);
            ctx.cmd.setViewport(0, vp);
            ctx.cmd.setScissor(0, renderingInfo.renderArea);

            uint32_t dynamicOffset = idx++ * static_cast<uint32_t>(dynamicAlignment);
            ctx.cmd.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, pipelineLayout,
                2, perObjectDescriptorSets[ctx.frameID], dynamicOffset
            );

            auto vertexBuffers = it.mesh->getVertexBindingInfo(i);
            auto [bufs, offsets, count] = extractVertexBufferBindingInfo(vertexBuffers, cache.bindings);
            ctx.cmd.bindVertexBuffers(0, count, bufs.data(), offsets.data());

            if (it.mesh->getIndexBindingInfo(i).buffer.valid()) {
                auto info = it.mesh->getIndexBindingInfo(i);
                ctx.cmd.bindIndexBuffer(info.buffer->buffer.buffer, info.offset, info.type);
                ctx.cmd.drawIndexed(it.mesh->getIndexCount(i), 1, 0, 0, 0);
            } else {
                ctx.cmd.draw(it.mesh->getIndexCount(i), 1, 0, 0);
            }
        }
    }

    if (vl.dynamicRenderingAvailable) {
        ctx.cmd.endRendering();
    } else {
        ctx.cmd.endRenderPass();
    }
    
    
    
    vk::BufferMemoryBarrier2 bar50 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead,
        .buffer = sBuffer.buffer,
        .size = ssiz
    };
    vk::DependencyInfo dep50 = {};
    dep50.bufferMemoryBarrierCount = 1;
    dep50.pBufferMemoryBarriers = &bar50;
    ctx.cmd.pipelineBarrier2(dep50);
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    
    vk::RenderingAttachmentInfo colorInfo2 = { // color attachment (render target)
        .imageView = wm.swapChainImageViews[ctx.imageID],
        .imageLayout = vk::ImageLayout::eColorAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .clearValue = vk::ClearColorValue{ 0.0f, 0.0f, 0.0f, 1.0f }
    };
    
    vk::RenderingInfo renderingInfo2 = {
        .renderArea = {{0, 0}, wm.swapChainExtent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &colorInfo2
    };
    
    if (vl.dynamicRenderingAvailable) {
        ctx.cmd.beginRendering(renderingInfo2);
    } else {
        assert(false);
    }
    ctx.cmd.bindPipeline(vk::PipelineBindPoint::eGraphics, transparencyResolvePipeline);
    ctx.cmd.setViewport(0, vp);
    ctx.cmd.setScissor(0, renderingInfo2.renderArea);
    ctx.cmd.draw(3,1,0,0);
    if (vl.dynamicRenderingAvailable) {
        ctx.cmd.endRendering();
    } else {
        ctx.cmd.endRenderPass();
    }
    
    
    vk::BufferMemoryBarrier2 bar3 = {
        .srcStageMask = vk::PipelineStageFlagBits2::eFragmentShader,
        .srcAccessMask = vk::AccessFlagBits2::eShaderRead,
        .dstStageMask = vk::PipelineStageFlagBits2::eTransfer,
        .dstAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .buffer = aBuffer.buffer,
        .size = siz
    };
    vk::DependencyInfo dep3 = {};
    dep3.bufferMemoryBarrierCount = 1;
    dep3.pBufferMemoryBarriers = &bar3;
    ctx.cmd.pipelineBarrier2(dep3);

    
    
    
    
    
    
    
    
    
    query.write(ctx.cmd, vk::PipelineStageFlagBits::eBottomOfPipe);

    query.endFrame();
}

void Renderer::createPipelineLayout()
{
    descriptorPoolBuilder.initialize();

    perFrameDscSetBuilder
        .setMaximumSetCount(MAX_FRAMES_IN_FLIGHT)
        .addBinding(0, vk::DescriptorType::eUniformBuffer, // perFrameUniformData
            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment)
        .addBinding(1, vk::DescriptorType::eUniformBuffer, // pointLightUniformData
            vk::ShaderStageFlagBits::eFragment)
        .addBinding(2, vk::DescriptorType::eStorageBuffer, // aBuffer {TRANSPARENCY}
            vk::ShaderStageFlagBits::eFragment | vk::ShaderStageFlagBits::eCompute)
        .addBinding(3, vk::DescriptorType::eStorageBuffer, // sBuffer {TRANSPARENCY}
            vk::ShaderStageFlagBits::eFragment | vk::ShaderStageFlagBits::eCompute)
        .createLayout();

    perObjectDscSetBuilder.setMaximumSetCount(MAX_FRAMES_IN_FLIGHT)
        .addBinding(0, vk::DescriptorType::eUniformBufferDynamic, // per object uniform
            vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment)
        .createLayout();

    descriptorPoolBuilder.create();
    perFrameDescriptorSets = perFrameDscSetBuilder.allocateSets<MAX_FRAMES_IN_FLIGHT>();
    perObjectDescriptorSets = perObjectDscSetBuilder.allocateSets<MAX_FRAMES_IN_FLIGHT>();

    pipelineLayout = theVulkanLayer.name(theVulkanLayer.createPipelineLayout(
        { perFrameDscSetBuilder.layout(), theAssetManager.materialSetLayout, perObjectDscSetBuilder.layout() }
    ), "Renderer_PipelineLayout");

    // {TRANSPARENCY}
    transparencyResolvePipelineLayout = theVulkanLayer.name(theVulkanLayer.createPipelineLayout(
        { perFrameDscSetBuilder.layout() }
    ), "Renderer_TransparencyResolvePipelineLayout");
}

void Renderer::updateDescriptorSets()
{
    perObjectDscSetBuilder.update(perObjectDescriptorSets)
        .writeBuffer(0, perObjectBuffers, 0, sizeof(PerObjectUniformData));

    perFrameDscSetBuilder.update(perFrameDescriptorSets)
        .writeBuffer(0, perFrameBuffers)
        .writeBuffer(1, pointLightBuffers)
        .writeBuffer(2, aBuffer) // {TRANSPARENCY}
        .writeBuffer(3, sBuffer);
}

void Renderer::createPipelineCounter(const RendererDependency& dep, CachedRenderingData& cache)
{
    std::array<std::string, 2> shaders;
    bool useTextures = dep.layout.infos.contains(VertexDataElem::TextureCoordinate) && theVulkanLayer.descriptorIndexingAvailable;

    //LABTOD: different shader
    if (useTextures) {
        shaders[0] = "forward.vert";
        shaders[1] = "geometryCounter.frag";
    } else {
        shaders[0] = "forward_simple.vert";
        shaders[1] = "geometry_simpleCounter.frag";
    }

    theShaderManager.addAndExecuteShaderDependency(cache.pipelineCntr, { shaders[0], shaders[1] },
        [this, &cache, dep = dep, useTextures = useTextures]
            (auto shaders) {
        auto& vl = theVulkanLayer;
        auto& wm = theWindowManager;

        int binding = 0;
        VertexInputBindingBuilder vertexInputBuilder;
        vertexInputBuilder.
            addVertexAttribute(0, vk::Format::eR32G32B32Sfloat, dep.layout.infos.find(VertexDataElem::Position)->second.stride).
            addVertexAttribute(1, vk::Format::eR32G32B32Sfloat, dep.layout.infos.find(VertexDataElem::Normal)->second.stride);
        cache.bindings2[binding++] = VertexDataElem::Position;
        cache.bindings2[binding++] = VertexDataElem::Normal;

        if (useTextures) {
            vertexInputBuilder.
                addVertexAttribute(2, vk::Format::eR32G32Sfloat, dep.layout.infos.find(VertexDataElem::TextureCoordinate)->second.stride);
            cache.bindings2[binding++] = VertexDataElem::TextureCoordinate;
        }

        auto vertexInputDesc = vertexInputBuilder.build();

        vk::PipelineRasterizationStateCreateInfo rasterizer = {
            .depthClampEnable = VK_FALSE,
            .rasterizerDiscardEnable = VK_FALSE,
            .polygonMode = vk::PolygonMode::eFill,
            .cullMode = vk::CullModeFlagBits::eBack,
            .frontFace = vk::FrontFace::eCounterClockwise,
            .depthBiasEnable = VK_FALSE,
            .lineWidth = 1.0f
        };

        vk::PipelineMultisampleStateCreateInfo multisampling = {
            .rasterizationSamples = vk::SampleCountFlagBits::e1,
            .sampleShadingEnable = VK_FALSE
        };

        vk::PipelineDepthStencilStateCreateInfo depthStencil = {
            .depthTestEnable = VK_TRUE,
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = vk::CompareOp::eLess,
            .depthBoundsTestEnable = VK_FALSE,
            .stencilTestEnable = VK_FALSE
        };

        // LABTODO: empty render pass
        vk::PipelineRenderingCreateInfo renderingInfo = {
            .colorAttachmentCount = 1,
            .pColorAttachmentFormats = &wm.swapChainImageFormat,
            .depthAttachmentFormat = vl.findDepthFormat()
        };

        vk::GraphicsPipelineCreateInfo pipelineInfo = {
            .pNext = &renderingInfo,
            .stageCount = 2,
            .pStages = shaders,
            .pVertexInputState = &vertexInputDesc,
            .pInputAssemblyState = &thePipelineBuildHelpers.triangleListInputAssembly,
            .pViewportState = &thePipelineBuildHelpers.dynamicViewportScissorState,
            .pRasterizationState = &rasterizer,
            .pMultisampleState = &multisampling,
            .pDepthStencilState = &depthStencil,
            .pColorBlendState = thePipelineBuildHelpers.getDisabledColorBlendingState<1>(),
            .pDynamicState = thePipelineBuildHelpers.getDynamicState<vk::DynamicState::eViewport, vk::DynamicState::eScissor>(),
            .layout = pipelineLayout,
            .renderPass = vl.dynamicRenderingAvailable ? nullptr : renderPass,
            .subpass = 0
        };

        return theVulkanLayer.name(theVulkanLayer.createGraphicsPipeline(pipelineInfo), "Renderer_PipelineCOunter");
    });
}


void Renderer::createPipeline(const RendererDependency& dep, CachedRenderingData& cache)
{
    std::array<std::string, 2> shaders;
    bool useTextures = dep.layout.infos.contains(VertexDataElem::TextureCoordinate) && theVulkanLayer.descriptorIndexingAvailable;

    //LABTOD: different shader
    if (useTextures) {
        shaders[0] = "forward.vert";
        shaders[1] = "geometry.frag";
    } else {
        shaders[0] = "forward_simple.vert";
        shaders[1] = "geometry_simple.frag";
    }

    theShaderManager.addAndExecuteShaderDependency(cache.pipeline, { shaders[0], shaders[1] },
        [this, &cache, dep = dep, useTextures = useTextures]
            (auto shaders) {
        auto& vl = theVulkanLayer;
        auto& wm = theWindowManager;

        int binding = 0;
        VertexInputBindingBuilder vertexInputBuilder;
        vertexInputBuilder.
            addVertexAttribute(0, vk::Format::eR32G32B32Sfloat, dep.layout.infos.find(VertexDataElem::Position)->second.stride).
            addVertexAttribute(1, vk::Format::eR32G32B32Sfloat, dep.layout.infos.find(VertexDataElem::Normal)->second.stride);
        cache.bindings[binding++] = VertexDataElem::Position;
        cache.bindings[binding++] = VertexDataElem::Normal;

        if (useTextures) {
            vertexInputBuilder.
                addVertexAttribute(2, vk::Format::eR32G32Sfloat, dep.layout.infos.find(VertexDataElem::TextureCoordinate)->second.stride);
            cache.bindings[binding++] = VertexDataElem::TextureCoordinate;
        }

        auto vertexInputDesc = vertexInputBuilder.build();

        vk::PipelineRasterizationStateCreateInfo rasterizer = {
            .depthClampEnable = VK_FALSE,
            .rasterizerDiscardEnable = VK_FALSE,
            .polygonMode = vk::PolygonMode::eFill,
            .cullMode = vk::CullModeFlagBits::eBack,
            .frontFace = vk::FrontFace::eCounterClockwise,
            .depthBiasEnable = VK_FALSE,
            .lineWidth = 1.0f
        };

        vk::PipelineMultisampleStateCreateInfo multisampling = {
            .rasterizationSamples = vk::SampleCountFlagBits::e1,
            .sampleShadingEnable = VK_FALSE
        };

        vk::PipelineDepthStencilStateCreateInfo depthStencil = {
            .depthTestEnable = VK_TRUE,
            .depthWriteEnable = VK_TRUE,
            .depthCompareOp = vk::CompareOp::eLess,
            .depthBoundsTestEnable = VK_FALSE,
            .stencilTestEnable = VK_FALSE
        };

        // LABTODO: empty render pass
        vk::PipelineRenderingCreateInfo renderingInfo = {
            .colorAttachmentCount = 1,
            .pColorAttachmentFormats = &wm.swapChainImageFormat,
            .depthAttachmentFormat = vl.findDepthFormat()
        };

        vk::GraphicsPipelineCreateInfo pipelineInfo = {
            .pNext = &renderingInfo,
            .stageCount = 2,
            .pStages = shaders,
            .pVertexInputState = &vertexInputDesc,
            .pInputAssemblyState = &thePipelineBuildHelpers.triangleListInputAssembly,
            .pViewportState = &thePipelineBuildHelpers.dynamicViewportScissorState,
            .pRasterizationState = &rasterizer,
            .pMultisampleState = &multisampling,
            .pDepthStencilState = &depthStencil,
            .pColorBlendState = thePipelineBuildHelpers.getDisabledColorBlendingState<1>(),
            .pDynamicState = thePipelineBuildHelpers.getDynamicState<vk::DynamicState::eViewport, vk::DynamicState::eScissor>(),
            .layout = pipelineLayout,
            .renderPass = vl.dynamicRenderingAvailable ? nullptr : renderPass,
            .subpass = 0
        };

        return theVulkanLayer.name(theVulkanLayer.createGraphicsPipeline(pipelineInfo), "Renderer_Pipeline");
    });
}

void Renderer::createImages()
{
    depthImage = theVulkanLayer.name(theVulkanLayer.createImage(
        theWindowManager.swapChainExtent.width, theWindowManager.swapChainExtent.height, 1,
        vk::SampleCountFlagBits::e1,
        theVulkanLayer.findDepthFormat(), vk::ImageLayout::eDepthStencilAttachmentOptimal,
        vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil,
        vk::ImageUsageFlagBits::eDepthStencilAttachment
    ), "Renderer_DepthImage");

    // create the a-buffer data structure {TRANSPARENCY}
    aBuffer = theVulkanLayer.createBuffer(
    sizeof(glm::vec4) + (theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height) * sizeof(uint),
        vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst, vma::MemoryUsage::eAutoPreferDevice//, vma::AllocationCreateFlagBits::eHostAccessRandomBit // TODO kell ez az AllocationCreateFlagBits?
    );
    
    size_t ssiz = (theWindowManager.swapChainExtent.width * theWindowManager.swapChainExtent.height) * (sizeof(glm::vec4)+sizeof(float)) * 20;//TODO dummy méret
    sBuffer = theVulkanLayer.createBuffer(ssiz,
        vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst, vma::MemoryUsage::eAutoPreferDevice
    );
}

void Renderer::createResources()
{
    // Calculate required alignment based on minimum device offset alignment
    vk::DeviceSize minUbAlignment = theVulkanLayer.physicalDeviceProperties.limits.minUniformBufferOffsetAlignment;
    dynamicAlignment = getAlignedSize(sizeof(PerObjectUniformData), minUbAlignment);
    size_t perObjectUbosBufferSize = MAX_OBJECT_NUM * dynamicAlignment;
    aUniformData = (PerObjectUniformData*)malloc(perObjectUbosBufferSize);

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        perFrameBuffers[i] = theVulkanLayer.createBuffer(sizeof(PerFrameUniformData), vk::BufferUsageFlagBits::eUniformBuffer,
            vma::AllocationCreateFlagBits::eHostAccessSequentialWriteBit | vma::AllocationCreateFlagBits::eCreateMappedBit);
        perObjectBuffers[i] = theVulkanLayer.createBuffer(perObjectUbosBufferSize, vk::BufferUsageFlagBits::eUniformBuffer,
            vma::AllocationCreateFlagBits::eHostAccessSequentialWriteBit | vma::AllocationCreateFlagBits::eCreateMappedBit);
        pointLightBuffers[i] = theVulkanLayer.createBuffer(sizeof(PointLightsUBO), vk::BufferUsageFlagBits::eUniformBuffer,
            vma::AllocationCreateFlagBits::eHostAccessSequentialWriteBit | vma::AllocationCreateFlagBits::eCreateMappedBit);
    }

    // create the resolve fullscreen pipeline {TRANSPARENCY}
    theShaderManager.addAndExecuteShaderDependency(transparencyResolvePipeline, { "transparency.frag" }, [this](auto shaders) {
        vk::PipelineRenderingCreateInfo renderingInfo = {};
        renderingInfo.colorAttachmentCount = 1;
        renderingInfo.pColorAttachmentFormats = &theWindowManager.swapChainImageFormat;
        return theVulkanLayer.name(thePipelineBuildHelpers.createFullscreenPipeline(transparencyResolvePipelineLayout, renderingInfo, shaders[0]), "Renderer_TransparencyResolvePipeline");
    });
    
    theShaderManager.addAndExecuteComputeShaderDependency(SBufferPPSPipeline, "sbufferpps.comp", pipelineLayout, "SBufferPPSPipeline");
    theShaderManager.addAndExecuteComputeShaderDependency(SBufferPPSPipeline2, "sbufferpps2.comp", pipelineLayout, "SBufferPPSPipeline2");
    theShaderManager.addAndExecuteComputeShaderDependency(SBufferPPSPipeline3, "sbufferpps3.comp", pipelineLayout, "SBufferPPSPipeline3");
}
