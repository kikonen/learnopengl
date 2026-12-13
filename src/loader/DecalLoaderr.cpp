#include "DecalLoader.h"

#include <filesystem>

#include "asset/Assets.h"

#include "util/Log.h"
#include "util/util.h"
#include "util/file.h"

#include "decal/DecalDefinition.h"

#include "loader/converter/YamlConverter.h"

#include "loader/document.h"
#include "loader_util.h"
#include "loader/Loaders.h"

#include "Context.h"

namespace loader {
    DecalLoader::DecalLoader(
        const util::Ref<Context>& ctx)
        : BaseLoader(ctx)
    {
    }

    void DecalLoader::loadDecals(
        const loader::DocNode& node,
        const std::string& currentDir,
        std::vector<loader::DecalData>& decals,
        Loaders& loaders) const
    {
        for (const auto& entry : node.getNodes()) {
            auto& data = decals.emplace_back();
            loadDecal(entry, currentDir, data, loaders);
        }
    }

    void DecalLoader::loadDecal(
        const loader::DocNode& node,
        const std::string& currentDir,
        loader::DecalData& data,
        Loaders& loaders) const
    {
        loadDecalPrefab(node.findNode("prefab"), currentDir, data, loaders);

        for (const auto& pair : node.getNodes()) {
            const std::string& k = pair.getName();
            const loader::DocNode& v = pair.getNode();

            if (k == "name") {
                data.name = readString(v);
            }
            else if (k == "lifetime") {
                data.lifetime = readFloat(v);
            }
            else if (k == "scale") {
                data.scale = readFloat(v);
            }
            else if (k == "rotation") {
                data.rotation = readFloat(v);
            }
            else if (k == "sprite_speed") {
                data.spriteSpeed = readFloat(v);
            }
            else if (k == "sprite_base_index") {
                data.spriteBaseIndex = readInt(v);
            }
            else if (k == "rotation_variation") {
                data.rotationVariation = readVec2(v);
            }
            else if (k == "scale_variation") {
                data.scaleVariation = readVec2(v);
            }
            else if (k == "lifetime_variation") {
                data.lifetimeVariation = readVec2(v);
            }
            else if (k == "sprite_speed_variation") {
                data.spriteSpeedVariation = readVec2(v);
            }
            else if (k == "static") {
                data.isStatic = readBool(v);
            }
            else if (k == "material") {
                loaders.m_materialLoader.loadMaterial(
                    v,
                    currentDir,
                    data.materialData,
                    loaders);
            }
            else {
                reportUnknown("decal_entry", k, v);
            }
        }
    }

    void DecalLoader::loadDecalPrefab(
        const loader::DocNode& node,
        const std::string& currentDir,
        DecalData& data,
        Loaders& loaders) const
    {
        if (node.isNull()) return;

        const auto [fullPath, exists] = resolveIncludePath(*m_ctx, currentDir, readString(node));

        if (!exists) {
            throw fmt::format("LOADER::DECAL::PREFAB_MISSING: path={}", fullPath);
        }

        KI_INFO_OUT(fmt::format("LOADER::DECAL: decal_prefab={}", fullPath));


        loader::YamlConverter converter;
        auto doc = converter.load(fullPath);

        for (const auto& pair : doc.getNodes()) {
            const std::string& k = pair.getName();
            const loader::DocNode& v = pair.getNode();

            if (k == "decal") {
                std::vector<NodeData> clones;
                loadDecal(
                    v,
                    util::dirName(fullPath),
                    data,
                    loaders);
            }
        }
    }

    std::vector<decal::DecalDefinition> DecalLoader::createDecals(
        const std::vector<loader::DecalData>& decalsData,
        Loaders& loaders) const
    {
        std::vector<decal::DecalDefinition> decals;
        for (const auto& data : decalsData) {
            decals.push_back(createDecal(data, loaders));
        }
        return decals;
    }

    decal::DecalDefinition DecalLoader::createDecal(
        const loader::DecalData& data,
        Loaders& loaders) const
    {
        decal::DecalDefinition df;

        df.setMaterial(data.materialData.material);
        if (!df.m_material) {
            df.m_material = Material::createMaterial(BasicMaterial::yellow);
        }
        df.m_material->loadTextures();
        Material::registerMaterial(df.m_material);

        df.m_sid = SID_REGISTER(data.name).asSid();
        df.m_materialIndex = df.m_material->m_registeredIndex;
        df.m_lifetime = data.lifetime;
        df.m_rotation = data.rotation;
        df.m_scale = data.scale;
        df.m_spriteBaseIndex = data.spriteBaseIndex;
        df.m_spriteCount = df.m_material->spriteCount;
        df.m_spriteSpeed = data.spriteSpeed;

        df.m_rotationVariation = data.rotationVariation;
        df.m_scaleVariation = data.scaleVariation;
        df.m_lifetimeVariation = data.lifetimeVariation;
        df.m_spriteSpeedVariation = data.spriteSpeedVariation;

        df.m_static = data.isStatic;

        return df;
    }
}
