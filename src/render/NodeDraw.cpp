#include "NodeDraw.h"

#include "asset/Assets.h"

#include "kigl/GLState.h"

#include "mesh/Mesh.h"
#include "mesh/LodMesh.h"

#include "model/Node.h"

#include "engine/PrepareContext.h"

#include "registry/Registry.h"
#include "registry/NodeRegistry.h"

#include "render/FrameBuffer.h"
#include "render/RenderContext.h"
#include "debug/DebugContext.h"
#include "render/CollectionRender.h"
#include "render/Batch.h"

#include "render/PassDeferred.h"
#include "render/PassForward.h"
#include "render/PassDecal.h"
#include "render/PassParticle.h"
#include "render/PassEffect.h"
#include "render/PassFog.h"
#include "render/PassOit.h"
#include "render/PassSsao.h"
#include "render/PassBloom.h"
#include "render/PassSkybox.h"
#include "render/PassDebug.h"
#include "render/PassDebugPhysics.h"
#include "render/PassDebugVolume.h"
#include "render/PassDebugEnvironmentProbe.h"
#include "render/PassDebugNormal.h"
#include "render/PassDebugSocket.h"
#include "render/PassCopy.h"

#include "size.h"

namespace {
    const std::vector<pool::NodeHandle> EMPTY_NODE_LIST;

    const ki::program_id NULL_PROGRAM_ID = 0;
}

namespace render {
    NodeDraw::NodeDraw(const std::string& namePrefix)
        : m_namePrefix{ namePrefix },
        m_passDeferred{ std::make_unique<render::PassDeferred>() },
        m_passOit{ std::make_unique<render::PassOit>() },
        m_passSsao{ std::make_unique<render::PassSsao>() },
        m_passForward{ std::make_unique<render::PassForward>() },
        m_passDecal{ std::make_unique<render::PassDecal>() },
        m_passParticle{ std::make_unique<render::PassParticle>() },
        m_passEffect{ std::make_unique<render::PassEffect>() },
        m_passFog{ std::make_unique<render::PassFog>() },
        m_passBloom{ std::make_unique<render::PassBloom>() },
        m_passSkybox{ std::make_unique<render::PassSkybox>() },
        m_passDebug{ std::make_unique<render::PassDebug>() },
        m_passDebugPhysics{ std::make_unique<render::PassDebugPhysics>() },
        m_passDebugVolume{ std::make_unique<render::PassDebugVolume>() },
        m_passDebugEnvironmentProbe{ std::make_unique<render::PassDebugEnvironmentProbe>() },
        m_passDebugNormal{ std::make_unique<render::PassDebugNormal>() },
        m_passDebugSocket{ std::make_unique<render::PassDebugSocket>() },
        m_passCopy{ std::make_unique<render::PassCopy>() }
    {
        //m_pipeline.m_forward = false;
    }

    NodeDraw::~NodeDraw()
    {
    }

    void NodeDraw::prepareRT(
        const PrepareContext& ctx)
    {
        const auto& assets = ctx.getAssets();
        const auto& registry = ctx.getRegistry();

        if (m_pipeline.m_deferred) m_passDeferred->prepare(ctx);
        if (m_pipeline.m_oit) m_passOit->prepare(ctx);
        if (m_pipeline.m_ssao) m_passSsao->prepare(ctx);
        if (m_pipeline.m_forward) m_passForward->prepare(ctx);
        if (m_pipeline.m_decal) m_passDecal->prepare(ctx);
        if (m_pipeline.m_particle) m_passParticle->prepare(ctx);
        if (m_pipeline.m_effect) m_passEffect->prepare(ctx);
        if (m_pipeline.m_fog) m_passFog->prepare(ctx);
        if (m_pipeline.m_bloom) m_passBloom->prepare(ctx);
        if (m_pipeline.m_skybox) m_passSkybox->prepare(ctx);
        if (m_pipeline.m_debug) m_passDebug->prepare(ctx);
        if (m_pipeline.m_debugPhysics) m_passDebugPhysics->prepare(ctx);
        if (m_pipeline.m_debugVolume) m_passDebugVolume->prepare(ctx);
        if (m_pipeline.m_debugEnvironmentProbe) m_passDebugEnvironmentProbe->prepare(ctx);
        if (m_pipeline.m_debugNormal) m_passDebugNormal->prepare(ctx);
        if (m_pipeline.m_debugSocket) m_passDebugSocket->prepare(ctx);
        if (m_pipeline.m_copy) m_passCopy->prepare(ctx);

        m_timeElapsedQuery.create();

        m_glUseInvalidate = assets.glUseInvalidate;
    }

    void NodeDraw::updateView(
        const UpdateViewContext& ctx,
        float bufferScale)
    {
        if (m_pipeline.m_deferred) m_passDeferred->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_oit) m_passOit->updateView(ctx, m_passDeferred.get(), m_namePrefix, bufferScale);
        if (m_pipeline.m_ssao) m_passSsao->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_forward) m_passForward->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_decal) m_passDecal->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_particle) m_passParticle->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_effect) m_passEffect->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_fog) m_passFog->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_bloom) m_passBloom->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_skybox) m_passSkybox->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_debug) m_passDebug->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_debugPhysics) m_passDebugPhysics->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_debugVolume) m_passDebugVolume->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_debugEnvironmentProbe) m_passDebugEnvironmentProbe->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_debugNormal) m_passDebugNormal->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_debugSocket) m_passDebugSocket->updateView(ctx, m_namePrefix, bufferScale);
        if (m_pipeline.m_copy) m_passCopy->updateView(ctx, m_namePrefix, bufferScale);
    }

    void NodeDraw::drawNodes(
        const RenderContext& ctx,
        const DrawContext& drawContext,
        FrameBuffer* dstBuffer)
    {
        PassContext passContext;

        {
            auto& state = ctx.getGLState();
            const auto& dbg = ctx.getDebug();

            state.setStencil({});
        }

        {
            if (m_pipeline.m_deferred) m_passDeferred->initRender(ctx);
            if (m_pipeline.m_oit) m_passOit->initRender(ctx);
            if (m_pipeline.m_ssao) m_passSsao->initRender(ctx);
            if (m_pipeline.m_forward) m_passForward->initRender(ctx);
            if (m_pipeline.m_decal) m_passDecal->initRender(ctx);
            if (m_pipeline.m_particle) m_passParticle->initRender(ctx);
            if (m_pipeline.m_effect) m_passEffect->initRender(ctx);
            if (m_pipeline.m_fog) m_passFog->initRender(ctx);
            if (m_pipeline.m_bloom) m_passBloom->initRender(ctx);
            if (m_pipeline.m_skybox) m_passSkybox->initRender(ctx);
            if (m_pipeline.m_debug) m_passDebug->initRender(ctx);
            if (m_pipeline.m_debugPhysics) m_passDebugPhysics->initRender(ctx);
            if (m_pipeline.m_debugVolume) m_passDebugVolume->initRender(ctx);
            if (m_pipeline.m_debugEnvironmentProbe) m_passDebugEnvironmentProbe->initRender(ctx);
            if (m_pipeline.m_debugNormal) m_passDebugNormal->initRender(ctx);
            if (m_pipeline.m_debugSocket) m_passDebugSocket->initRender(ctx);
            if (m_pipeline.m_copy) m_passCopy->initRender(ctx);
        }

        // drawing

        // NOTE KI compute frustum visibility once for this camera; every pass
        // below reads the cached result instead of re-culling per pass. The base
        // drawableSelector is folded into VISIBLE_SELECTED here (once) so the per-pass
        // sweeps don't call it per drawable; nullptr when it's the trivial accept-all.
        ctx.m_batch->cullFrustum(
            ctx,
            drawContext.filtersDrawables ? &drawContext.drawableSelector : nullptr);

        // Deferred passes
        {
            passContext = m_passDeferred->start(ctx, drawContext);
            if (m_pipeline.m_preDepth)
                passContext = m_passDeferred->preDepth(ctx, drawContext, passContext);
            if (m_pipeline.m_deferred)
                passContext = m_passDeferred->render(ctx, drawContext, passContext);
            if (m_pipeline.m_decal)
                passContext = m_passDecal->render(ctx, drawContext, passContext);
            if (m_pipeline.m_ssao)
                passContext = m_passSsao->render(ctx, drawContext, passContext);
            if (m_pipeline.m_deferred)
                passContext = m_passDeferred->combine(ctx, drawContext, passContext);
        }

        // Forward passes
        {
            if (m_pipeline.m_forward)
                passContext = m_passForward->render(ctx, drawContext, passContext);

            // NOTE KI OIT before skybox, since skybox uses maask against OIT
            if (m_pipeline.m_oit)
                passContext = m_passOit->render(ctx, drawContext, passContext);
            //if (m_pipeline.m_decal)
            //    passContext = m_passDecal->render(ctx, drawContext, passContext);

            if (m_pipeline.m_skybox)
                passContext = m_passSkybox->render(ctx, drawContext, passContext);
            if (m_pipeline.m_particle)
                passContext = m_passParticle->render(ctx, drawContext, passContext);
            if (m_pipeline.m_effect)
                passContext = m_passEffect->render(ctx, drawContext, passContext);

            if (m_pipeline.m_debugPhysics)
                passContext = m_passDebugPhysics->render(ctx, drawContext, passContext);
            if (m_pipeline.m_debugVolume)
                passContext = m_passDebugVolume->render(ctx, drawContext, passContext);
            if (m_pipeline.m_debugEnvironmentProbe)
                passContext = m_passDebugEnvironmentProbe->render(ctx, drawContext, passContext);
            if (m_pipeline.m_debugNormal)
                passContext = m_passDebugNormal->render(ctx, drawContext, passContext);
            if (m_pipeline.m_debugSocket)
                passContext = m_passDebugSocket->render(ctx, drawContext, passContext);
        }

        // screeenspace
        {
            if (m_pipeline.m_fog)
                passContext = m_passFog->render(ctx, drawContext, passContext);
            if (m_pipeline.m_oit)
                passContext = m_passOit->blend(ctx, drawContext, passContext);
            if (m_pipeline.m_bloom)
                passContext = m_passBloom->render(ctx, drawContext, passContext);
        }

        // post steps
        {
            if (m_pipeline.m_debug)
                passContext = m_passDebug->render(ctx, drawContext, passContext);
            if (m_pipeline.m_copy)
                passContext = m_passCopy->copy(ctx, drawContext, passContext, dstBuffer);
        }

        passCleanup(ctx);
    }

    void NodeDraw::passCleanup(
        const RenderContext& ctx)
    {
        // pass 12 - cleanup
        if (!m_glUseInvalidate) return;

        if (m_pipeline.m_deferred) m_passDeferred->cleanup(ctx);
        //if (m_pipeline.m_forward) m_passForward->cleanup(ctx);
        //if (m_pipeline.m_decal) m_passDecal->cleanup(ctx);
        //if (m_pipeline.m_particle) m_passParticle->cleanup(ctx);
        //if (m_pipeline.m_effeect) m_passEffect->cleanup(ctx);
        //if (m_pipeline.m_fog) m_passFog->cleanup(ctx);
        if (m_pipeline.m_decal) m_passOit->cleanup(ctx);
        if (m_pipeline.m_decal) m_passSsao->cleanup(ctx);
        //if (m_pipeline.m_bloom) m_passBloom->cleanup(ctx);
        //if (m_pipeline.m_skybox) m_passSkybox->cleanup(ctx);
        //if (m_pipeline.m_debug) m_passDebug->cleanup(ctx);
        //if (m_pipeline.m_copy) m_passCopy->cleanup(ctx);
    }
}
