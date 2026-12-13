#include "WaterMapRenderer.h"

#include "asset/Assets.h"

#include "shader/Shader.h"
#include "shader/ProgramRegistry.h"

#include "kigl/GLState.h"

#include "render/Camera.h"

#include "pool/NodeHandle.h"

#include "mesh/LodMesh.h"

#include "model/Node.h"
#include "model/Snapshot.h"
#include "model/Viewport.h"

#include "registry/Registry.h"
#include "registry/NodeRegistry.h"

#include "engine/PrepareContext.h"
#include "engine/UpdateViewContext.h"

#include "render/FrameBuffer.h"
#include "render/NodeCollection.h"
#include "render/RenderContext.h"
#include "debug/DebugContext.h"
#include "render/Batch.h"
#include "render/NodeDraw.h"
#include "render/DrawContext.h"
#include "render/DrawableInfo.h"

#include "WaterNoiseGenerator.h"


namespace {
    const glm::vec3 CAMERA_FRONT[2] = {
        {  0,  0,  -1 },
        {  0,  0,  -1 },
    };

    const glm::vec3 CAMERA_UP[2] = {
        {  0,  1,  0 },
        {  0,  1,  0 },
    };

    static const int ATT_ALBEDO_INDEX = 0;
}

WaterMapRenderer::~WaterMapRenderer() = default;

void WaterMapRenderer::prepareRT(
    const PrepareContext& ctx)
{
    if (m_prepared) return;
    m_prepared = true;

    Renderer::prepareRT(ctx);

    const auto& assets = ctx.getAssets();

    {
        m_nodeDraw = std::make_unique<render::NodeDraw>(m_name);

        auto& pipeline = m_nodeDraw->m_pipeline;
        pipeline.m_preDepth = false;
        pipeline.m_particle = false;
        pipeline.m_decal = false;
        pipeline.m_fog = false;
        pipeline.m_emission = false;
        pipeline.m_bloom = false;

        m_nodeDraw->prepareRT(ctx);
    }

    {
        m_tagMaterial = Material::createMaterial(BasicMaterial::highlight);
        Material::registerMaterial(m_tagMaterial);
    }

    m_renderFrameStart = assets.waterMapRenderFrameStart;
    m_renderFrameStep = assets.waterMapRenderFrameStep;

    m_nearPlane = assets.waterMapNearPlane;
    m_farPlane = assets.waterMapFarPlane;

    if (m_doubleBuffer) {
        m_bufferCount = 2;
        m_prevIndex = 1;
    }

    //WaterNoiseGenerator generator;
    //noiseTextureID = generator.generate();

    {
        m_reflectionDebugViewport = util::Ref<model::Viewport>::create(
            "WaterReflect",
            glm::vec3(0.5, 0.5, 0),
            glm::vec3(0, 0, 0),
            glm::vec2(0.5f, 0.5f),
            false,
            0,
            ProgramRegistry::get().getProgram(SHADER_VIEWPORT));

        m_reflectionDebugViewport->setBindBefore([this](model::Viewport& vp) {
            auto& fbo = m_reflectionFrameBuffers[m_prevIndex];
            vp.setTexture(
                fbo->m_spec.attachments[0].textureID,
                fbo->m_spec.getSize());
            vp.setSourceFrameBuffer(fbo);
            });

        m_reflectionDebugViewport->prepareRT();
    }

    {
        m_refractionDebugViewport = util::Ref<model::Viewport>::create(
            "WaterRefract",
            glm::vec3(0.5, 0.0, 0),
            glm::vec3(0, 0, 0),
            glm::vec2(0.5f, 0.5f),
            false,
            0,
            ProgramRegistry::get().getProgram(SHADER_VIEWPORT));

        m_refractionDebugViewport->setBindBefore([this](model::Viewport& vp) {
            auto& fbo = m_refractionFrameBuffers[m_prevIndex];
            vp.setTexture(
                fbo->m_spec.attachments[0].textureID,
                fbo->m_spec.getSize());
            vp.setSourceFrameBuffer(fbo);
            });

        m_refractionDebugViewport->prepareRT();
    }

    glm::vec3 origo(0);
    for (int i = 0; i < 2; i++) {
        auto & camera = m_cameras.emplace_back(origo, CAMERA_FRONT[i], CAMERA_UP[i]);
        camera.setFov(90.0);
    }
}

void WaterMapRenderer::updateView(const UpdateViewContext& parentCtx)
{
    const auto& dbg = parentCtx.getDebug();
    m_enabled = dbg.m_waterMapEnabled;

    if (!isEnabled()) return;

    const auto& assets = parentCtx.getAssets();

    int w;
    int h;
    {
        const auto& res = parentCtx.m_resolution;
        const float bufferScale = std::max(
            dbg.m_waterMapRefractionBufferScale,
            dbg.m_waterMapReflectionBufferScale);

        w = (int)(bufferScale * res.x);
        h = (int)(bufferScale * res.y);

        if (m_squareAspectRatio) {
            h = w;
        }

        if (w < 1) w = 1;
        if (h < 1) h = 1;

        bool changed = w != m_width || h != m_height;
        if (!changed) return;

        m_width = w;
        m_height = h;
    }

    {
        UpdateViewContext localCtx{
            parentCtx.getEngine(),
            w,
            h };

        m_nodeDraw->updateView(localCtx, 1.f);
    }

    updateReflectionView(parentCtx);
    updateRefractionView(parentCtx);
}

void WaterMapRenderer::updateReflectionView(const UpdateViewContext& ctx)
{
    const auto& assets = ctx.getAssets();
    const auto& dbg = ctx.getDebug();

    int w;
    int h;
    {
        const auto& res = ctx.m_resolution;

        w = (int)(dbg.m_waterMapReflectionBufferScale * res.x);
        h = (int)(dbg.m_waterMapReflectionBufferScale * res.y);

        if (m_squareAspectRatio) {
            h = w;
        }

        if (w < 1) w = 1;
        if (h < 1) h = 1;

        bool changed = w != m_reflectionWidth || h != m_reflectionHeight;
        if (!changed) return;

        m_reflectionWidth = w;
        m_reflectionHeight = h;
    }

    m_reflectionFrameBuffers.clear();

    auto albedo = render::FrameBufferAttachment::getTextureRGBHdr();
    albedo.minFilter = GL_LINEAR;
    albedo.magFilter = GL_LINEAR;
    albedo.textureWrapS = GL_REPEAT;
    albedo.textureWrapT = GL_REPEAT;

    for (int i = 0; i < m_bufferCount; i++) {
        {
            render::FrameBufferSpecification spec = {
                w, h,
                {
                    albedo,
                }
            };

            m_reflectionFrameBuffers.push_back(util::Ref<render::FrameBuffer>::create(
                fmt::format("{}_reflect_{}x{}_{}", m_name, w, h, i),
                spec));
        }
    }

    for (auto& buf : m_reflectionFrameBuffers) {
        buf->prepare();
    }
}

void WaterMapRenderer::updateRefractionView(const UpdateViewContext& ctx)
{
    const auto& assets = ctx.getAssets();
    const auto& dbg = ctx.getDebug();

    int w;
    int h;
    {
        const auto& res = ctx.m_resolution;

        w = (int)(dbg.m_waterMapRefractionBufferScale * res.x);
        h = (int)(dbg.m_waterMapRefractionBufferScale * res.y);

        if (m_squareAspectRatio) {
            h = w;
        }

        if (w < 1) w = 1;
        if (h < 1) h = 1;

        bool changed = w != m_refractionWidth || h != m_refractionHeight;
        if (!changed) return;

        m_refractionWidth = w;
        m_refractionHeight = h;
    }

    m_refractionFrameBuffers.clear();

    auto albedo = render::FrameBufferAttachment::getTextureRGBHdr();
    albedo.minFilter = GL_LINEAR;
    albedo.magFilter = GL_LINEAR;
    albedo.textureWrapS = GL_REPEAT;
    albedo.textureWrapT = GL_REPEAT;

    for (int i = 0; i < m_bufferCount; i++) {
        {
            render::FrameBufferSpecification spec = {
                w, h,
                {
                    albedo,
                }
            };

            m_refractionFrameBuffers.push_back(util::Ref<render::FrameBuffer>::create(
                fmt::format("{}_refract_{}x{}_{}", m_name, w, h, i),
                spec));
        }
    }

    for (auto& buf : m_refractionFrameBuffers) {
        buf->prepare();
    }
}

void WaterMapRenderer::bindTexture(kigl::GLState& state)
{
    //if (!m_rendered) return;

    auto& refractionBuffer = m_refractionFrameBuffers[m_prevIndex];
    auto& reflectionBuffer = m_reflectionFrameBuffers[m_prevIndex];

    if (!isEnabled()) {
        reflectionBuffer->unbindTexture(state, UNIT_WATER_REFLECTION);
        refractionBuffer->unbindTexture(state, UNIT_WATER_REFRACTION);
        return;
    }

    reflectionBuffer->bindTexture(state, ATT_ALBEDO_INDEX, UNIT_WATER_REFLECTION);
    refractionBuffer->bindTexture(state, ATT_ALBEDO_INDEX, UNIT_WATER_REFRACTION);

    if (m_noiseTextureID > 0) {
        state.bindTexture(UNIT_WATER_NOISE, m_noiseTextureID, false);
    }
}

bool WaterMapRenderer::render(
    const render::RenderContext& parentCtx)
{
    parentCtx.validateRender("water_map");

    if (!needRender(parentCtx)) return false;

    auto closest = findClosest(parentCtx);
    setClosest(parentCtx, closest, m_tagMaterial->m_registeredIndex);
    if (!closest) return false;

    auto& state = parentCtx.getGLState();

    // https://www.youtube.com/watch?v=7T5o4vZXAvI&list=PLRIWtICgwaX23jiqVByUs0bqhnalNTNZh&index=7
    // computergraphicsprogrammminginopenglusingcplusplussecondedition.pdf

    const auto* parentCamera = parentCtx.m_camera;
    const auto& parentCameraFront = parentCamera->getViewFront();
    const auto& parentCameraRight = parentCamera->getViewRight();
    const auto& parentCameraUp = parentCamera->getViewUp();
    const auto& parentCameraPos = parentCamera->getWorldPosition();
    const auto& parentCameraFov = parentCamera->getFov();

    const auto* snapshot = closest->getSnapshotRT();
    if (!snapshot) return false;

    const auto& planePos = snapshot->getWorldPosition();
    const float sdist = parentCameraPos.y - planePos.y;

    // https://prideout.net/clip-planes

    state.setEnabled(GL_CLIP_DISTANCE0, true);

    // reflection map
    {
        auto& camera = m_cameras[0];
        {
            glm::vec3 cameraPos = parentCameraPos;
            cameraPos.y -= sdist * 2;

            // NOTE KI rotate camera
            glm::vec3 cameraFront = parentCameraFront;
            cameraFront.y *= -1;
            glm::vec3 cameraUp = glm::normalize(glm::cross(parentCameraRight, cameraFront));

            camera.setWorldPosition(cameraPos);
            camera.setAxis(cameraFront, cameraUp);
            camera.setFov(parentCameraFov);
        }

        auto& reflectionBuffer = m_reflectionFrameBuffers[m_currIndex];

        render::RenderContext localCtx(
            "WATER_REFLECT",
            &parentCtx,
            &camera,
            m_nearPlane,
            m_farPlane,
            reflectionBuffer->m_spec.width,
            reflectionBuffer->m_spec.height);

        localCtx.m_useSsao = false;
        localCtx.m_useParticles = false;
        localCtx.m_useDecals = false;
        localCtx.m_useFog = false;
        localCtx.m_useEmission = false;
        localCtx.m_useBloom = false;
        localCtx.m_useWaterCaustics = false;
        localCtx.m_forceLineMode = false;

        {
            ClipPlaneUBO& clip = localCtx.m_clipPlanesUBO.u_clipping[0];

            glm::vec3 normal = glm::vec3(0, (sdist > 0 ? 1 : -1), 0);
            float dist = (sdist > 0 ? -1 : 1) * planePos.y;

            clip.u_plane = glm::vec4(normal, dist);
            localCtx.m_clipPlanesUBO.u_clipCount = 1;
        }

        drawNodes(localCtx, reflectionBuffer.get(), closest, true);
    }

    // refraction map
    {
        auto& camera = m_cameras[1];
        {
            const auto& cameraPos = parentCameraPos;
            const auto& cameraFront = parentCameraFront;

            camera.setWorldPosition(cameraPos);
            camera.setAxis(cameraFront, parentCameraUp);
            camera.setFov(parentCameraFov);
        }

        auto& refractionBuffer = m_refractionFrameBuffers[m_currIndex];

        render::RenderContext localCtx(
            "WATER_REFRACT",
            &parentCtx,
            &camera,
            m_nearPlane,
            m_farPlane,
            refractionBuffer->m_spec.width,
            refractionBuffer->m_spec.height);

        localCtx.m_useSsao = false;
        localCtx.m_useParticles = false;
        localCtx.m_useDecals = false;
        localCtx.m_useFog = false;
        localCtx.m_useEmission = false;
        localCtx.m_useBloom = false;
        localCtx.m_useWaterCaustics = false;
        localCtx.m_forceLineMode = false;

        {
            ClipPlaneUBO& clip = localCtx.m_clipPlanesUBO.u_clipping[0];

            glm::vec3 normal = glm::vec3(0, (sdist > 0 ? -1 : 1), 0);
            float dist = (sdist > 0 ? 1 : -1) * planePos.y;

            clip.u_plane = glm::vec4(normal, dist);

            localCtx.m_clipPlanesUBO.u_clipCount = 1;
        }

        drawNodes(localCtx, refractionBuffer.get(), closest, false);
    }

    state.setEnabled(GL_CLIP_DISTANCE0, false);
    parentCtx.updateClipPlanesUBO();

    m_prevIndex = m_currIndex;
    m_currIndex = (m_currIndex + 1) % m_bufferCount;

    m_rendered = true;

    return true;
}

void WaterMapRenderer::drawNodes(
    const render::RenderContext& ctx,
    render::FrameBuffer* targetBuffer,
    model::Node* current,
    bool reflect)
{
    // NOTE KI flush before touching clip distance
    ctx.validateRender("water-nodes");

    ctx.updateUBOs();
    ctx.bindDefaults();
    ctx.updateClipPlanesUBO();

    //const glm::vec4 debugColor(0.9f, 0.3f, 0.3f, 0.0f);
    //targetBuffer->clear(ctx, GL_COLOR_BUFFER_BIT, debugColor);
    targetBuffer->invalidateAll();
    targetBuffer->clearAll();

    {
        auto* sourceNode = m_sourceNode.toNode();

        const auto currentEntityIndex = current->getEntityIndex();
        const auto sourceEntityIndex = sourceNode ? sourceNode->getEntityIndex() : 0;
        const auto currentId = current->getId();

        render::DrawContext drawContext{
            [currentEntityIndex, sourceEntityIndex, currentId, reflect](const render::DrawableInfo& d) {
                return !d.m_flags.water &&
                    (reflect ? !d.m_flags.noReflect : !d.m_flags.noRefract) &&
                    d.entityIndex != currentEntityIndex &&
                    d.entityIndex != sourceEntityIndex &&
                    d.m_ignoredBy != currentId;
            },
            render::KIND_ALL,
            GL_COLOR_BUFFER_BIT,
            // real filter => fold into the cull (VISIBLE_SELECTED), not per pass
            true
        };

        m_nodeDraw->drawNodes(
            ctx,
            drawContext,
            targetBuffer);
    }
}

model::Node* WaterMapRenderer::findClosest(
    const render::RenderContext& ctx)
{
    auto& nodes = ctx.m_collection->m_waterNodes;

    if (nodes.empty()) return nullptr;

    const glm::vec3& cameraPos = ctx.m_camera->getWorldPosition();
    const glm::vec3& cameraDir = ctx.m_camera->getViewFront();

    std::map<float, model::Node*> sorted;

    for (const auto& handle : nodes) {
        auto* node = handle.toNode();
        if (!node) continue;

        const auto* snapshot = node->getSnapshotRT();
        if (!snapshot) continue;

        //auto dist2 = glm::distance2(snapshot.getWorldPosition(), cameraPos);
        auto dist2 = cameraPos.y - snapshot->getWorldPosition().y;

        //glm::vec3 fromCamera = glm::normalize(ray);
        //float dot = glm::dot(fromCamera, cameraDir);
        //if (dot < 0) continue;
        sorted[dist2] = node;
    }

    for (std::map<float, model::Node*>::iterator it = sorted.begin(); it != sorted.end(); ++it) {
        return it->second;
    }

    return nullptr;
}
