#include "LodMesh.h"

#include <regex>

#include <fmt/format.h>

#include "util/Log.h"
#include "util/glm_util.h"

#include "asset/Assets.h"
#include "asset/AABBBuilder.h"

#include "material/Material.h"

#include "shader/Program.h"

#include "util/util.h"

#include "kigl/GLVertexArray.h"

#include "render/size.h"
#include "render/InstanceFlags.h"

#include "animation/Rig.h"
#include "animation/RigNode.h"

#include "Mesh.h"
#include "VaoMesh.h"

namespace {
}

namespace mesh {
    LodMesh::LodMesh()
    {}

    LodMesh::LodMesh(const util::Ref<Mesh>& mesh)
    {
        setMesh(mesh);
    }

    LodMesh::LodMesh(LodMesh&& o) noexcept
    {
        m_priority = o.m_priority;

        m_mesh = o.m_mesh;
        m_id = o.m_id;

        m_scale = o.m_scale;
        m_baseScale = o.m_baseScale;
        m_baseAxis = o.m_baseAxis;
        m_baseFront = o.m_baseFront;
        m_baseAdjust = o.m_baseAdjust;

        //m_animationRigTransform = o.m_animationRigTransform;
        m_baseTransform = o.m_baseTransform;

        m_material = std::move(o.m_material);

        m_vaoId = o.m_vaoId;

        m_minDistance2 = o.m_minDistance2;
        m_maxDistance2 = o.m_maxDistance2;

        m_programId = o.m_programId;
        m_oitProgramId = o.m_oitProgramId;
        m_shadowProgramId = o.m_shadowProgramId;
        m_preDepthProgramId = o.m_preDepthProgramId;
        m_selectionProgramId = o.m_selectionProgramId;
        m_idProgramId = o.m_idProgramId;
        m_normalProgramId = o.m_normalProgramId;
        m_drawOptions = o.m_drawOptions;

        m_flags = o.m_flags;

        o.m_material = nullptr;
    }

    LodMesh::~LodMesh()
    {}

    LodMesh& LodMesh::operator=(LodMesh&& o) noexcept
    {
        m_priority = o.m_priority;

        m_mesh = o.m_mesh;
        m_id = o.m_id;

        m_scale = o.m_scale;
        m_baseScale = o.m_baseScale;

        m_material = std::move(o.m_material);

        m_vaoId = o.m_vaoId;

        m_minDistance2 = o.m_minDistance2;
        m_maxDistance2 = o.m_maxDistance2;

        m_programId = o.m_programId;
        m_oitProgramId = o.m_oitProgramId;
        m_shadowProgramId = o.m_shadowProgramId;
        m_preDepthProgramId = o.m_preDepthProgramId;
        m_selectionProgramId = o.m_selectionProgramId;
        m_idProgramId = o.m_idProgramId;
        m_normalProgramId = o.m_normalProgramId;
        m_drawOptions = o.m_drawOptions;

        //m_animationRigTransform = o.m_animationRigTransform;

        m_flags = o.m_flags;

        o.m_material = nullptr;

        return *this;
    }

    std::string LodMesh::str() const noexcept
    {
        return fmt::format(
            "<LOD_MESH: min={}, max={}, vao={}, mesh={}, material={}>",
            sqrt(m_minDistance2),
            sqrt(m_maxDistance2),
            m_vaoId,
            m_mesh ? m_mesh->str() : "N/A",
            m_material ? m_material->m_registeredIndex : 0);
    }

    uint32_t LodMesh::getBaseVertex() const noexcept
    {
        return m_mesh->getBaseVertex();
    }

    uint32_t LodMesh::getBaseIndex() const noexcept
    {
        return m_mesh->getBaseIndex();
    }

    //uint32_t LodMesh::getVertexCount() const noexcept
    //{
    //    return m_mesh->getVertexCount();
    //}

    uint32_t LodMesh::getIndexCount() const noexcept
    {
        return m_mesh->getIndexCount();
    }

    const util::Ref<Material>& LodMesh::getMaterial() const noexcept
    {
        return m_material;
    }

    util::Ref<Material>& LodMesh::modifyMaterial() noexcept
    {
        return m_material;
    }

    void LodMesh::setMaterial(const util::Ref<Material>& src) noexcept
    {
        if (!src) {
            m_material.reset();
            return;
        }

        // NOTE KI copy of material for isntance
        // => material *is* per mesh type
        // => Sharing *might* be sometims possible, in practice tricky
        if (!m_material) {
            m_material = util::Ref<Material>::create();
        }
        *m_material = *src;

        setupDrawOptions();
    }

    void LodMesh::clearMaterial() noexcept
    {
        m_material.reset();
    }

    ki::material_index LodMesh::getMaterialIndex() const noexcept
    {
        return m_material ? m_material->m_registeredIndex : 0;
    }

    void LodMesh::setupDrawOptions()
    {
        if (!m_material) return;

        auto& material = *m_material;

        // NOTE KI reset: m_kindBits defaults to KIND_SOLID, so without clearing it the |=
        // below would leave SOLID always set (alpha -> SOLID|ALPHA), which double-emits in
        // the per-kind draw sweep. Kinds must be exclusive: SOLID | ALPHA | ALPHA+BLEND.
        m_drawOptions.m_kindBits = 0;
        if (material.alpha) {
            m_drawOptions.m_kindBits |= render::KIND_ALPHA;
        }
        if (material.blend) {
            m_drawOptions.m_kindBits |= render::KIND_ALPHA;
            m_drawOptions.m_kindBits |= render::KIND_BLEND;
        }
        if (m_drawOptions.m_kindBits == 0) {
            m_drawOptions.m_kindBits = render::KIND_SOLID;
        }

        m_drawOptions.m_useDeferred = material.useDeferred;
        // NOTE KI order; after resolving blend
        m_drawOptions.m_useOit = material.useDeferred && m_drawOptions.isBlend();

        m_drawOptions.m_renderBack = material.renderBack;
        m_drawOptions.m_lineMode = material.lineMode;
        m_drawOptions.m_reverseFrontFace = material.reverseFrontFace;
        m_drawOptions.m_noDepth = material.noDepth;

        m_drawOptions.m_clip = m_flags.clip;

        if (m_flags.billboard) m_drawOptions.m_flags |= render::INSTANCE_BILLBOARD_BIT;
        //if (m_flags.tessellation) m_drawOptions.m_flags |= render::INSTANCE_TESSELATION_BIT;

        m_programId = material.getProgram(material::ProgramType::shader);
        m_oitProgramId = material.getProgram(material::ProgramType::oit);
        m_shadowProgramId = material.getProgram(material::ProgramType::shadow);
        m_preDepthProgramId = material.getProgram(material::ProgramType::pre_depth);
        m_selectionProgramId = material.getProgram(material::ProgramType::selection);
        m_idProgramId = material.getProgram(material::ProgramType::object_id);
        m_normalProgramId = material.getProgram(material::ProgramType::normal);

        {
            const auto& drawOptions = m_drawOptions;
            const bool isSolid = drawOptions.isKind(render::KIND_SOLID);
            const bool isAlpha = drawOptions.isKind(render::KIND_ALPHA);
            const bool isBlend = drawOptions.isKind(render::KIND_BLEND);

            // NOTE KI the sweep dispatch (CollectionRender::drawNodesImpl) assumes the kind
            // model is SOLID | ALPHA | ALPHA|BLEND: BLEND is always also ALPHA, and SOLID is
            // exclusive of ALPHA/BLEND. A violation (pure BLEND, or SOLID mixed with ALPHA/BLEND)
            // would mis-handle blended-vs-alpha pass dispatch.
            const bool valid = (isSolid && !(isAlpha || isBlend)) ||
                (isAlpha && !(isSolid || isBlend)) ||
                (isBlend && isAlpha && !(isSolid));

            if (!valid) {
                KI_ERROR_OUT(fmt::format(
                    "LOD_MESH: DRAWABLE_KIND invariant violated: mesh={}, solid={} alpha={} blend={} (expected SOLID | ALPHA | ALPHA+BLEND)",
                    m_mesh ? m_mesh->str() : "NA",
                    isSolid, isAlpha, isBlend));
            }
        }
    }

    std::string LodMesh::getMeshName()
    {
        auto* mesh = getMesh<mesh::Mesh>();
        return mesh ? mesh->getName() : "NA";
    }

    void LodMesh::setMesh(
        const util::Ref<Mesh>& mesh) noexcept
    {
        m_mesh = mesh;
        if (!m_mesh) return;

        if (m_mesh->isJointVisualization()) {
            m_flags.noVolume = true;
            m_flags.useJoints = true;
            m_flags.jointVisualization = true;
        }

        setMaterial(mesh->getMaterial());

        const auto& assets = Assets::get();

        m_minDistance2 = assets.nearPlane;
        m_minDistance2 *= m_minDistance2;

        m_maxDistance2 = assets.farPlane;
        m_maxDistance2 *= m_maxDistance2;
    }

    void LodMesh::registerMaterial()
    {
        if (!m_mesh) return;

        const auto& assets = Assets::get();

        const auto& material = m_material;

        if (!material) {
            throw "missing material";
        }

        //if (assets.lodDebugEnabled) {
        //    if (m_levelMask >= 1 << 0)
        //        material->kd = glm::vec4{ 0.5f, 0.f, 0.f, 1.f };
        //    if (m_levelMask >= 1 << 1)
        //        material->kd = glm::vec4{ 0.f, 0.5f, 0.5f, 1.f };
        //    if (m_levelMask >= 1 << 2)
        //        material->kd = glm::vec4{ 0.f, 0.f, 0.5f, 1.f };
        //    if (m_levelMask >= 1 << 3)
        //        material->kd = glm::vec4{ 0.f, 0.5f, 0.f, 1.f };
        //}

        Material::registerMaterial(material);

        // TODO KI basically material could be deleted at this point
    }

    void LodMesh::prepareRT(const PrepareContext& ctx)
    {
        if (m_mesh) {
            if (auto* vao = m_mesh->prepareVAO(); vao) {
                m_vaoId = static_cast<ki::vao_id>(*vao);
            }

            auto& drawOptions = m_drawOptions;
            drawOptions.m_type = m_mesh->getDrawType();
            drawOptions.m_mode = m_mesh->getDrawMode();

            // NOTE KI tessellation is always patches
            if (m_flags.tessellation) {
                drawOptions.m_mode = backend::DrawOptions::Mode::patches;
            }

            updateTransform();
        }
    }

    void LodMesh::updateTransform() const
    {
        // Order: axis (fix up) -> front (fix facing) -> adjust (fine-tune)
        const auto baseRotation =
            util::degreesToQuat(m_baseAdjust) *
            util::frontToRotation(m_baseFront) *
            util::axisToRotation(m_baseAxis);
        m_baseTransform =
            glm::mat4(baseRotation) *
            glm::scale(glm::mat4{ 1.f }, m_scale * m_baseScale) *
            m_mesh->getOffset().toMatrix();

        if (!m_flags.useJoints) {
            m_baseTransform = m_baseTransform * m_mesh->getRigBaseTransform();
        }
    }

    AABB LodMesh::calculateAABB() const noexcept
    {
        if (!m_mesh) return {};

        AABBBuilder builder{};

        {
            updateTransform();
            builder.minmax(m_mesh->calculateAABB(m_baseTransform));
        }

        return builder.toAABB();
    }
}
