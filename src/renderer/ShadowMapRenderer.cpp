#include "ShadowMapRenderer.h"

#include "asset/Assets.h"

#include "shader/Program.h"
#include "shader/ProgramUniforms.h"
#include "shader/Shader.h"
#include "shader/Uniform.h"
#include "shader/ProgramRegistry.h"
#include "shader/ShadowUBO.h"

#include "kigl/GLState.h"

#include "model/Viewport.h"

#include "engine/PrepareContext.h"

#include "render/FrameBuffer.h"
#include "render/RenderContext.h"
#include "debug/DebugContext.h"
#include "render/NodeCollection.h"

#include "registry/Registry.h"

#include "renderer/ShadowCascade.h"

namespace {
    inline const std::string SHADER_DEBUG_DEPTH{ "debug_depth" };
}

ShadowMapRenderer::~ShadowMapRenderer()
{
    for (auto& cascade : m_cascades) {
        delete cascade;
    }
}

void ShadowMapRenderer::prepareRT(
    const PrepareContext& ctx)
{
    if (m_prepared) return;
    m_prepared = true;

    Renderer::prepareRT(ctx);

    const auto& assets = ctx.getAssets();
    const auto& registry = ctx.getRegistry();

    m_renderFrameStart = assets.shadowRenderFrameStart;
    m_renderFrameStep = assets.shadowRenderFrameStep;

    m_planes = assets.shadowPlanes;
    m_mapSizes = assets.shadowMapSizes;

    int maxCount = std::min(static_cast<int>(m_planes.size()) - 1, MAX_SHADOW_MAP_COUNT_ABS);
    for (int index = 0; index < maxCount; index++) {
        auto* cascade = new ShadowCascade(
            index,
            m_planes[index],
            m_planes[index + 1],
            m_mapSizes[index]);
        m_cascades.push_back(cascade);
    }

    for (auto& cascade : m_cascades) {
        cascade->prepareRT(ctx);
    }

    m_activeCascade = 0;

    {
        m_debugViewport = util::Ref<model::Viewport>::create(
            "ShadowMap",
            //glm::vec3(-1 + 0.01, 1 - 0.01, 0),
            glm::vec3(0.5, -0.5, 0),
            glm::vec3(0, 0, 0),
            glm::vec2(0.5f, 0.5f),
            false,
            0,
            ProgramRegistry::get().getProgram(SHADER_DEBUG_DEPTH));

        m_debugViewport->setBindBefore([this, &assets](model::Viewport& vp) {
            auto& active = m_cascades[m_activeCascade];
            vp.setTexture(active->getTextureID(), active->getTextureSize());
            });

        m_debugViewport->setBindAfter([this, &assets](model::Viewport& vp) {
            auto& active = m_cascades[m_activeCascade];
            auto* uniforms = vp.getProgram()->m_uniforms.get();
            uniforms->u_shadowNearPlane.set(active->getNearPlane());
            uniforms->u_shadowFarPlane.set(active->getFarPlane());
            });

        m_debugViewport->setEffectEnabled(false);
        m_debugViewport->prepareRT();
    }
}

void ShadowMapRenderer::bind(
    const render::RenderContext& ctx,
    ShadowUBO& shadowUbo)
{
    const auto& dbg = ctx.getDebug();

    // NOTE KI no shadows if no light
    if (!dbg.m_lightEnabled) return;

    auto* node = ctx.m_collection->getDirLightNode().toNode();
    if (!node) return;

    for (auto& cascade : m_cascades) {
        cascade->bind(ctx, shadowUbo);
    }

    const auto size = m_planes.size() - 1;

    {
        auto& ubo = shadowUbo;
        ubo.u_shadowCount = static_cast<int>(size);

        // NOTE KI plane defines range for cascade, u_shadowCascade_n tracks
        // *END* of cascade range (thus plane[0] is ignored here)
        ubo.u_shadowCascade_0 = size >= 1 ? m_planes[1] : 0;
        ubo.u_shadowCascade_1 = size >= 2 ? m_planes[2] : 0;
        ubo.u_shadowCascade_2 = size >= 3 ? m_planes[3] : 0;
        ubo.u_shadowCascade_3 = size >= 4 ? m_planes[4] : 0;
    }
}

void ShadowMapRenderer::bindTexture(kigl::GLState& state)
{
    // NOTE KI don't skip; avoid opengl errors while scene is loading
    // or if no light setup
    //if (!m_rendered) return;

    for (auto& cascade : m_cascades) {
        cascade->bindTexture(state);
    }

    // NOTE KI shaders not compiled with the dynamic cascade count (tex.fs,
    // oit_pass.fs, ...) declare u_shadowMap[MAX_SHADOW_MAP_COUNT_ABS]. Bind a
    // valid depth texture to every remaining slot so a sampler2DShadow never
    // targets an unbound (non-depth) texture object, which is GL undefined
    // behavior. These slots are never sampled dynamically (bounded by
    // u_shadowCount), so reusing the last cascade texture is harmless.
    if (!m_cascades.empty()) {
        const auto lastTextureID = m_cascades.back()->getTextureID();
        for (int index = static_cast<int>(m_cascades.size());
            index < MAX_SHADOW_MAP_COUNT_ABS;
            ++index)
        {
            state.bindTexture(UNIT_SHADOW_MAP_FIRST + index, lastTextureID, false);
        }
    }
}

bool ShadowMapRenderer::render(
    const render::RenderContext& ctx)
{
    ctx.validateRender("shadow_map");

    if (!needRender(ctx)) return false;

    const auto& dbg = ctx.getDebug();
    const auto& assets = ctx.getAssets();
    auto& state = ctx.getGLState();

    // NOTE KI avoid opengl errors while scene is loading
    // or if no light setup
    for (auto& cascade : m_cascades) {
        cascade->clear();
    }

    // NOTE KI no shadows if no light
    if (!dbg.m_lightEnabled) return false;

    auto* node = ctx.m_collection->getDirLightNode().toNode();
    if (!node) return false;


    {
        // OpenGL Programming Guide, 8th Edition, page 404
        // Enable polygon offset to resolve depth-fighting isuses
        state.setEnabled(GL_POLYGON_OFFSET_FILL, assets.shadowPolygonOffsetEnabled);
        state.polygonOffset(assets.shadowPolygonOffset);
        state.cullFace(GL_FRONT);

        for (auto& cascade : m_cascades) {
            cascade->render(ctx);
        }

        state.cullFace(ctx.m_defaults.m_cullFace);
        state.setEnabled(GL_POLYGON_OFFSET_FILL, false);
    }

    m_rotateElapsedSecs += ctx.getClock().elapsedSecs;
    if (m_rotateElapsedSecs > 5) {
        m_activeCascade = (m_activeCascade + 1) % m_cascades.size();
        m_rotateElapsedSecs = 0.f;
    }

    m_rendered = true;

    return true;
}
