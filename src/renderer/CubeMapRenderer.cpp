#include "CubeMapRenderer.h"

#include <vector>

#include "asset/Assets.h"
#include "asset/DynamicCubeMap.h"

#include "shader/Shader.h"

#include "pool/NodeHandle.h"

#include "mesh/LodMesh.h"

#include "model/Node.h"
#include "model/Snapshot.h"
#include "model/Viewport.h"

#include "script/CommandEngine.h"
#include "script/command/MoveNode.h"

#include "engine/PrepareContext.h"
#include "engine/UpdateViewContext.h"

#include "registry/Registry.h"
#include "registry/NodeRegistry.h"

#include "render/RenderContext.h"
#include "render/NodeCollection.h"
#include "debug/DebugContext.h"
#include "render/Batch.h"
#include "render/FrameBuffer.h"
#include "render/DrawContext.h"
#include "render/DrawableInfo.h"
#include "render/NodeDraw.h"
#include "render/CubeMapBuffer.h"

#include "renderer/WaterMapRenderer.h"
#include "renderer/MirrorMapRenderer.h"



// https://stackoverflow.com/questions/28845375/rendering-a-dynamic-cubemap-opengl
// https://mbroecker.com/project_dynamic_cubemapping.html

namespace {
    //    basePath + "/right.jpg",
    //    basePath + "/left.jpg",
    //    basePath + "/top.jpg",
    //    basePath + "/bottom.jpg",
    //    basePath + "/front.jpg",
    //    basePath + "/back.jpg"

    //#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
    //#define GL_TEXTURE_CUBE_MAP_NEGATIVE_X 0x8516
    //#define GL_TEXTURE_CUBE_MAP_POSITIVE_Y 0x8517
    //#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Y 0x8518
    //#define GL_TEXTURE_CUBE_MAP_POSITIVE_Z 0x8519
    //#define GL_TEXTURE_CUBE_MAP_NEGATIVE_Z 0x851A

    // https://dsweeneyblog.wordpress.com/2016/10/03/dynamic-cube-mapping-in-opengl/
    // +X (right)
    // -X (left)
    // +Y (top)
    // -Y (bottom)
    // +Z (front)
    // -Z (back)
    const glm::vec3 CAMERA_FRONT[6] = {
        {  1,  0,  0 },
        { -1,  0,  0 },
        {  0,  1,  0 },
        {  0, -1,  0 },
        {  0,  0,  1 },
        {  0,  0, -1 },
    };

    const glm::vec3 CAMERA_UP[6] = {
        {  0, -1,  0 },
        {  0, -1,  0 },
        {  0,  0,  1 },
        {  0,  0, -1 },
        {  0, -1,  0 },
        {  0, -1,  0 },
    };

    const glm::vec4 DEBUG_COLOR[6] = {
        {  1,  0,  0, 0 },
        {  0,  1,  0, 0 },
        {  0,  0,  1, 0 },
        {  1,  1,  0, 0 },
        {  0,  1,  1, 0 },
        {  1,  0,  1, 0 },
    };
}

CubeMapRenderer::~CubeMapRenderer()
{}

void CubeMapRenderer::prepareRT(
    const PrepareContext& ctx)
{
    if (m_prepared) return;
    m_prepared = true;

    Renderer::prepareRT(ctx);

    const auto& assets = ctx.getAssets();

    {
        m_nodeDraw = std::make_unique<render::NodeDraw>(m_name);

        auto& pipeline = m_nodeDraw->m_pipeline;
        pipeline.m_particle = false;
        pipeline.m_decal = false;
        pipeline.m_fog = false;
        pipeline.m_emission = false;
        pipeline.m_bloom = false;

        m_nodeDraw->prepareRT(ctx);
    }

    m_renderFrameStart = assets.cubeMapRenderFrameStart;
    m_renderFrameStep = assets.cubeMapRenderFrameStep;

    m_nearPlane = assets.cubeMapNearPlane;
    m_farPlane = assets.cubeMapFarPlane;

    {
        m_tagMaterial = Material::createMaterial(BasicMaterial::highlight);
        m_tagMaterial->kd = glm::vec4(0.f, 0.8f, 0.8f, 1.f);
        Material::registerMaterial(m_tagMaterial);
    }

    const int size = assets.cubeMapSize;

    {
        m_curr = std::make_unique<DynamicCubeMap>(fmt::format("{}_next", m_name), size);
        m_curr->prepareRT(
            ctx,
            false, { 0, 0, 1.f, 1.f });

        m_prev = std::make_unique<DynamicCubeMap>(fmt::format("{}_prev", m_name), size);
        m_prev->prepareRT(
            ctx,
            false,
            { 0, 1.f, 0, 1.f });
    }

    glm::vec3 origo{ 0 };
    for (int face = 0; face < 6; face++) {
        auto& camera = m_cameras.emplace_back(origo, CAMERA_FRONT[face], CAMERA_UP[face]);
        auto up = camera.getViewRight();
        camera.setFov(90.f);
    }

    m_waterMapRenderer = std::make_unique<WaterMapRenderer>(fmt::format("{}_cube", m_name), false, false, true);
    m_waterMapRenderer->setEnabled(assets.waterMapEnabled);

    if (m_waterMapRenderer->isEnabled()) {
        m_waterMapRenderer->prepareRT(ctx);
    }

    m_mirrorMapRenderer = std::make_unique<MirrorMapRenderer>(fmt::format("{}_cube", m_name), false, false, true);
    m_mirrorMapRenderer->setEnabled(assets.mirrorMapEnabled);

    if (m_mirrorMapRenderer->isEnabled()) {
        m_mirrorMapRenderer->prepareRT(ctx);
    }
}

void CubeMapRenderer::updateView(const UpdateViewContext& parentCtx)
{
    const auto& dbg = parentCtx.getDebug();
    m_enabled = dbg.m_cubeMapEnabled;

    if (!isEnabled()) return;

    const auto& assets = parentCtx.getAssets();
    const int size = assets.cubeMapSize;

    UpdateViewContext localCtx{
        parentCtx.getEngine(),
        size,
        size};

    const float bufferScale = dbg.m_cubeMapBufferScale;
    m_nodeDraw->updateView(localCtx, bufferScale);

    // NOTE KI nested renderers scale down from current
    m_waterMapRenderer->updateView(localCtx);
    m_mirrorMapRenderer->updateView(localCtx);
}

void CubeMapRenderer::bindTexture(kigl::GLState& state)
{
    if (!isEnabled()) {
        m_prev->unbindTexture(state, UNIT_CUBE_MAP);
        return;
    }

    //if (!rendered) return;
    m_prev->bindTexture(state, UNIT_CUBE_MAP);
}

bool CubeMapRenderer::render(
    const render::RenderContext& parentCtx)
{
    const auto& assets = parentCtx.getAssets();

    parentCtx.validateRender("cube_map");

    if (!isEnabled()) return false;

    if (!m_cleared) {
        clearCubeMap(parentCtx, *m_prev.get());
        m_cleared = true;
    }

    if (!needRender(parentCtx)) return false;

    model::Node* centerNode = findClosest(parentCtx);
    if (m_lastClosest && setClosest(parentCtx, centerNode, -1)) {
        m_curr->m_updateFace = -1;
        m_prev->m_updateFace = -1;
        m_curr->m_rendered = false;
        m_prev->m_rendered = false;
    }
    if (!centerNode) return false;

    // https://www.youtube.com/watch?v=lW_iqrtJORc
    // https://eng.libretexts.org/Bookshelves/Computer_Science/Book%3A_Introduction_to_Computer_Graphics_(Eck)/07%3A_3D_Graphics_with_WebGL/7.04%3A_Framebuffers
    // view-source:math.hws.edu/eck/cs424/graphicsbook2018/source/webgl/cube-camera.html

    //m_curr->bind(mainCtx);

    unsigned int fromFace = m_curr->m_updateFace;
    unsigned int updateCount = 1;
    bool full = true;// fromFace == -1;

    if (full) {
        fromFace = 0;
        updateCount = 6;
    }

    for (unsigned int face = fromFace; face < fromFace + updateCount; face++) {
        glm::vec4 debugColor{ DEBUG_COLOR[face] };

        // centerNode->getVolume()->getRadius();

        const auto* snapshot = centerNode->getSnapshotRT();
        if (!snapshot) continue;

        const auto& center = snapshot->getWorldPosition();
        auto& camera = m_cameras[face];
        camera.setWorldPosition(center);

        render::RenderContext localCtx("CUBE",
            &parentCtx,
            &camera,
            m_nearPlane,
            m_farPlane,
            m_curr->m_size, m_curr->m_size);

        localCtx.m_useSsao = false;
        localCtx.m_useParticles = false;
        localCtx.m_useDecals = false;
        localCtx.m_useFog = false;
        localCtx.m_useEmission = false;
        localCtx.m_useBloom = false;
        localCtx.m_forceLineMode = false;

        bindTexture(localCtx.getGLState());

        auto targetBuffer = m_curr->asFrameBuffer(face);
        drawNodes(localCtx, &targetBuffer, centerNode, debugColor);
    }

    if (full)
        m_curr->m_rendered = true;

    //m_curr->unbind(mainCtx);
    m_prev.swap(m_curr);

    if (m_curr->m_rendered) {
        m_curr->m_updateFace = (m_curr->m_updateFace + 1) % 6;
    }

    m_rendered = true;
    return true;
}

void CubeMapRenderer::clearCubeMap(
    const render::RenderContext& ctx,
    DynamicCubeMap& cube)
{
    const glm::vec4 clearColor{ 0.f };
    const float clearDepth{ 1.f };

    for (int face = 0; face < 6; face++) {
        // NOTE KI side vs. face difference
        // https://stackoverflow.com/questions/55169053/opengl-render-to-cubemap-using-dsa-direct-state-access
        glNamedFramebufferTextureLayer(
            cube.m_fbo,
            GL_COLOR_ATTACHMENT0,
            cube.m_cubeMap.m_cubeTexture,
            0,
            face);

        glClearNamedFramebufferfv(cube.m_fbo, GL_COLOR, 0, glm::value_ptr(clearColor));
        glClearNamedFramebufferfv(cube.m_fbo, GL_DEPTH, 0, &clearDepth);
    }

    cube.unbind(ctx);
}

void CubeMapRenderer::drawNodes(
    const render::RenderContext& ctx,
    render::CubeMapBuffer* targetBuffer,
    const model::Node* current,
    const glm::vec4& debugColor)
{
    const auto& assets = ctx.getAssets();
    const auto& dbg = ctx.getDebug();

    bool renderedWater{ false };
    bool renderedMirror{ false };

    if (dbg.m_cubeMapRenderWater) {
        // NOTE KI notice if water was actually existing
        if (m_waterMapRenderer->isEnabled()) {
            renderedWater = m_waterMapRenderer->render(ctx);
        }
    }

    if (dbg.m_cubeMapRenderMirror) {
        // NOTE KI mirror is *NOT* rendered in all cube sides
        // => only when eye reflect dir in mirror matches closest
        if (m_mirrorMapRenderer->isEnabled()) {
            renderedMirror = m_mirrorMapRenderer->render(ctx);
        }
    }

    // NOTE KI barrier to ensure nested render writes are visible for texture sampling
    if (renderedWater || renderedMirror) {
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    }

    if (m_waterMapRenderer->isEnabled() && renderedWater) {
        m_waterMapRenderer->bindTexture(ctx.getGLState());
    }

    if (m_mirrorMapRenderer->isEnabled() && renderedMirror) {
        m_mirrorMapRenderer->bindTexture(ctx.getGLState());
    }

    ctx.updateUBOs();
    ctx.bindDefaults();

    // TODO KI to match special logic in CubeMapBuffer
    targetBuffer->bindFace();

    //targetBuffer->clear(ctx, GL_COLOR_BUFFER_BIT, debugColor);;
    targetBuffer->invalidateAll();
    targetBuffer->clearAll();

    const auto currentEntityIndex = current->getEntityIndex();
    const auto currentId = current->getId();

    render::DrawContext drawContext{
        // NOTE KI skip drawing center node itself (can produce odd results)
        // => i.e. show garbage from old render round and such
        [currentEntityIndex, currentId](const render::DrawableInfo& d) {
            return !d.m_flags.noReflect &&
                d.entityIndex != currentEntityIndex &&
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

    targetBuffer->unbind(ctx);
}

model::Node* CubeMapRenderer::findClosest(const render::RenderContext& ctx)
{
    auto& nodes = ctx.m_collection->m_cubeMapNodes;

    if (nodes.empty()) return nullptr;

    const glm::vec3& cameraPos = ctx.m_camera->getWorldPosition();
    const glm::vec3& cameraDir = ctx.m_camera->getViewFront();

    std::map<float, model::Node*> sorted;

    for (const auto& handle : nodes) {
        auto* node = handle.toNode();
        if (!node) continue;

        const auto* snapshot = node->getSnapshotRT();
        if (!snapshot) continue;

        auto dist2 = glm::distance2(snapshot->getWorldPosition(), cameraPos);

        if (false) {
            const glm::vec3 ray = snapshot->getWorldPosition() - cameraPos;
            const glm::vec3 fromCamera = glm::normalize(ray);
            const float dot = glm::dot(fromCamera, cameraDir);
            if (dot < 0) continue;
        }

        sorted[dist2] = node;
    }

    for (std::map<float, model::Node*>::iterator it = sorted.begin(); it != sorted.end(); ++it) {
        return it->second;
    }
    return nullptr;
}
