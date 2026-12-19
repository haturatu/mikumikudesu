#include "app/preview_conversion.hpp"
#include "test_assets.hpp"

#include "core/animation.hpp"
#include "core/asset.hpp"
#include "core/audio_export.hpp"
#include "core/editor.hpp"
#include "core/fx_debug.hpp"
#include "core/image.hpp"
#include "core/media.hpp"
#include "core/model_execution.hpp"
#include "core/model_probe.hpp"
#include "core/motion.hpp"
#include "core/output.hpp"
#include "core/physics.hpp"
#include "core/profiling.hpp"
#include "core/project.hpp"
#include "core/scene.hpp"
#include "core/subayai_hair.hpp"
#include "core/subayai_material.hpp"
#include "core/task_scheduler.hpp"
#include "core/video_export.hpp"
#include "core/vmdayo.hpp"
#include "graphics/render_graph.hpp"
#include "graphics/resource.hpp"
#include "graphics/timestamp.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <latch>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {

template <typename T> void append(std::ofstream& output, T value) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

void appendText(std::ofstream& output, std::string_view text) {
    append(output, static_cast<std::int32_t>(text.size()));
    output.write(text.data(), static_cast<std::streamsize>(text.size()));
}

bool check(bool value, std::string_view message) {
    if (!value)
        std::cerr << "FAIL: " << message << '\n';
    return value;
}

bool checkVmdMotionImports(const std::filesystem::path& modelPath) {
    bool ok = true;
    const auto dancePath = std::filesystem::temp_directory_path() / "mikumikudesu-import-dance.vmd";
    const auto facialPath = std::filesystem::temp_directory_path() / "mikumikudesu-import-facial.vmd";
    dayo::core::VmdMotion dance;
    dance.modelName = "dance model";
    dance.bones.push_back({.name = "center", .frame = 0});
    dance.bones.push_back({.name = "center", .frame = 100, .translation = {10.0F, 0.0F, 0.0F}});
    dance.ik.push_back({0, true, {{"leg IK", false}}});
    dayo::core::VmdMotion facial;
    facial.modelName = "facial model";
    // Facial VMDs can also contain eye bones, as telephone_facial.vmd does.
    facial.bones.push_back({.name = "eyes", .frame = 0, .translation = {0.0F, 2.0F, 0.0F}});
    facial.morphs.push_back({"smile", 0, 0.75F});
    facial.morphs.push_back({"smile", 40, 1.0F});
    dayo::core::saveVmd(dancePath, dance);
    dayo::core::saveVmd(facialPath, facial);

    for (const bool facialFirst : {false, true}) {
        dayo::core::Scene scene;
        const auto target = scene.addModel(modelPath);
        const auto other = scene.addModel(modelPath);
        auto* instance = scene.model(target);
        instance->model->bones.resize(2);
        instance->model->bones[0].name = "center";
        instance->model->bones[1].name = "eyes";
        instance->model->morphs.resize(1);
        instance->model->morphs[0].name = "smile";
        instance->model->morphs[0].type = 1;
        instance->animator = std::make_unique<dayo::core::MmdAnimator>(*instance->model);
        scene.attachMotion(facialFirst ? facialPath : dancePath, target);
        const auto revision = scene.motionRevision();
        scene.attachMotion(facialFirst ? dancePath : facialPath, target);
        const auto* combined = scene.motion(target);
        ok &= check(combined != nullptr && combined->bones.size() == 3 && combined->morphs.size() == 2 &&
                        combined->ik.size() == 1,
                    "VMD file imports retain dance, eye bones, morphs and IK in either order");
        ok &= check(scene.timeline().duration == 100.0F && scene.motionRevision() > revision,
                    "partial VMD imports preserve dance duration and invalidate motion caches");
        ok &= check(scene.motion(other) == nullptr && scene.selectedModelId() == other,
                    "VMD import merges only into the explicitly targeted model");
        const auto animated = instance->animator->evaluate(100.0F, 0.0F, true);
        ok &= check(animated.bones.size() == 2 && std::abs(animated.bones[0].translation[0] - 10.0F) < 1e-3F &&
                        animated.bones[1].translation[1] == 2.0F && animated.morphWeights.size() == 1 &&
                        animated.morphWeights[0] == 1.0F,
                    "animator evaluates retained dance and imported facial keys together");

        scene.attachMotion(facialPath, target);
        combined = scene.motion(target);
        ok &= check(combined->bones.size() == 3 && combined->morphs.size() == 2,
                    "reimporting a VMD does not duplicate keys");
        auto corrected = facial;
        corrected.bones[0].translation[1] = 3.0F;
        corrected.morphs[0].weight = 0.5F;
        corrected.morphs.resize(1);
        dayo::core::saveVmd(facialPath, corrected);
        scene.attachMotion(facialPath, target);
        const auto correctedFrame = instance->animator->evaluate(0.0F, 0.0F, true);
        ok &= check(correctedFrame.bones.size() == 2 && correctedFrame.morphWeights.size() == 1 &&
                        correctedFrame.bones[1].translation[1] == 3.0F && correctedFrame.morphWeights[0] == 0.5F &&
                        scene.motion(target)->bones.size() == 3 && scene.motion(target)->morphs.size() == 2 &&
                        scene.motion(target)->lastFrame == 100,
                    "incoming keys win matching bone/morph frames while unrelated keys survive");
        dayo::core::saveVmd(facialPath, facial);

        dayo::core::VmdMotion camera;
        dayo::core::VmdCameraKey cameraKey;
        cameraKey.frame = 200;
        cameraKey.distance = -45.0F;
        camera.cameras.push_back(cameraKey);
        scene.importMotion(camera, target);
        ok &= check(scene.cameraMotion() != nullptr && scene.motion(target)->bones.size() == 3 &&
                        scene.timeline().duration == 200.0F,
                    "global camera import remains independent of combined model motion");

        const dayo::core::VmdMotion empty;
        ok &= check(scene.replaceMotion(empty, target) && scene.motion(target)->bones.empty() &&
                        scene.motion(target)->morphs.empty(),
                    "editor replacement can still clear all model motion keys");
        scene.attachMotion(dance, target);
        scene.attachMotion(facial, target);
        ok &= check(scene.motion(target)->bones.size() == 1 && scene.motion(target)->morphs.size() == 2,
                    "project snapshot attachment remains an exact replacement");
    }
    std::filesystem::remove(dancePath);
    std::filesystem::remove(facialPath);
    return ok;
}

bool checkImpulseMorphTimeStep() {
#if LIBMMD_HAS_BULLET
    dayo::core::PmxModel model;
    model.bones.resize(1);
    model.bones[0].name = "impulse bone";
    dayo::core::PmxRigidBody body;
    body.bone = 0;
    body.size = {0.5F, 0.5F, 0.5F};
    body.mass = 2.0F;
    body.mode = 1;
    model.rigidBodies.push_back(body);
    dayo::core::PmxMorph morph;
    morph.name = "impulse";
    morph.type = 10;
    dayo::core::PmxMorphOffset offset;
    offset.index = 0;
    offset.vector3 = {6.0F, 0.0F, 0.0F};
    morph.offsets.push_back(offset);
    model.morphs.push_back(morph);
    const std::array<mmd::MorphOverride, 1> overrides{{{.index = 0, .weight = 1.0F}}};
    for (const float delta : {0.0F, 1.0F / 30.0F, 1.0F / 60.0F, 1.0F / 120.0F}) {
        dayo::core::MmdPhysics physics(model);
        physics.setGravity({});
        physics.setFloorCollision(false);
        dayo::core::MmdAnimator animator(model);
        animator.setPhysics(&physics);
        static_cast<void>(animator.evaluate(0.0F, delta, false, overrides));
        // A single 6-unit impulse on a 2-unit mass gives velocity 3, including
        // a pose evaluation with no elapsed simulation time.
        if (!check(std::abs(physics.linearVelocity(0)[0] - 3.0F) < 1e-4F,
                   "PMX impulse morph applies the same momentum at every playback time step"))
            return false;
    }
#endif
    return true;
}

} // namespace

int main() {
    using dayo::core::AssetKind;
    bool ok = checkImpulseMorphTimeStep();
    {
        const dayo::core::PreviewNormalization normalization{{1.0F, 2.0F, 3.0F}, 2.0F};
        dayo::core::PmxVertex source;
        source.position = {4.0F, 5.0F, 6.0F};
        source.normal = {0.0F, 1.0F, 0.0F};
        source.uv = {0.25F, 0.75F};
        source.bones = {0, 1, -1, 3};
        source.weights = {0.6F, 0.4F, 0.0F, 0.0F};
        source.sdefC = {2.0F, 3.0F, 4.0F};
        source.sdefR0 = {3.0F, 4.0F, 5.0F};
        source.sdefR1 = {1.0F, 2.0F, 3.0F};
        source.weightType = mmd::PmxWeightType::sdef;
        source.edgeScale = 0.5F;
        const auto combined = dayo::app::makePreviewVertex(source, 2, 7, normalization, {11, 2}, true);
        const auto local = dayo::app::makePreviewVertex(source, 2, 0, normalization, {3, 1}, true);
        ok &= check(combined.bones[0] == 7 && combined.bones[1] == 8 && combined.bones[2] == -1 &&
                        combined.bones[3] == -1 && local.bones[0] == 0 && local.bones[1] == 1,
                    "combined Preview and native vertices retain their distinct bone index spaces");
        ok &= check(combined.sdefC[0] == 2.0F && combined.sdefHalfDelta[0] == 2.0F && combined.skinningType == 3 &&
                        combined.weights[1] == 0.4F && combined.edgeScale == 0.5F && combined.morphStart == 11 &&
                        combined.morphCount == 2 && local.morphStart == 3,
                    "shared GPU vertex conversion preserves normalized SDEF, weights and local morph ranges");
        const auto cpu = dayo::app::makePreviewVertex(source, 2, 7, normalization, {11, 2}, false);
        ok &= check(cpu.gpuSkinning == 0 && cpu.bones[0] == -1 && cpu.morphCount == 0 && cpu.position[2] == 6.0F &&
                        cpu.normal[1] == 1.0F && cpu.uv[1] == 0.75F,
                    "CPU-skinned vertices retain evaluated attributes without applying GPU deformation again");
        dayo::core::AnimatedModelFrame::BoneTransform bone;
        bone.rotation = {0.0F, 0.0F, 1.0F, 0.0F};
        bone.translation = {1.0F, 0.0F, 0.0F};
        const auto converted = dayo::app::makePreviewBone(bone, normalization);
        ok &= check(converted.rotation[2] == 1.0F && converted.translation[0] == -2.0F &&
                        converted.translation[1] == -8.0F && converted.translation[2] == 0.0F,
                    "bone conversion rotates around the model normalization center before scaling translation");
    }
    {
        const std::array priorities{2, -1, 2, 0};
        const auto order = dayo::core::stableMotionEvaluationOrder(priorities);
        ok &= check(order == std::vector<std::size_t>{1, 3, 0, 2},
                    "motion evaluation follows configured order and preserves ties");
    }
    {
        dayo::core::EffectGraph graph;
        dayo::core::EffectTexture volume;
        volume.name = "volume";
        volume.format = "R16_FLOAT";
        volume.view = "UAV";
        volume.size.base = "DEFAULT_RTSIZE";
        volume.size.depth = 16;
        volume.size.dimension = 3;
        volume.mipmap = true;
        graph.textures3D.push_back(volume);
        dayo::core::EffectBuffer buffer;
        buffer.name = "particles";
        buffer.filename = "particles.bin";
        buffer.type = "Particle";
        buffer.elementSize = 32;
        buffer.size.width = 2048;
        graph.buffers.push_back(buffer);
        dayo::core::EffectPass pass;
        pass.name = "clear";
        pass.type = dayo::core::EffectPassType::clear;
        pass.inputs.push_back({.name = "source", .clear = false, .clearValue = {}});
        pass.unorderedAccess.push_back({.name = "target", .clear = false, .clearValue = {}});
        pass.conditions = {"FRAME > 0"};
        pass.functionalKind = dayo::core::EffectFunctionalPassKind::clearUav;
        graph.passes.push_back(pass);
        graph.memos = {"SkyboxSampler"};
        graph.globalVarSize = 512;
        const auto snapshot = dayo::core::FxRuntimeInspector::snapshot(graph, 7);
        ok &= check(snapshot.passCount == 1 && snapshot.passes.front().resources.size() == 2 &&
                        snapshot.resources.size() == 2 && snapshot.resources[0].kind == "Texture3D" &&
                        snapshot.resources[0].depth == 16 && snapshot.resources[1].elementSize == 32 &&
                        snapshot.resources[1].filename == "particles.bin" &&
                        snapshot.passes.front().functionalKind == "clearUAV" &&
                        snapshot.passes.front().conditions.front() == "FRAME > 0" &&
                        snapshot.memos.front() == "SkyboxSampler" && snapshot.globalVarSize == 512,
                    "FX debug inventory keeps resource shape, pass accesses, conditions and host metadata");
    }
    {
        const auto ddsPath = std::filesystem::temp_directory_path() / "mikumikudesu-dds-budget-test.dds";
        dayo::test::writeDds(ddsPath, {.width = 11'000, .height = 11'000, .pixelFlags = 0x4, .fourCc = 0x35545844});
        const auto ddsMetadata = dayo::core::inspectImageMetadata(ddsPath);
        ok &= check(ddsMetadata.width == 11'000 && ddsMetadata.height == 11'000 &&
                        ddsMetadata.dimension == dayo::core::DdsDimension::twoD,
                    "DDS extent inspection reads dimensions without decoding an absent payload");
        bool rejectedDdsBudget = false;
        try {
            static_cast<void>(dayo::core::loadImageRgba8(ddsPath));
        } catch (const std::runtime_error&) {
            rejectedDdsBudget = true;
        }
        ok &= check(rejectedDdsBudget, "DDS rejects decoded plus payload allocation over budget");
        std::filesystem::remove(ddsPath);

        const auto bgraPath = std::filesystem::temp_directory_path() / "mikumikudesu-bgra-test.dds";
        const std::array<std::uint8_t, 4> pixel{30, 20, 10, 40};
        dayo::test::writeDds(bgraPath,
                             {.width = 1,
                              .height = 1,
                              .pixelFlags = 0x40,
                              .rgbBits = 32,
                              .redMask = 0x00FF0000,
                              .greenMask = 0x0000FF00,
                              .blueMask = 0x000000FF,
                              .alphaMask = 0xFF000000},
                             pixel);
        const auto bgra = dayo::core::loadImageRgba8(bgraPath);
        ok &= check(bgra.width == 1 && bgra.height == 1 && bgra.pixels == std::vector<std::uint8_t>{10, 20, 30, 40},
                    "uncompressed BGRA DDS reads directly into the output buffer");
        std::filesystem::remove(bgraPath);

        const auto volumePath = std::filesystem::temp_directory_path() / "mikumikudesu-volume-test.dds";
        const std::array<std::uint8_t, 20> volumePayload{255, 0,   0,   255, 0, 255, 0,   255, 0,   0,
                                                         255, 255, 255, 255, 0, 255, 255, 255, 255, 255};
        dayo::test::writeDds(volumePath,
                             {.width = 2,
                              .height = 1,
                              .depth = 2,
                              .mipLevels = 2,
                              .caps = 0x1000,
                              .caps2 = 0x200000,
                              .dxgiFormat = 28,
                              .dimension = 4,
                              .miscFlag = 0,
                              .arraySize = 1},
                             volumePayload);
        const auto volume = dayo::core::loadDdsImageRgba8(volumePath);
        ok &= check(volume.dimension == dayo::core::DdsDimension::threeD && volume.width == 2 && volume.height == 1 &&
                        volume.depth == 2 && volume.arrayLayers == 1 && volume.mipLevels == 2,
                    "DX10 DDS volume metadata retains depth and mip count");
        ok &= check(volume.subresource(0).pixels == std::vector<std::uint8_t>{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255,
                                                                              255, 255, 255, 0, 255} &&
                        volume.subresource(1).pixels == std::vector<std::uint8_t>{255, 255, 255, 255},
                    "DDS volume and each mip decode in layer-major subresource order");
        std::filesystem::remove(volumePath);

        const auto cubePath = std::filesystem::temp_directory_path() / "mikumikudesu-cube-test.dds";
        const std::array<std::uint8_t, 24> faces{1, 0, 0, 255, 2, 0, 0, 255, 3, 0, 0, 255,
                                                 4, 0, 0, 255, 5, 0, 0, 255, 6, 0, 0, 255};
        dayo::test::writeDds(cubePath,
                             {.width = 1,
                              .height = 1,
                              .depth = 1,
                              .mipLevels = 1,
                              .caps = 0x1000,
                              .caps2 = 0,
                              .dxgiFormat = 28,
                              .dimension = 3,
                              .miscFlag = 0x4,
                              .arraySize = 1},
                             faces);
        const auto cube = dayo::core::loadDdsImageRgba8(cubePath);
        ok &= check(cube.dimension == dayo::core::DdsDimension::cube && cube.arrayLayers == 6 &&
                        cube.subresource(0, 5).pixels == std::vector<std::uint8_t>{6, 0, 0, 255},
                    "DX10 DDS cubemaps expose their six faces as array layers");
        std::filesystem::remove(cubePath);

        struct TypedFormatCase {
            std::uint32_t dxgi;
            std::string_view name;
            dayo::graphics::PixelFormat pixelFormat;
            std::size_t payloadBytes;
            std::size_t decodedBytes;
        };
        constexpr auto typedFormats = std::to_array<TypedFormatCase>({
            {61, "R8_UNORM", dayo::graphics::PixelFormat::r8Unorm, 1, 1},
            {54, "R16_FLOAT", dayo::graphics::PixelFormat::r16Float, 2, 2},
            {34, "R16G16_FLOAT", dayo::graphics::PixelFormat::r16g16Float, 4, 4},
            {41, "R32_FLOAT", dayo::graphics::PixelFormat::r32Float, 4, 4},
            {16, "R32G32_FLOAT", dayo::graphics::PixelFormat::r32g32Float, 8, 8},
            {17, "R32G32_UINT", dayo::graphics::PixelFormat::r32g32Uint, 8, 8},
            {28, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 4, 4},
            {29, "R8G8B8A8_SRGB", dayo::graphics::PixelFormat::rgba8Srgb, 4, 4},
            {10, "R16G16B16A16_FLOAT", dayo::graphics::PixelFormat::rgba16Float, 8, 8},
            {2, "R32G32B32A32_FLOAT", dayo::graphics::PixelFormat::rgba32Float, 16, 16},
            {62, "R8_UINT", dayo::graphics::PixelFormat::r8Uint, 1, 1},
            {63, "R8_SNORM", dayo::graphics::PixelFormat::r8Snorm, 1, 1},
            {64, "R8_SINT", dayo::graphics::PixelFormat::r8Sint, 1, 1},
            {50, "R8G8_UINT", dayo::graphics::PixelFormat::r8g8Uint, 2, 2},
            {51, "R8G8_SNORM", dayo::graphics::PixelFormat::r8g8Snorm, 2, 2},
            {52, "R8G8_SINT", dayo::graphics::PixelFormat::r8g8Sint, 2, 2},
            {30, "R8G8B8A8_UINT", dayo::graphics::PixelFormat::rgba8Uint, 4, 4},
            {31, "R8G8B8A8_SNORM", dayo::graphics::PixelFormat::rgba8Snorm, 4, 4},
            {32, "R8G8B8A8_SINT", dayo::graphics::PixelFormat::rgba8Sint, 4, 4},
            {57, "R16_UINT", dayo::graphics::PixelFormat::r16Uint, 2, 2},
            {58, "R16_SNORM", dayo::graphics::PixelFormat::r16Snorm, 2, 2},
            {59, "R16_SINT", dayo::graphics::PixelFormat::r16Sint, 2, 2},
            {36, "R16G16_UINT", dayo::graphics::PixelFormat::r16g16Uint, 4, 4},
            {37, "R16G16_SNORM", dayo::graphics::PixelFormat::r16g16Snorm, 4, 4},
            {38, "R16G16_SINT", dayo::graphics::PixelFormat::r16g16Sint, 4, 4},
            {12, "R16G16B16A16_UINT", dayo::graphics::PixelFormat::rgba16Uint, 8, 8},
            {13, "R16G16B16A16_SNORM", dayo::graphics::PixelFormat::rgba16Snorm, 8, 8},
            {14, "R16G16B16A16_SINT", dayo::graphics::PixelFormat::rgba16Sint, 8, 8},
            {42, "R32_UINT", dayo::graphics::PixelFormat::r32Uint, 4, 4},
            {43, "R32_SINT", dayo::graphics::PixelFormat::r32Sint, 4, 4},
            {18, "R32G32_SINT", dayo::graphics::PixelFormat::r32g32Sint, 8, 8},
            {3, "R32G32B32A32_UINT", dayo::graphics::PixelFormat::rgba32Uint, 16, 16},
            {4, "R32G32B32A32_SINT", dayo::graphics::PixelFormat::rgba32Sint, 16, 16},
            {49, "R8G8_UNORM", dayo::graphics::PixelFormat::r8g8Unorm, 2, 2},
            {56, "R16_UNORM", dayo::graphics::PixelFormat::r16Unorm, 2, 2},
            {35, "R16G16_UNORM", dayo::graphics::PixelFormat::r16g16Unorm, 4, 4},
            {11, "R16G16B16A16_UNORM", dayo::graphics::PixelFormat::rgba16Unorm, 8, 8},
            {71, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 8, 4},
            {72, "R8G8B8A8_SRGB", dayo::graphics::PixelFormat::rgba8Srgb, 8, 4},
            {74, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 16, 4},
            {75, "R8G8B8A8_SRGB", dayo::graphics::PixelFormat::rgba8Srgb, 16, 4},
            {77, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 16, 4},
            {78, "R8G8B8A8_SRGB", dayo::graphics::PixelFormat::rgba8Srgb, 16, 4},
            {80, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 8, 4},
            {81, "R32_FLOAT", dayo::graphics::PixelFormat::r32Float, 8, 4},
            {83, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 16, 4},
            {84, "R32G32_FLOAT", dayo::graphics::PixelFormat::r32g32Float, 16, 8},
            {87, "R8G8B8A8_UNORM", dayo::graphics::PixelFormat::rgba8Unorm, 4, 4},
            {91, "R8G8B8A8_SRGB", dayo::graphics::PixelFormat::rgba8Srgb, 4, 4},
        });
        const auto typedPath = std::filesystem::temp_directory_path() / "mikumikudesu-typed-dxgi-test.dds";
        for (const auto& format : typedFormats) {
            const std::vector<std::uint8_t> payload(format.payloadBytes, 0);
            dayo::test::writeDds(
                typedPath,
                {.width = 1, .height = 1, .pixelFlags = 4, .dxgiFormat = format.dxgi, .dimension = 3, .arraySize = 1},
                payload);
            try {
                const auto decoded = dayo::core::loadTextureImage(typedPath);
                ok &= check(decoded.format == format.name &&
                                dayo::graphics::parsePixelFormat(decoded.format) == format.pixelFormat &&
                                decoded.subresource(0).pixels.size() == format.decodedBytes,
                            "DXGI texture decodes to its typed Vulkan format and payload size");
            } catch (const std::exception& exception) {
                std::cerr << "DXGI format " << format.dxgi << " failed to decode: " << exception.what() << '\n';
                ok = false;
            }
        }
        struct LegacyFormatCase {
            std::uint32_t code;
            std::string_view name;
            dayo::graphics::PixelFormat pixelFormat;
            std::size_t payloadBytes;
            std::size_t decodedBytes;
        };
        constexpr auto legacyFormats = std::to_array<LegacyFormatCase>({
            {111, "R16_FLOAT", dayo::graphics::PixelFormat::r16Float, 2, 2},
            {112, "R16G16_FLOAT", dayo::graphics::PixelFormat::r16g16Float, 4, 4},
            {113, "R16G16B16A16_FLOAT", dayo::graphics::PixelFormat::rgba16Float, 8, 8},
            {114, "R32_FLOAT", dayo::graphics::PixelFormat::r32Float, 4, 4},
            {115, "R32G32_FLOAT", dayo::graphics::PixelFormat::r32g32Float, 8, 8},
            {116, "R32G32B32A32_FLOAT", dayo::graphics::PixelFormat::rgba32Float, 16, 16},
            {0x53344342, "R32_FLOAT", dayo::graphics::PixelFormat::r32Float, 8, 4},        // BC4S
            {0x53354342, "R32G32_FLOAT", dayo::graphics::PixelFormat::r32g32Float, 16, 8}, // BC5S
        });
        for (const auto& format : legacyFormats) {
            const std::vector<std::uint8_t> payload(format.payloadBytes, 0);
            dayo::test::writeDds(typedPath, {.width = 1, .height = 1, .pixelFlags = 4, .fourCc = format.code}, payload);
            try {
                const auto decoded = dayo::core::loadTextureImage(typedPath);
                ok &= check(decoded.format == format.name &&
                                dayo::graphics::parsePixelFormat(decoded.format) == format.pixelFormat &&
                                decoded.subresource(0).pixels.size() == format.decodedBytes,
                            "legacy typed DDS and signed BC formats retain scalar type and decoded size");
            } catch (const std::exception& exception) {
                std::cerr << "legacy DDS format " << format.code << " failed to decode: " << exception.what() << '\n';
                ok = false;
            }
        }
        std::filesystem::remove(typedPath);

        const auto pngPath = std::filesystem::temp_directory_path() / "mikumikudesu-stbi-budget-test.png";
        const auto putBe32 = [](std::ofstream& output, std::uint32_t value) {
            const std::array<std::uint8_t, 4> bytes{
                static_cast<std::uint8_t>(value >> 24U), static_cast<std::uint8_t>(value >> 16U),
                static_cast<std::uint8_t>(value >> 8U), static_cast<std::uint8_t>(value)};
            output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        };
        {
            std::ofstream output(pngPath, std::ios::binary | std::ios::trunc);
            output.write("\x89PNG\r\n\x1a\n", 8);
            putBe32(output, 13);
            output.write("IHDR", 4);
            putBe32(output, 9'000);
            putBe32(output, 9'000);
            output.put('\x08');
            output.put('\x06');
            output.put('\x00');
            output.put('\x00');
            output.put('\x00');
            putBe32(output, 0);
            putBe32(output, 0);
            output.write("IDAT", 4);
        }
        const auto originalPngTime = std::filesystem::last_write_time(pngPath);
        const auto pngMetadata = dayo::core::inspectImageMetadata(pngPath);
        ok &= check(pngMetadata.width == 9'000 && pngMetadata.height == 9'000,
                    "raster metadata inspection reads dimensions without decoding image pixels");
        bool rejectedStbiBudget = false;
        try {
            static_cast<void>(dayo::core::loadImageRgba8(pngPath));
        } catch (const std::runtime_error&) {
            rejectedStbiBudget = true;
        }
        ok &= check(rejectedStbiBudget, "stb_image rejects decoded allocation over budget before decode");
        {
            std::ofstream output(pngPath, std::ios::binary | std::ios::trunc);
            output.write("\x89PNG\r\n\x1a\n", 8);
            putBe32(output, 13);
            output.write("IHDR", 4);
            putBe32(output, 2'000);
            putBe32(output, 9'000);
            output.put('\x08');
            output.put('\x06');
            output.put('\x00');
            output.put('\x00');
            output.put('\x00');
            putBe32(output, 0);
            putBe32(output, 0);
            output.write("IDAT", 4);
        }
        std::filesystem::last_write_time(pngPath, originalPngTime + std::chrono::seconds(2));
        const auto changedPngMetadata = dayo::core::inspectImageMetadata(pngPath);
        ok &= check(changedPngMetadata.width == 2'000 && changedPngMetadata.height == 9'000,
                    "image metadata cache invalidates when the source modification time changes");
        std::filesystem::remove(pngPath);
    }
    {
        const auto path = std::filesystem::temp_directory_path() / "mikumikudesu-vpd-test.vpd";
        const auto writeVpd = [&](std::string_view source) {
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            const auto encoded = dayo::core::encodeCp932(source);
            output.write(encoded.data(), static_cast<std::streamsize>(encoded.size()));
        };
        writeVpd("Vocaloid Pose Data file\r\n"
                 "1.0\r\n"
                 "model.pmd;\r\n"
                 "2;\r\n"
                 "Bone0{センター\r\n"
                 "1.0, 2.0, 3.0;\r\n"
                 "0.0, 0.1, 0.2, 0.9;\r\n"
                 "}\r\n"
                 "Bone1{右腕\r\n"
                 "-1.0, -2.0, -3.0;\r\n"
                 "0.3, 0.4, 0.5, 0.6;\r\n"
                 "}\r\n");
        const auto pose = dayo::core::loadVpd(path);
        ok &=
            check(pose.bones.size() == 2 && pose.bones[0].name == "センター" && pose.bones[0].translation[2] == 3.0F &&
                      pose.bones[1].name == "右腕" && pose.bones[1].rotation[3] == 0.6F,
                  "standard CP932 VPD with CRLF and multiple bones");

        writeVpd("Vocaloid Pose Data file\nBone0{center\n0.0, 0.0, 0.0;\n0.0, 0.0, 0.0, 1.0;\n");
        bool rejectedMissingBrace = false;
        try {
            static_cast<void>(dayo::core::loadVpd(path));
        } catch (const std::runtime_error&) {
            rejectedMissingBrace = true;
        }
        ok &= check(rejectedMissingBrace, "VPD rejects a missing closing brace");

        writeVpd("Vocaloid Pose Data file\nBone0{center\n0.0, 0.0;\n0.0, 0.0, 0.0, 1.0;\n}\n");
        bool rejectedShortVector = false;
        try {
            static_cast<void>(dayo::core::loadVpd(path));
        } catch (const std::runtime_error&) {
            rejectedShortVector = true;
        }
        ok &= check(rejectedShortVector, "VPD rejects a short vector");
        std::filesystem::remove(path);
    }
    ok &= check(dayo::core::classifyAsset("Miku.PMX") == AssetKind::pmx, "PMX extension");
    ok &= check(dayo::core::classifyAsset("motion.vmd") == AssetKind::vmd, "VMD extension");
    ok &= check(dayo::core::classifyAsset("sound.M4A") == AssetKind::audio, "audio extension");
    ok &= check(dayo::core::classifyAsset("movie.webm") == AssetKind::video, "video extension");
    {
        const auto directory = std::filesystem::temp_directory_path() / "mikumikudesu-associated-effect-test";
        std::filesystem::create_directories(directory);
        const auto model = directory / "Avatar.PMX";
        const auto effect = directory / "avatar.FxDayo";
        const auto unrelated = directory / "Other.fxdayo";
        std::ofstream(effect).put('\n');
        std::ofstream(unrelated).put('\n');
        const auto found = dayo::core::findAssociatedEffect(model);
        ok &= check(found.has_value() && found->filename() == effect.filename(),
                    "PMX discovers a same-stem effect case-insensitively");
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }
    {
        dayo::core::MotionDocument document;
        document.bones.push_back({.name = "arm", .frame = 5});
        document.morphs.push_back({"smile", 10, 0.75F});
        const std::vector<dayo::core::MotionKeyRef> selected{
            {dayo::core::MotionTrack::bone, 0},
            {dayo::core::MotionTrack::morph, 0},
        };
        const auto clipboard = dayo::core::MotionEditor::copy(document, selected);
        const auto pasted = dayo::core::MotionEditor::paste(document, clipboard, 20);
        ok &= check(pasted.size() == 2 && document.bones.size() == 2 && document.morphs.size() == 2 &&
                        document.bones.back().frame == 20 && document.morphs.back().frame == 25,
                    "motion editor copies and offsets mixed tracks");
        dayo::core::MotionEditor::move(document, {{dayo::core::MotionTrack::bone, 0}}, -20);
        ok &= check(document.bones.front().frame == 0, "motion editor clamps moved keys at frame zero");
        dayo::core::MotionEditor::erase(document, {{dayo::core::MotionTrack::morph, 0}});
        ok &= check(document.morphs.size() == 1, "motion editor deletes selected keys");
    }
    {
        dayo::core::VmdMotion cameraMotion;
        dayo::core::VmdCameraKey first;
        first.frame = 0;
        first.distance = -4.0F;
        first.viewAngle = 30;
        dayo::core::VmdCameraKey second;
        second.frame = 10;
        second.distance = -8.0F;
        second.position = {2.0F, 4.0F, 6.0F};
        second.viewAngle = 50;
        for (std::size_t channel = 0; channel < 6; ++channel) {
            second.interpolation[channel * 4] = 20;
            second.interpolation[channel * 4 + 1] = 107;
            second.interpolation[channel * 4 + 2] = 20;
            second.interpolation[channel * 4 + 3] = 107;
        }
        cameraMotion.cameras = {first, second};
        const auto camera = dayo::core::evaluateCamera(cameraMotion, 5.0F);
        ok &= check(std::abs(camera.distance + 6.0F) < 0.001F && std::abs(camera.position[1] - 2.0F) < 0.001F &&
                        std::abs(camera.viewAngle - 40.0F) < 0.001F,
                    "VMD camera interpolation");
        ok &= check(std::abs(dayo::core::catmullRom(0.0F, 1.0F, 2.0F, 3.0F, 0.5F) - 1.5F) < 0.001F,
                    "Catmull-Rom interpolation");
        cameraMotion.interpolation = dayo::core::InterpolationMode::catmullRom;
        const auto catmull = dayo::core::evaluateCamera(cameraMotion, 5.0F);
        ok &= check(std::isfinite(catmull.distance), "Catmull-Rom camera evaluation");
        cameraMotion.interpolation = dayo::core::InterpolationMode::bezier;
        cameraMotion.cameras[1].frame = 1;
        ok &= check(std::abs(dayo::core::evaluateCamera(cameraMotion, 0.5F).distance + 6.0F) < 0.001F,
                    "adjacent camera keys interpolate subframes");
    }
    {
        const auto path = std::filesystem::temp_directory_path() / "mikumikudesu-bezier-test.vmd";
        {
            std::ofstream output(path, std::ios::binary);
            std::array<char, 30> header{};
            std::string_view signature = "Vocaloid Motion Data 0002";
            std::copy(signature.begin(), signature.end(), header.begin());
            output.write(header.data(), header.size());
            const std::array<char, 20> modelName{};
            output.write(modelName.data(), modelName.size());
            append(output, std::uint32_t{2});
            for (int physics = 0; physics < 2; ++physics) {
                const std::array<char, 15> name{'b'};
                output.write(name.data(), name.size());
                append(output, std::uint32_t{0});
                for (int i = 0; i < 7; ++i)
                    append(output, i == 6 ? 1.0F : 0.0F);
                std::array<std::uint8_t, 64> raw{};
                for (std::size_t axis = 0; axis < 4; ++axis)
                    for (std::size_t point = 0; point < 4; ++point)
                        raw[axis * 16 + point * 4] = static_cast<std::uint8_t>(20 + axis + point * 25);
                raw[2] = physics == 0 ? 99 : 0;
                raw[3] = physics == 0 ? 15 : 0;
                output.write(reinterpret_cast<const char*>(raw.data()), raw.size());
            }
            append(output, std::uint32_t{0});
        }
        const auto motion = dayo::core::loadVmd(path);
        ok &= check(!motion.bones[0].physics && motion.bones[1].physics, "VMD physics flag import");
        for (const auto& key : motion.bones)
            for (std::size_t axis = 0; axis < 4; ++axis)
                for (std::size_t point = 0; point < 4; ++point)
                    ok &= check(key.interpolation[axis + point * 4] == 20 + axis + point * 25,
                                "VMD shifted Bezier copies normalize into canonical channels");
        dayo::core::saveVmd(path, motion);
        const auto roundTrip = dayo::core::loadVmd(path);
        ok &= check(roundTrip.bones[0].interpolation == motion.bones[0].interpolation && !roundTrip.bones[0].physics &&
                        roundTrip.bones[1].physics,
                    "VMD export reconstructs shifted copies and physics flags");
        std::filesystem::remove(path);
    }
    try {
        const auto projectPath = std::filesystem::temp_directory_path() / "mikumikudesu-project-test.dayo";
        dayo::core::DayoProject project;
        project.renderer = "subayai";
        project.frame = 42.5F;
        project.playing = false;
        project.editor.samplesPerFrame = 32;
        project.editor.motionBlur = true;
        project.editor.outputWidth = 2560;
        project.editor.outputHeight = 1440;
        project.editor.animationSpeed = 1.5F;
        project.editor.skyboxFile = std::filesystem::absolute("environment.dds");
        project.editor.floorCollision = false;
        project.editor.animationStart = 3;
        project.editor.animationEnd = 240;
        project.editor.animationRepeat = true;
        project.editor.wavFile = std::filesystem::absolute("music.wav");
        project.editor.wavVolume = 0.65F;
        project.editor.wavOffset = 1.25;
        project.editor.recordStart = 4;
        project.editor.recordEnd = 12;
        project.editor.outputFile = std::filesystem::absolute("movie.mp4");
        project.editor.movieFile = std::filesystem::absolute("background.mp4");
        project.editor.totalEditTime = 123456U;
        project.editor.startFromFrame = true;
        project.editor.moveFrameToStopped = true;
        project.editor.physicsMode = 0;
        project.editor.interleave = 2;
        project.editor.accumulate = false;
        project.editor.alwaysSolve = true;
        project.editor.screenBMPMode = 2;
        project.editor.backgroundMode = 3;
        project.editor.backgroundTransparent = true;
        project.editor.denoiserEnabled = true;
        project.editor.syncCamera = true;
        project.editor.showRigidBodies = true;
        project.editor.showInfo = false;
        project.editor.freeCamera = true;
        project.upstreamDocumentJson =
            R"({"rootFuture":7,"MikuMikuDayo":{"futureField":{"keep":42},"editor":{"futureSetting":"keep"},"models":[{"futureModel":"keep"}],"fxinfo":[{"id":1,"filename":"effect.fxdayo","futureEffect":"keep"}]}})";
        project.embeddedVmdayo = {0x56, 0x4D, 0x44, 0x01};
        project.assets.emplace_back("pmx", std::filesystem::absolute("model.pmx"));
        project.assets.emplace_back("vmd", std::filesystem::absolute("motion.vmd"));
        dayo::core::ProjectAsset effect{"effect", std::filesystem::absolute("effect.fxdayo")};
        effect.ownerModelIndex = 0;
        effect.upstreamId = 1;
        effect.materialSourceFiles = {{"material-0.txt"}};
        project.assets.push_back(effect);
        dayo::core::ProjectModelState modelState;
        modelState.bones = {"root", "head"};
        modelState.morphs = {"smile"};
        modelState.materials = {"skin"};
        modelState.materialAnnotations = {"skin.mat"};
        modelState.motionOrder = 5;
        modelState.cloneCount = 3;
        project.models.push_back(modelState);
        modelState.instanceId = "first-instance";
        project.models[0].instanceId = modelState.instanceId;
        project.assets[0].modelInstanceId = modelState.instanceId;
        dayo::core::saveProject(projectPath, project);
        const auto loaded = dayo::core::loadProject(projectPath);
        ok &= check(loaded.renderer == "subayai" && loaded.frame == 42.5F && !loaded.playing,
                    ".dayo project settings round trip");
        ok &= check(loaded.assets.size() == 5 && loaded.assets[0].path.is_absolute() &&
                        loaded.assets[2].ownerModelIndex == 0 && loaded.assets[2].upstreamId == 1 &&
                        loaded.assets[2].materialSourceFiles == effect.materialSourceFiles,
                    ".dayo effect owner and MatDesc source round trip");
        ok &= check(loaded.models.size() == 1 && loaded.models[0].bones == modelState.bones &&
                        loaded.models[0].materialAnnotations == modelState.materialAnnotations &&
                        loaded.models[0].cloneCount == 3 && loaded.models[0].instanceId == "first-instance" &&
                        loaded.assets[0].modelInstanceId == "first-instance" && loaded.editor.samplesPerFrame == 32 &&
                        loaded.editor.motionBlur && loaded.editor.outputWidth == 2560 &&
                        loaded.editor.animationSpeed == 1.5F,
                    ".dayo model order/material metadata and editor output settings round trip");
        ok &= check(
            loaded.editor.skyboxFile.filename() == "environment.dds" && !loaded.editor.floorCollision &&
                loaded.editor.animationStart == 3 && loaded.editor.animationEnd == 240 &&
                loaded.editor.animationRepeat && loaded.editor.wavFile.filename() == "music.wav" &&
                loaded.editor.wavVolume == 0.65F && loaded.editor.wavOffset == 1.25 && loaded.editor.recordStart == 4 &&
                loaded.editor.recordEnd == 12 && loaded.editor.outputFile.filename() == "movie.mp4" &&
                loaded.editor.movieFile.filename() == "background.mp4" && loaded.editor.totalEditTime == 123456U &&
                loaded.editor.startFromFrame && loaded.editor.moveFrameToStopped && loaded.editor.physicsMode == 0 &&
                loaded.editor.interleave == 2 && !loaded.editor.accumulate && loaded.editor.alwaysSolve &&
                loaded.editor.screenBMPMode == 2 && loaded.editor.backgroundMode == 3 &&
                loaded.editor.backgroundTransparent && loaded.editor.denoiserEnabled && loaded.editor.syncCamera &&
                loaded.editor.showRigidBodies && !loaded.editor.showInfo && loaded.editor.freeCamera,
            ".dayo MikuMikuDayo 1.30 editor settings round trip");
        ok &= check(loaded.version == 3, ".dayo v3 writer");
        ok &= check(loaded.embeddedVmdayo == project.embeddedVmdayo, ".dayo embedded VMdayo payload");
        project.embeddedVmdayo.clear();
        project.embeddedMotion.emplace();
        project.embeddedMotion->modelName = "Miku";
        project.embeddedMotion->morphs.push_back({"smile", 24, 1.0F});
        {
            auto duplicates = project;
            duplicates.assets.insert(duplicates.assets.begin() + 1, duplicates.assets[0]);
            duplicates.assets[1].modelInstanceId = "second-instance";
            auto second = duplicates.models[0];
            second.instanceId = "second-instance";
            second.cloneCount = 7;
            second.source = duplicates.assets[0].path;
            duplicates.models[0].source = second.source;
            duplicates.models.insert(duplicates.models.begin(), second);
            // Metadata is [second, first], asset loading order is [first, second].
            duplicates.renderSettings.dof.modelIndex = 0;
            const auto duplicatePath = projectPath.parent_path() / "duplicate-instances.dayo";
            dayo::core::saveProject(duplicatePath, duplicates);
            const auto restored = dayo::core::loadProject(duplicatePath);
            ok &= check(restored.models.size() == 2 && restored.models[0].instanceId == "first-instance" &&
                            restored.models[1].instanceId == "second-instance" && restored.models[1].cloneCount == 7 &&
                            restored.renderSettings.dof.modelIndex == 1 &&
                            restored.assets[1].modelInstanceId == "second-instance" &&
                            restored.assets[3].ownerModelIndex == 1,
                        "duplicate PMX identity, settings and focus survive reordered metadata save/load");
            std::filesystem::remove(duplicatePath);
        }
        dayo::core::saveProject(projectPath, project);
        const auto editableProject = dayo::core::loadProject(projectPath);
        ok &= check(editableProject.embeddedMotion && editableProject.embeddedMotion->morphs.size() == 1 &&
                        editableProject.embeddedMotion->morphs[0].frame == 24,
                    ".dayo v3 editable VMdayo motion round trip");
        ok &= check(editableProject.embeddedMotions.size() == 2 &&
                        editableProject.embeddedMotions[0].modelName == "Camera/Light",
                    ".dayo v3 camera and model subsets round trip");
        {
            std::ifstream saved(projectPath, std::ios::binary);
            const std::string contents((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
            ok &= check(contents.find("\"MikuMikuDayo\"") != std::string::npos &&
                            contents.find("\"cereal_class_version\": 3") != std::string::npos,
                        "official .dayo v3 JSON header");
            ok &= check(contents.find("\"dayoVer\": 141") != std::string::npos, "MikuMikuDayo 1.41 writer version");
            ok &= check(contents.find("\"futureField\"") != std::string::npos,
                        "unknown upstream root field survives save");
            ok &= check(contents.find("\"futureSetting\"") != std::string::npos,
                        "unknown upstream editor field survives save");
            ok &= check(contents.find("\"futureModel\"") != std::string::npos,
                        "unknown upstream model field survives save");
            ok &= check(contents.find("\"futureEffect\"") != std::string::npos,
                        "unknown upstream effect field survives save");
        }
        {
            std::ofstream legacy(projectPath, std::ios::binary | std::ios::trunc);
            legacy << "[MikuMikuDayo]\n"
                      "{\"MikuMikuDayo\":{\"ver\":1,\"assetPath\":\".\","
                      "\"editor\":{\"frame\":12,\"motionOrder\":[0]},"
                      "\"models\":[{\"id\":7,\"filename\":\"legacy.pmx\",\"bones\":[\"Bone\"],"
                      "\"morphs\":[\"smile\"],\"materials\":[\"skin\"]}],"
                      "\"fxinfo\":[{\"id\":7,\"filename\":\"fx.fxdayo\","
                      "\"mdb\":{\"sourceFiles\":[[\"skin.mat\"]]}}]}}\n[BinaryDayo]\n";
            for (int section = 0; section < 7; ++section)
                append(legacy, std::int32_t{0});
            append(legacy, std::int32_t{1});
            appendText(legacy, "Bone");
            append(legacy, std::int32_t{7});
            const std::array<float, 3> translation{1.0F, 2.0F, 3.0F};
            const std::array<float, 4> rotation{0.0F, 0.0F, 0.0F, 1.0F};
            const std::array<std::uint8_t, 16> interpolation{};
            legacy.write(reinterpret_cast<const char*>(translation.data()), sizeof(translation));
            legacy.write(reinterpret_cast<const char*>(rotation.data()), sizeof(rotation));
            legacy.write(reinterpret_cast<const char*>(interpolation.data()), sizeof(interpolation));
            append(legacy, std::uint8_t{1});
            for (int section = 0; section < 6; ++section)
                append(legacy, std::int32_t{0});
        }
        const auto legacy = dayo::core::loadProject(projectPath);
        ok &= check(legacy.frame == 12.0F && legacy.assets.size() == 2 && legacy.embeddedMotion &&
                        legacy.embeddedMotion->bones.size() == 1 && legacy.embeddedMotion->bones[0].frame == 7,
                    "legacy .dayo binary keyframe import");
        ok &= check(legacy.models.size() == 1 && legacy.models[0].bones == std::vector<std::string>{"Bone"} &&
                        legacy.models[0].motionOrder == 0 && legacy.assets.size() == 2 &&
                        legacy.assets[1].ownerModelIndex == 0 &&
                        legacy.assets[1].materialSourceFiles == std::vector<std::vector<std::string>>{{"skin.mat"}},
                    "legacy .dayo order, model, and FX MatDesc metadata import");
        if (legacy.embeddedMotion) {
            dayo::core::Scene embeddedScene;
            embeddedScene.attachMotion(*legacy.embeddedMotion);
            ok &= check(embeddedScene.timeline().duration == 7.0F,
                        "embedded .dayo motion attachment updates timeline duration");
        }
        {
            std::ofstream combined(projectPath, std::ios::binary | std::ios::trunc);
            combined << "[MikuMikuDayo]\n"
                        "{\"MikuMikuDayo\":{\"ver\":3,\"assetPath\":\".\","
                        "\"editor\":{\"frame\":18,\"samplesPerFrame\":7,\"motionOrder\":[0],"
                        "\"animationStart\":2,\"animationEnd\":90,\"animationRepeat\":true,"
                        "\"floorCollision\":false,\"wavVolume\":0.5,\"wavOffset\":1.5,"
                        "\"recordStart\":3,\"recordEnd\":100,\"physicsMode\":0,\"interleave\":4,"
                        "\"accumulate\":false,\"alwaysSolve\":true,\"screenBMPMode\":2,"
                        "\"backgroundMode\":3,\"backgroundTransparent\":true,\"denoiserEnabled\":true,"
                        "\"syncCamera\":true,\"showRigidBodies\":true,\"showInfo\":false,\"freeCamera\":true},"
                        "\"models\":[{\"id\":42,\"filename\":\"merged.pmx\","
                        "\"bones\":[\"root\"],\"morphs\":[\"smile\"],\"materials\":[\"skin\"]}],"
                        "\"fxinfo\":[{\"id\":42,\"filename\":\"deform.fxdayo\","
                        "\"mdb\":{\"sourceFiles\":[[\"skin.mat\"]]}}]},"
                        "\"mikumikudesu\":{\"version\":3,\"renderer\":\"bdpt\","
                        "\"assets\":[],\"modelState\":[],"
                        "\"editorState\":{\"outputWidth\":1234}}}\n[BinaryDayo]\n";
        }
        const auto combined = dayo::core::loadProject(projectPath);
        ok &= check(combined.renderer == "bdpt" && combined.frame == 18.0F && combined.editor.samplesPerFrame == 7 &&
                        combined.editor.outputWidth == 1234 && combined.models.size() == 1 &&
                        combined.models[0].upstreamId == 42 && combined.models[0].source.filename() == "merged.pmx" &&
                        combined.assets.size() == 2 && combined.assets[1].ownerModelIndex == 0 &&
                        combined.assets[1].upstreamId == 42 && combined.editor.animationStart == 2 &&
                        combined.editor.animationEnd == 90 && combined.editor.animationRepeat &&
                        !combined.editor.floorCollision && combined.editor.wavVolume == 0.5F &&
                        combined.editor.wavOffset == 1.5 && combined.editor.recordStart == 3 &&
                        combined.editor.recordEnd == 100 && combined.editor.physicsMode == 0 &&
                        combined.editor.interleave == 4 && !combined.editor.accumulate && combined.editor.alwaysSolve &&
                        combined.editor.screenBMPMode == 2 && combined.editor.backgroundMode == 3 &&
                        combined.editor.backgroundTransparent && combined.editor.denoiserEnabled &&
                        combined.editor.syncCamera && combined.editor.showRigidBodies && !combined.editor.showInfo &&
                        combined.editor.freeCamera,
                    ".dayo native extension merges upstream state instead of hiding it");
        dayo::core::saveProject(projectPath, combined);
        const auto combinedRoundTrip = dayo::core::loadProject(projectPath);
        ok &= check(combinedRoundTrip.models.size() == 1 && combinedRoundTrip.models[0].upstreamId == 42 &&
                        combinedRoundTrip.assets.size() == 2 && combinedRoundTrip.assets[1].ownerModelIndex == 0 &&
                        combinedRoundTrip.assets[1].materialSourceFiles ==
                            std::vector<std::vector<std::string>>{{"skin.mat"}},
                    ".dayo combined model IDs and MatDesc backup round trip");
        std::error_code projectError;
        std::filesystem::remove(projectPath, projectError);
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: project: " << exception.what() << '\n';
        ok = false;
    }

    try {
        const auto vmdayoPath = std::filesystem::temp_directory_path() / "mikumikudesu-motion.vmdayo";
        dayo::core::VmdayoDocument document;
        document.modelName = "Miku";
        document.modelDictionary.emplace(7, "Parent Model");
        document.metadata.emplace("author", "mikumikudesu");
        document.motion.interpolation = dayo::core::InterpolationMode::catmullRom;
        dayo::core::VmdBoneKey physicsBone;
        physicsBone.name = "arm";
        physicsBone.frame = 9;
        physicsBone.physics = false;
        physicsBone.methods = {1, 0, 1, 0};
        document.motion.bones.push_back(physicsBone);
        document.motion.morphs.push_back({"smile", 10, 0.75F});
        dayo::core::VmdCameraKey cameraKey;
        cameraKey.frame = 12;
        cameraKey.distance = -30.0F;
        cameraKey.viewAngle = 45;
        cameraKey.parentModel = 2;
        cameraKey.parentBone = 7;
        cameraKey.parentBoneName = "head";
        cameraKey.methods = {1, 0, 1, 0, 1, 0};
        // Internal VMD order is [x1, x2, y1, y2] per channel.
        for (std::size_t channel = 0; channel < 6; ++channel) {
            const auto start = channel * 4;
            cameraKey.interpolation[start] = static_cast<std::uint8_t>(17 + start);
            cameraKey.interpolation[start + 1] = static_cast<std::uint8_t>(18 + start);
            cameraKey.interpolation[start + 2] = static_cast<std::uint8_t>(19 + start);
            cameraKey.interpolation[start + 3] = static_cast<std::uint8_t>(20 + start);
        }
        document.motion.cameras.push_back(cameraKey);
        document.motion.lights.push_back({13, {0.5F, 0.6F, 0.7F}, {-1.0F, -2.0F, 1.0F}});
        document.motion.shadows.push_back({14, 2, 75.0F});
        document.motion.ik.push_back({15, true, {{"leg IK", false}}});
        document.motion.externalParents.push_back({16, 1, "parent", "child"});
        document.motion.gravity.push_back({17, 9.8F, {0.0F, -1.0F, 0.0F}, 0.1F, 2.0F});
        dayo::core::saveVmdayo(vmdayoPath, document);
        // Check the on-disk layout independently of the reader: a symmetric
        // reader/writer bug would pass a conventional round-trip test.
        auto wireCameraInterpolation = cameraKey.interpolation;
        for (std::size_t channel = 0; channel < 6; ++channel)
            std::swap(wireCameraInterpolation[channel * 4 + 1], wireCameraInterpolation[channel * 4 + 2]);
        const auto encodedVmdayo = dayo::core::serializeVmdayo(document);
        ok &= check(std::search(encodedVmdayo.begin(), encodedVmdayo.end(), wireCameraInterpolation.begin(),
                                wireCameraInterpolation.end()) != encodedVmdayo.end(),
                    "VMdayo binary camera interpolation uses [x1, y1, x2, y2] on every channel");
        const auto embeddedVmdayo = dayo::core::serializeVmdayoSubset(document);
        const auto embeddedDecoded = dayo::core::parseVmdayoSubsets(embeddedVmdayo, 1);
        ok &= check(embeddedDecoded.size() == 1 && embeddedDecoded[0].motion.cameras.size() == 1 &&
                        embeddedDecoded[0].motion.cameras[0].interpolation == cameraKey.interpolation,
                    "embedded VMdayo camera interpolation preserves VMD internal ordering");
        {
            std::ifstream vmdayoBytes(vmdayoPath, std::ios::binary);
            std::array<char, 8> signature{};
            vmdayoBytes.read(signature.data(), static_cast<std::streamsize>(signature.size()));
            ok &= check(std::string_view(signature.data()) == "VMDAYO!", "official VMdayo binary signature");
        }
        const auto loaded = dayo::core::loadVmdayo(vmdayoPath);
        ok &= check(loaded.motion.morphs.size() == 1 &&
                        loaded.motion.interpolation == dayo::core::InterpolationMode::catmullRom,
                    "VMdayo round trip");
        ok &= check(loaded.version == 3 && loaded.motion.bones.size() == 1 && !loaded.motion.bones[0].physics &&
                        loaded.motion.bones[0].methods[0] == 1,
                    "VMdayo v3 bone track round trip");
        ok &= check(loaded.motion.cameras.size() == 1 && loaded.motion.cameras[0].parentModel == 2 &&
                        loaded.motion.cameras[0].parentBone == 7 && loaded.motion.cameras[0].parentBoneName == "head" &&
                        loaded.motion.cameras[0].methods[0] == 1 &&
                        loaded.motion.cameras[0].interpolation == cameraKey.interpolation,
                    "VMdayo v3 camera tracking round trip");
        ok &= check(loaded.motion.lights.size() == 1 && loaded.motion.shadows.size() == 1,
                    "VMdayo v3 light and shadow tracks round trip");
        ok &= check(loaded.motion.ik.size() == 2 && loaded.motion.ik[0].states.size() == 1 &&
                        !loaded.motion.ik[0].states[0].enabled && loaded.motion.ik[1].states.size() == 1 &&
                        !loaded.motion.ik[1].states[0].enabled,
                    "VMdayo v3 IK track round trip");
        ok &= check(loaded.motion.externalParents.size() == 1 && loaded.motion.gravity.size() == 1,
                    "VMdayo v3 extension tracks round trip");
        ok &= check(loaded.modelDictionary.at(7) == "Parent Model" && loaded.metadata.at("author") == "mikumikudesu",
                    "VMdayo v3 header dictionaries round trip");
        dayo::core::Scene vmdayoScene;
        vmdayoScene.attachMotion(loaded.motion, 0, loaded.modelName);
        ok &= check(vmdayoScene.timeline().duration == 17.0F, "VMdayo attachment updates timeline duration");
        ok &= check(vmdayoScene.evaluatePhysicsSettings(16).gravity == 98.0F &&
                        std::abs(vmdayoScene.evaluatePhysicsSettings(17).gravity - 9.8F) < 0.001F &&
                        vmdayoScene.timeline().externalParentKeys.size() == 1,
                    "global motion preserves gravity and unresolved external parent keys");
        document.motion.ik = {{0, false, {}}, {16, true, {}}};
        document.motion.externalParents.push_back({8, 1, "parent", "child"});
        dayo::core::saveVmdayo(vmdayoPath, document);
        const auto visibility = dayo::core::loadVmdayo(vmdayoPath).motion.ik;
        ok &= check(visibility.size() == 3 && !visibility[0].visible && !visibility[1].visible && visibility[2].visible,
                    "external parent records retain hidden state and explicit visibility restoration");
        document.opaque = {0x00, 0xFF, 0x56, 0x4D, 0x44};
        dayo::core::saveVmdayo(vmdayoPath, document);
        const auto opaque = dayo::core::loadVmdayo(vmdayoPath);
        ok &= check(opaque.opaque == document.opaque, "opaque VMdayo payload preservation");
        std::error_code vmdayoError;
        std::filesystem::remove(vmdayoPath, vmdayoError);
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: VMdayo: " << exception.what() << '\n';
        ok = false;
    }

    {
        dayo::core::Scene scene;
        dayo::core::CommandHistory history;
        scene.setTimelineDuration(10.0F);
        scene.setFrame(0.0F);
        ok &= check(scene.advanceFrame(0.5F, true) && scene.timeline().frame > 0.0F,
                    "scene timeline advances without selected model");
        scene.setRuntimeMode(dayo::core::RuntimeMode::idle);
        ok &= check(!scene.advanceFrame(0.5F, true), "idle runtime pauses scene timeline");
        scene.setRuntimeMode(dayo::core::RuntimeMode::accumulate);
        scene.setFrame(0.0F);
        ok &= check(!scene.advanceFrame(0.5F, true) && scene.timeline().frame == 0.0F,
                    "accumulate runtime freezes scene timeline");
        scene.advanceAccumulation();
        scene.advanceAccumulation();
        scene.advanceAccumulation();
        ok &= check(scene.accumulatedSamples() == 3, "accumulate runtime advances samples without advancing timeline");
        scene.setRuntimeMode(dayo::core::RuntimeMode::realtime);
        history.execute(scene, std::make_unique<dayo::core::SetFrameCommand>(0.0F, 24.0F));
        ok &= check(scene.timeline().frame == 24.0F && history.canUndo(), "editor command apply");
        ok &= check(history.undo(scene) && scene.timeline().frame == 0.0F, "editor command undo");
        ok &= check(history.redo(scene) && scene.timeline().frame == 24.0F, "editor command redo");
        history.clear();
        ok &= check(!history.canUndo() && !history.canRedo(), "project reset clears command history");
        dayo::core::MaterialParameterBlock parameters;
        parameters.set("roughness", 0.5F);
        ok &=
            check(parameters.find("roughness") != nullptr && parameters.erase("roughness"), "material parameter block");
    }
    {
        ok &= check(dayo::graphics::timestampDelta(100, 300, 64) == 200, "64-bit timestamp delta");
        ok &= check(dayo::graphics::timestampDelta(100, 300, 36) == 200, "narrow timestamp delta");
        const auto timestampMask = (std::uint64_t{1} << 36) - 1U;
        ok &= check(dayo::graphics::timestampDelta(timestampMask - 0xFFU, 0x100U, 36) == 0x200U,
                    "timestamp delta across wrap");
        ok &= check(dayo::graphics::timestampDelta(100, 300, 0) == 0, "unsupported timestamp delta");
    }
    {
        dayo::core::FrameProfiler profiler;
        ok &= check(profiler.report() == "profile: no frames recorded", "profiler empty report");
        profiler.beginFrame();
        {
            auto section = profiler.measure(dayo::core::ProfileSection::animation);
            section.finish();
        }
        profiler.addUploadBytes(4096);
        profiler.addDrawStats(12, 2);
        profiler.setGpuNanoseconds(500'000);
        profiler.endFrame();
        profiler.endFrame();
        const auto& totals = profiler.totals();
        ok &= check(totals.frames == 1 && totals.uploadBytes == 4096 && totals.vertices == 12 && totals.draws == 2 &&
                        totals.gpuNanoseconds == 500'000,
                    "profiler aggregates one frame");
        ok &= check(profiler.report().find("animation=") != std::string::npos, "profiler report sections");
        profiler.reset();
        for (int i = 1; i <= 100; ++i) {
            profiler.beginFrame(static_cast<double>(i) / 1000.0);
            profiler.setGpuNanoseconds(1000);
            profiler.setGpuPassNanoseconds({1000});
            profiler.endFrame();
        }
        ok &= check(std::abs(profiler.framePeriodPercentile(0.95) - 0.095) < 1e-10 &&
                        profiler.totals().gpuSamples == 100 && profiler.totals().gpuPassNanoseconds[0] == 100000,
                    "profiler records frame percentile and completed GPU passes independently");
        profiler.reset();
        profiler.addUploadBytes(1);
        ok &= check(profiler.totals().frames == 0 && profiler.totals().uploadBytes == 0,
                    "profiler reset ignores inactive samples");
    }
    {
        dayo::core::TaskScheduler scheduler(2);
        std::atomic<std::uint64_t> sum{};
        scheduler.parallelFor(100, [&](std::size_t index) { sum.fetch_add(static_cast<std::uint64_t>(index + 1)); });
        ok &= check(scheduler.workerCount() == 2 && sum.load() == 5050, "task scheduler parallel batch");
        std::atomic<std::uint64_t> chunkedSum{};
        scheduler.parallelFor(101, 17,
                              [&](std::size_t index) { chunkedSum.fetch_add(static_cast<std::uint64_t>(index + 1)); });
        ok &= check(chunkedSum.load() == 5151, "task scheduler chunked batch");
        bool propagated = false;
        try {
            scheduler.parallelFor(2, [](std::size_t index) {
                if (index == 1)
                    throw std::runtime_error("task failure");
            });
        } catch (const std::runtime_error&) {
            propagated = true;
        }
        ok &= check(propagated, "task scheduler propagates worker exceptions");
        std::atomic<std::uint64_t> nested{};
        scheduler.parallelFor(
            2, [&](std::size_t) { scheduler.parallelFor(4, [&](std::size_t) { nested.fetch_add(1); }); });
        ok &= check(nested.load() == 8, "task scheduler runs nested batches inline");
        std::atomic<int> dependencyOrder{};
        const auto motion = scheduler.schedule([&] { dependencyOrder.store(1); });
        const auto morph = scheduler.scheduleAfter(motion, [&] {
            if (dependencyOrder.load() != 1)
                throw std::runtime_error("dependency order");
            dependencyOrder.store(2);
        });
        const auto upload = scheduler.scheduleAfter({motion, morph}, [&] {
            if (dependencyOrder.load() != 2)
                throw std::runtime_error("dependency order");
            dependencyOrder.store(3);
        });
        scheduler.wait(upload);
        ok &= check(dependencyOrder.load() == 3 && upload.valid(), "task scheduler dependency graph");
        dayo::core::TaskScheduler singleWorker(1);
        const auto root = singleWorker.schedule([] {});
        const auto dependent = singleWorker.scheduleAfter(root, [] {});
        singleWorker.wait(dependent);
        ok &= check(dependent.valid(), "task scheduler releases dependent tasks after completion");

        const auto workerWait = singleWorker.schedule([&] { singleWorker.wait(root); });
        bool workerWaitRejected = false;
        try {
            singleWorker.wait(workerWait);
        } catch (const std::logic_error&) {
            workerWaitRejected = true;
        }
        ok &= check(workerWaitRejected, "task scheduler rejects blocking waits from workers");
        std::latch localChildren(32);
        std::atomic<std::uint32_t> localChildCount{};
        const auto parent = scheduler.schedule([&] {
            for (std::uint32_t index = 0; index < 32; ++index) {
                static_cast<void>(scheduler.schedule([&] {
                    localChildCount.fetch_add(1);
                    localChildren.count_down();
                }));
            }
        });
        localChildren.wait();
        scheduler.wait(parent);
        ok &= check(localChildCount.load() == 32, "task scheduler steals worker-local tasks");

        dayo::core::TaskScheduler nestedScheduler(1);
        std::atomic<int> dependentOrder{};
        dayo::core::TaskHandle nestedDependent;
        const auto schedulerParent = nestedScheduler.schedule([&] {
            const auto dependency = nestedScheduler.schedule([&] { dependentOrder.store(1); });
            nestedDependent = nestedScheduler.scheduleAfter(dependency, [&] {
                if (dependentOrder.load() != 1)
                    throw std::runtime_error("dependency order");
                dependentOrder.store(2);
            });
        });
        nestedScheduler.wait(schedulerParent);
        nestedScheduler.wait(nestedDependent);
        ok &= check(dependentOrder.load() == 2, "task scheduler releases dependent work without blocking workers");

        dayo::core::TaskScheduler fairnessScheduler(1);
        constexpr std::size_t localTaskCount = 256U;
        std::latch localTasksQueued(1);
        std::latch localTasksDone(static_cast<std::ptrdiff_t>(localTaskCount));
        std::atomic<std::size_t> localTasksCompleted{};
        const auto localProducer = fairnessScheduler.schedule([&] {
            for (std::size_t index = 0; index < localTaskCount; ++index) {
                static_cast<void>(fairnessScheduler.schedule([&] {
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    localTasksCompleted.fetch_add(1U, std::memory_order_relaxed);
                    localTasksDone.count_down();
                }));
            }
            localTasksQueued.count_down();
        });
        localTasksQueued.wait();
        std::atomic<bool> globalTaskRan{};
        const auto globalTask =
            fairnessScheduler.schedule([&] { globalTaskRan.store(true, std::memory_order_release); });
        const auto fairnessDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        while (!globalTaskRan.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < fairnessDeadline)
            std::this_thread::yield();
        ok &= check(globalTaskRan.load(std::memory_order_acquire), "task scheduler services global work fairly");
        fairnessScheduler.wait(globalTask);
        fairnessScheduler.wait(localProducer);
        localTasksDone.wait();
        ok &= check(localTasksCompleted.load(std::memory_order_relaxed) == localTaskCount,
                    "task scheduler drains local work after fair global service");
    }
    {
        using dayo::graphics::RenderGraphLite;
        using dayo::graphics::RenderResourceState;
        RenderGraphLite graph;
        const auto color = graph.createResource("color");
        const auto depth = graph.createResource("depth");
        static_cast<void>(graph.addPass("opaque", {{color, RenderResourceState::colorAttachment, true},
                                                   {depth, RenderResourceState::depthAttachment, true}}));
        static_cast<void>(graph.addPass("post", {{color, RenderResourceState::shaderRead, false}}));
        const auto plan = graph.compile();
        const auto lifetime = graph.lifetimes();
        ok &= check(plan.size() == 2 && plan[1].dependencies.size() == 1 && plan[1].dependencies.front() == 0,
                    "render graph tracks pass dependencies");
        ok &= check(plan[1].barriers.size() == 1 &&
                        plan[1].barriers.front().before == RenderResourceState::colorAttachment &&
                        plan[1].barriers.front().after == RenderResourceState::shaderRead,
                    "render graph tracks resource barriers");
        ok &= check(lifetime[color].firstPass == 0 && lifetime[color].lastPass == 1 && lifetime[depth].lastPass == 0,
                    "render graph tracks resource lifetimes");
    }
    {
        using dayo::graphics::RenderGraphLite;
        using dayo::graphics::RenderResourceState;
        RenderGraphLite graph;
        const auto readWrite = graph.createResource("read-write");
        const auto writeWrite = graph.createResource("write-write");
        static_cast<void>(graph.addPass("read-write", {{readWrite, RenderResourceState::shaderRead, false},
                                                       {readWrite, RenderResourceState::colorAttachment, true}}));
        static_cast<void>(graph.addPass("write-write", {{writeWrite, RenderResourceState::colorAttachment, true},
                                                        {writeWrite, RenderResourceState::depthAttachment, true}}));
        const auto plan = graph.compile();
        ok &= check(plan.size() == 2 && plan[0].dependencies.empty() && plan[1].dependencies.empty(),
                    "render graph ignores same-pass self dependencies");
    }
    {
        const auto schemaPath = std::filesystem::temp_directory_path() / "mikumikudesu-subayai-template.txt";
        const auto hairPath = std::filesystem::temp_directory_path() / "mikumikudesu-subayai-hair.txt";
        const auto metalPath = std::filesystem::temp_directory_path() / "mikumikudesu-subayai-metal.txt";
        {
            std::ofstream output(schemaPath);
            output << "i.1 : Category\n"
                      "_E Category : default=0, glass=1, metal=2\n"
                      "f.1 : Roughness\n"
                      "f.1 : Anisotropy\n"
                      "f.2 : IOR\n"
                      "f.1 : AutoNormal\n"
                      "Roughness : 0.5\n";
        }
        {
            std::ofstream output(hairPath);
            output << "Anisotropy : 0.75\nIOR : 1.5,0\nAutoNormal : 1\n";
        }
        {
            std::ofstream output(metalPath);
            output << "Category : metal\n";
        }
        const auto schema = dayo::core::loadSubayaiMaterialSchema(schemaPath);
        const auto hair = dayo::core::loadSubayaiMaterialPreset(hairPath, schema);
        const auto anisotropy = hair.parameters.find("Anisotropy");
        const auto ior = hair.parameters.find("IOR");
        const auto category = dayo::core::loadSubayaiMaterialPreset(metalPath, schema);
        const auto categoryValue = category.parameters.find("Category");
        const auto roughness = hair.parameters.find("Roughness");
        const auto hairMaterial = dayo::core::makeSubayaiHairMaterial(hair.parameters);
        ok &=
            check(anisotropy != nullptr && std::get<float>(*anisotropy) == 0.75F, "Subayai hair anisotropy annotation");
        ok &= check(ior != nullptr && std::get<std::array<float, 2>>(*ior)[0] == 1.5F, "Subayai IOR annotation");
        ok &= check(categoryValue != nullptr && std::get<std::int32_t>(*categoryValue) == 2, "Subayai enum annotation");
        ok &= check(roughness != nullptr && std::get<float>(*roughness) == 0.5F, "Subayai schema default values");
        ok &= check(hairMaterial.anisotropy == 0.75F && hairMaterial.ior[0] == 1.5F && hairMaterial.autoNormal == 1.0F,
                    "Subayai hair material parameters");
        const auto expressionPath = std::filesystem::temp_directory_path() / "mikumikudesu-subayai-expression.txt";
        {
            std::ofstream output(expressionPath);
            output << "Roughness : 5*(sin(Time*2*pi)+1)\n";
        }
        const auto expressionPreset = dayo::core::loadSubayaiMaterialPreset(expressionPath, schema);
        const auto expression = expressionPreset.parameters.find("Roughness");
        ok &= check(expression != nullptr && std::holds_alternative<std::string>(*expression),
                    "Subayai scalar animated expression");

        const auto expectInvalidPreset = [&](std::string_view contents, std::string_view message) {
            std::ofstream output(expressionPath, std::ios::trunc);
            output << contents;
            output.close();
            bool threw = false;
            try {
                static_cast<void>(dayo::core::loadSubayaiMaterialPreset(expressionPath, schema));
            } catch (const std::runtime_error&) {
                threw = true;
            }
            ok &= check(threw, message);
        };
        expectInvalidPreset("IOR : 1.5\n", "Subayai rejects a short vector");
        expectInvalidPreset("IOR : 1.5,0,123\n", "Subayai rejects a long vector");
        expectInvalidPreset("IOR : 1.5,oops\n", "Subayai rejects invalid vector expressions");
        expectInvalidPreset("Roughness : foo\n", "Subayai rejects arbitrary scalar text");
        expectInvalidPreset("Roughness : 0.5wat\n", "Subayai rejects adjacent scalar text");
        std::error_code cleanupError;
        std::filesystem::remove(expressionPath, cleanupError);
        std::filesystem::remove(schemaPath, cleanupError);
        std::filesystem::remove(hairPath, cleanupError);
        std::filesystem::remove(metalPath, cleanupError);
    }

    const auto path = std::filesystem::temp_directory_path() / "mikumikudesu-core-test.pmx";
    std::streampos firstVertexPosition;
    {
        std::ofstream output(path, std::ios::binary);
        output.write("PMX ", 4);
        append(output, 2.0F);
        append(output, static_cast<std::uint8_t>(8));
        const std::array<std::uint8_t, 8> settings{1, 0, 4, 4, 4, 4, 4, 4};
        output.write(reinterpret_cast<const char*>(settings.data()), settings.size());
        appendText(output, "Miku");
        appendText(output, "Miku English");
        appendText(output, "comment");
        appendText(output, "comment en");
        append(output, static_cast<std::int32_t>(3));
        firstVertexPosition = output.tellp();
        for (std::int32_t vertex = 0; vertex < 3; ++vertex) {
            const std::array<float, 3> position{static_cast<float>(vertex), static_cast<float>(vertex & 1), 0.0F};
            const std::array<float, 3> normal{0.0F, 0.0F, 1.0F};
            const std::array<float, 2> uv{0.0F, 0.0F};
            output.write(reinterpret_cast<const char*>(position.data()), sizeof(position));
            output.write(reinterpret_cast<const char*>(normal.data()), sizeof(normal));
            output.write(reinterpret_cast<const char*>(uv.data()), sizeof(uv));
            append(output, static_cast<std::uint8_t>(0));
            append(output, static_cast<std::int32_t>(0));
            append(output, 1.0F);
        }
        append(output, static_cast<std::int32_t>(3));
        append(output, static_cast<std::uint32_t>(0));
        append(output, static_cast<std::uint32_t>(1));
        append(output, static_cast<std::uint32_t>(2));
        append(output, static_cast<std::int32_t>(0)); // textures
        append(output, static_cast<std::int32_t>(1)); // materials
        appendText(output, "Material");
        appendText(output, "Material");
        const std::array<float, 4> diffuse{1.0F, 1.0F, 1.0F, 1.0F};
        const std::array<float, 3> vector3{};
        const std::array<float, 4> vector4{};
        output.write(reinterpret_cast<const char*>(diffuse.data()), sizeof(diffuse));
        output.write(reinterpret_cast<const char*>(vector3.data()), sizeof(vector3));
        append(output, 0.0F);
        output.write(reinterpret_cast<const char*>(vector3.data()), sizeof(vector3));
        append(output, static_cast<std::uint8_t>(0));
        output.write(reinterpret_cast<const char*>(vector4.data()), sizeof(vector4));
        append(output, 0.0F);
        append(output, static_cast<std::int32_t>(-1));
        append(output, static_cast<std::int32_t>(-1));
        append(output, static_cast<std::uint8_t>(0));
        append(output, static_cast<std::uint8_t>(0));
        append(output, static_cast<std::int32_t>(-1));
        appendText(output, "");
        append(output, static_cast<std::int32_t>(3));
        // bones, morphs and display frames
        for (int section = 0; section < 3; ++section)
            append(output, static_cast<std::int32_t>(0));
        append(output, static_cast<std::int32_t>(1)); // rigid bodies
        appendText(output, "compat body");
        appendText(output, "compat body");
        append(output, static_cast<std::int32_t>(-1));
        append(output, static_cast<std::uint8_t>(0));
        append(output, static_cast<std::uint16_t>(0xffff));
        append(output, static_cast<std::uint8_t>(0));
        const std::array<float, 3> rigidBodySize{1.0F, 1.0F, 1.0F};
        const std::array<float, 3> rigidBodyPosition{};
        const std::array<float, 3> rigidBodyRotation{
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::quiet_NaN(),
        };
        output.write(reinterpret_cast<const char*>(rigidBodySize.data()), sizeof(rigidBodySize));
        output.write(reinterpret_cast<const char*>(rigidBodyPosition.data()), sizeof(rigidBodyPosition));
        output.write(reinterpret_cast<const char*>(rigidBodyRotation.data()), sizeof(rigidBodyRotation));
        append(output, 1.0F);
        append(output, 0.5F);
        append(output, 0.5F);
        append(output, 0.0F);
        append(output, 0.5F);
        append(output, static_cast<std::uint8_t>(0));
        append(output, static_cast<std::int32_t>(0)); // joints
    }
    try {
        const auto metadata = dayo::core::probePmx(path);
        ok &= check(metadata.version == 2.0F, "PMX version");
        ok &= check(metadata.modelName == "Miku", "PMX UTF-8 model name");
        ok &= check(metadata.vertexCount == 3, "PMX vertex count");
        const auto mesh = dayo::core::loadPmxMesh(path);
        ok &= check(mesh.vertices.size() == 3, "PMX vertex loading");
        ok &= check(mesh.indices.size() == 3 && mesh.indices[2] == 2, "PMX index loading");
        const auto model = dayo::core::loadPmxModel(path);
        const auto writeFirstPosition = [&](float value) {
            std::fstream output(path, std::ios::binary | std::ios::in | std::ios::out);
            output.seekp(firstVertexPosition);
            output.write(reinterpret_cast<const char*>(&value), sizeof(value));
            if (!output)
                throw std::runtime_error("cannot update PMX vertex regression fixture");
        };
        for (const float value : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                                  -std::numeric_limits<float>::infinity()}) {
            writeFirstPosition(value);
            for (const bool meshOnly : {false, true}) {
                bool rejected = false;
                try {
                    if (meshOnly)
                        static_cast<void>(dayo::core::loadPmxMesh(path));
                    else
                        static_cast<void>(dayo::core::loadPmxModel(path));
                } catch (const std::runtime_error& error) {
                    rejected = std::string_view(error.what()) == "non-finite PMX position";
                }
                ok &= check(rejected, "PMX model and preview mesh reject non-finite vertex positions");
            }
        }
        writeFirstPosition(0.0F);
        ok &= checkVmdMotionImports(path);
        ok &= check(model.materials.size() == 1 && model.bones.empty(), "complete PMX sections");
        ok &= check(model.rigidBodies.size() == 1 && model.rigidBodies[0].physicsEnabled &&
                        model.rigidBodies[0].rotation == dayo::core::Float3{},
                    "PMX repairs non-finite rigid body rotations");
        dayo::core::Scene scene;
        ok &= check(scene.physicsSettings().gravity == 98.0F, "MMD gravity default");
        const auto initialTopologyGeneration = scene.topologyGeneration();
        const auto firstModel = scene.addModel(path);
        const auto secondModel = scene.addModel(path);
        scene.model(firstModel)->model->materials.resize(2);
        scene.model(secondModel)->model->materials.resize(2);
        ok &= check(scene.models().size() == 2 && scene.selectedModel() != nullptr, "multi-model scene instances");
        const auto* firstInstance = scene.model(firstModel);
        auto policy = dayo::core::ModelExecutionPlanner::resolve(*firstInstance, scene.effects());
        ok &= check(policy.role == dayo::core::ModelRuntimeRole::scene && policy.evaluateAnimation &&
                        policy.evaluatePhysics && policy.rasterize && policy.buildBlas && policy.includeInTlas &&
                        policy.exposeToControllers,
                    "ordinary visible model receives the complete scene execution policy");
        auto postprocessEffects = dayo::core::SceneEffectStack{};
        dayo::core::SceneEffectInstance postprocess;
        postprocess.controllerModel = firstModel;
        postprocess.graph.category = "postprocess";
        postprocessEffects.postprocess.push_back(postprocess);
        policy = dayo::core::ModelExecutionPlanner::resolve(*firstInstance, postprocessEffects);
        ok &= check(policy.role == dayo::core::ModelRuntimeRole::postprocessLauncher && policy.evaluateAnimation &&
                        policy.exposeToControllers && !policy.runDeformer && !policy.rasterize && !policy.buildBlas &&
                        !policy.includeInTlas,
                    "postprocess launcher remains evaluable but is excluded from deform, raster, and acceleration");
        auto deformEffects = dayo::core::SceneEffectStack{};
        dayo::core::SceneEffectInstance deformer;
        deformer.controllerModel = firstModel;
        deformer.graph.category = "deform";
        deformEffects.deform.push_back(deformer);
        policy = dayo::core::ModelExecutionPlanner::resolve(*firstInstance, deformEffects);
        ok &= check(policy.runDeformer && policy.rasterize && policy.buildBlas && policy.includeInTlas,
                    "assigned deformer retains the owner's normal scene participation");
        scene.model(firstModel)->animationVisible = false;
        policy = dayo::core::ModelExecutionPlanner::resolve(*scene.model(firstModel), deformEffects);
        ok &= check(policy.evaluateAnimation && policy.exposeToControllers && policy.runDeformer && !policy.rasterize &&
                        policy.buildBlas && !policy.includeInTlas,
                    "animated visibility suppresses raster/TLAS membership without stopping evaluation or deform");
        dayo::core::PmxModel distantController;
        distantController.vertices.resize(3);
        for (auto& vertex : distantController.vertices)
            vertex.position = {100001.0F, 0.0F, 0.0F};
        ok &= check(!dayo::core::isUpstreamDrawableModel(distantController),
                    "all-far controller geometry is classified as non-drawable");
        distantController.vertices.back().position = {};
        ok &= check(dayo::core::isUpstreamDrawableModel(distantController),
                    "a model with any ordinary vertex remains drawable");
        scene.model(firstModel)->upstreamDrawable = false;
        policy = dayo::core::ModelExecutionPlanner::resolve(*scene.model(firstModel), deformEffects);
        ok &= check(policy.role == dayo::core::ModelRuntimeRole::controllerOnly && policy.farController &&
                        policy.evaluateAnimation && policy.exposeToControllers && !policy.runDeformer &&
                        !policy.rasterize && !policy.buildBlas && !policy.includeInTlas,
                    "far controller remains available to FX while leaving deform/raster/BLAS/TLAS paths");
        scene.model(firstModel)->upstreamDrawable = true;
        scene.model(firstModel)->animationVisible = true;
        const auto planned = dayo::core::ModelExecutionPlanner::plan(scene.models(), deformEffects);
        ok &= check(planned.size() == scene.models().size() && planned[0].rasterize && planned[1].rasterize,
                    "execution plan stays index-aligned with stable scene model indices");
        const auto modelTopologyGeneration = scene.topologyGeneration();
        ok &= check(modelTopologyGeneration > initialTopologyGeneration && scene.setModelVisible(firstModel, false) &&
                        scene.setCloneCount(firstModel, 3) && scene.topologyGeneration() == modelTopologyGeneration + 2,
                    "scene topology generation tracks visibility and clone changes");
        static_cast<void>(scene.setModelVisible(firstModel, true));
        ok &= check(scene.materialBase(secondModel) == 2,
                    "material inspector base ignores instanced clones from preceding models");
        dayo::core::VmdMotion shortMotion;
        shortMotion.morphs.push_back({"smile", 20, 1.0F});
        scene.attachMotion(std::move(shortMotion), firstModel);
        const auto originalMotion = *scene.motion(firstModel);
        const auto originalRevision = scene.motionRevision();
        dayo::core::CommandHistory motionHistory;
        auto editedMotion = originalMotion;
        editedMotion.morphs.push_back({"smile", 21, 0.5F});
        motionHistory.execute(
            scene, std::make_unique<dayo::core::EditMotionCommand>(firstModel, false, originalMotion, editedMotion));
        const auto editedRevision = scene.motionRevision();
        ok &= check(editedRevision > originalRevision && motionHistory.undo(scene) &&
                        scene.motionRevision() > editedRevision,
                    "motion revision invalidates indexed selection across edit and undo");
        const auto undoRevision = scene.motionRevision();
        ok &= check(motionHistory.redo(scene) && scene.motionRevision() > undoRevision,
                    "motion revision invalidates indexed selection on redo");
        static_cast<void>(motionHistory.undo(scene));
        dayo::core::VmdMotion longMotion;
        longMotion.morphs.push_back({"smile", 100, 1.0F});
        scene.attachMotion(std::move(longMotion), secondModel);
        ok &= check(scene.timeline().duration == 100.0F, "timeline duration follows the longest model motion");
        scene.setFrame(80.0F);
        const auto* retainedPmx = scene.model(secondModel)->model.get();
        auto detached = scene.takeModel(secondModel);
        ok &= check(detached && scene.model(secondModel) == nullptr && scene.timeline().duration == 20.0F,
                    "detaching a model removes its motion from timeline duration");
        ok &= check(scene.restoreModel(std::move(*detached)) == secondModel &&
                        scene.model(secondModel)->model.get() == retainedPmx && scene.timeline().duration == 100.0F,
                    "Undo restores the original model identity and parsed resources without reloading");
        scene.setFrame(80.0F);
        ok &= check(scene.removeModel(secondModel) && scene.timeline().duration == 20.0F,
                    "removing longest motion recalculates timeline duration");
        ok &= check(scene.timeline().frame == 20.0F, "removing longest motion clamps the current frame");
        std::string parentError;
        ok &= check(!scene.addExternalParent({1, "missing", 2, "missing"}, &parentError) && !parentError.empty() &&
                        !scene.hasExternalParentCycle(),
                    "external parent validation without fake solve");
        scene.setGravityTrack({{12, {3.0F, {0.0F, -1.0F, 0.0F}, 0.0F, 0.0F, false}}});
        ok &= check(scene.evaluatePhysicsSettings(12.0F).gravity == 3.0F, "animated gravity settings");
        const auto beforeDirty = scene.accumulatedSamples();
        scene.advanceAccumulation();
        scene.setPhysicsSettings({6.0F, {0.0F, -1.0F, 0.0F}, 0.5F, 2.0F, true});
        ok &= check(scene.physicsSettings().floorCollision && scene.accumulatedSamples() == 0 && beforeDirty == 0,
                    "physics settings invalidate accumulation");

        dayo::core::VmdMotion cameraMotion;
        cameraMotion.cameras.push_back({500, -45.0F, {}, {}, {}, 30, true, -1, -1, {}, {}});
        scene.attachMotion(std::move(cameraMotion), firstModel);
        scene.setFrame(400.0F);
        ok &= check(scene.cameraMotion() != nullptr && scene.timeline().duration == 500.0F,
                    "camera motion is attached as global scene state");
        ok &= check(scene.clearMotion(0, true) && scene.cameraMotion() == nullptr && scene.timeline().camera.empty() &&
                        scene.timeline().light.empty() && scene.timeline().gravity.empty(),
                    "clearing global motion clears all derived global tracks");
        ok &= check(scene.clearMotion(firstModel) && scene.model(firstModel)->motion == nullptr,
                    "clearing model motion detaches the animator's motion pointer");
        dayo::core::VpdPose removablePose;
        removablePose.bones.push_back({"root", {}, {0.0F, 0.0F, 0.0F, 1.0F}});
        ok &= check(scene.setPose(removablePose, firstModel) && scene.clearPose(firstModel) &&
                        scene.model(firstModel)->pose == nullptr,
                    "pose application and clearing do not leave an animator pointer to freed data");
        const auto beforeProjectResetGeneration = scene.topologyGeneration();
        scene.clearProjectState();
        ok &= check(scene.models().empty() && scene.cameraMotion() == nullptr && scene.timeline().duration == 0.0F &&
                        scene.timeline().frame == 0.0F && scene.topologyGeneration() > beforeProjectResetGeneration,
                    "project reset clears camera motion and timeline state");
        const auto resetModel = scene.addModel(path);
        dayo::core::VmdMotion resetMotion;
        resetMotion.morphs.push_back({"smile", 100, 1.0F});
        scene.attachMotion(std::move(resetMotion), resetModel);
        ok &= check(scene.cameraMotion() == nullptr && scene.timeline().duration == 100.0F,
                    "new project motion is not shadowed by previous camera motion");
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: PMX probe: " << exception.what() << '\n';
        ok = false;
    }
    try {
        const auto outputDirectory = std::filesystem::temp_directory_path() / "mikumikudesu-output-test";
        dayo::core::OutputSettings settings;
        settings.directory = outputDirectory;
        settings.firstFrame = settings.lastFrame = 3;
        settings.maxPendingFrames = 1;
        dayo::core::OutputQueue queue(settings);
        for (std::uint32_t frame = 3; frame < 19; ++frame)
            queue.push(frame, dayo::core::ImageRgba8{1, 1, {255, 64, 32, 255}});
        static_cast<void>(queue.written());
        queue.close();
        ok &= check(queue.written() == 16 && std::filesystem::exists(outputDirectory / "frame_000003.ppm") &&
                        std::filesystem::exists(outputDirectory / "frame_000018.ppm"),
                    "asynchronous frame output");
        dayo::core::OutputSettings patternSettings;
        patternSettings.directory = outputDirectory;
        patternSettings.filenamePattern = "shot%%_%04u";
        ok &= check(dayo::core::outputPath(patternSettings, 3) == outputDirectory / "shot%_0003.ppm",
                    "filenamePattern supports padded unsigned conversion and escaped percent");
        patternSettings.filenamePattern = "shot_%6d";
        ok &= check(dayo::core::outputPath(patternSettings, 3) == outputDirectory / "shot_     3.ppm",
                    "filenamePattern supports decimal width without zero padding");
        for (const auto unsupportedPattern :
             {"shot_%i", "shot_%x", "shot_%08X", "shot_%-6d", "shot_%+06d", "shot_%.6d", "shot_%d_%u"}) {
            patternSettings.filenamePattern = unsupportedPattern;
            bool rejected = false;
            try {
                static_cast<void>(dayo::core::outputPath(patternSettings, 3));
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            ok &= check(rejected, "filenamePattern rejects unsupported printf conversion grammar");
        }
        dayo::core::ImageRgba8 pngImage{1, 1, {255, 64, 32, 255}};
        dayo::core::writeFrame(outputDirectory / "frame.png", pngImage, dayo::core::OutputFormat::png);
        ok &= check(std::filesystem::file_size(outputDirectory / "frame.png") > 8, "PNG frame output");
        ok &= check(queue.written() == 16, "thread-safe output counter");
        bool overwriteBlocked = false;
        try {
            dayo::core::OutputQueue protectedQueue(settings);
        } catch (const std::runtime_error& error) {
            overwriteBlocked = std::string_view(error.what()).find("already exists") != std::string_view::npos;
        }
        ok &= check(overwriteBlocked, "filenamePattern output rejects existing range before starting worker");
        dayo::core::OutputSettings sequenceSettings;
        sequenceSettings.directory = outputDirectory;
        sequenceSettings.sequenceFile = "shot_00001.png";
        sequenceSettings.format = dayo::core::OutputFormat::png;
        sequenceSettings.firstFrame = 0;
        sequenceSettings.lastFrame = 1;
        const auto occupiedSequencePath = outputDirectory / "shot_00001.png";
        dayo::core::writeFrame(occupiedSequencePath, pngImage, dayo::core::OutputFormat::png);
        dayo::core::OutputQueue sequenceQueue(sequenceSettings);
        sequenceQueue.push(0, pngImage);
        sequenceQueue.push(1, pngImage);
        sequenceQueue.close();
        sequenceQueue.rethrowIfFailed();
        ok &= check(sequenceQueue.written() == 2 && std::filesystem::exists(outputDirectory / "shot_00002.png") &&
                        std::filesystem::exists(outputDirectory / "shot_00003.png") &&
                        dayo::core::loadImageRgba8(occupiedSequencePath).pixels == pngImage.pixels,
                    "Dayo sequence output skips occupied numbers and preserves the existing image");
        settings.overwrite = true;
        dayo::core::OutputQueue interactiveQueue(settings);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        std::uint32_t nextFrame = 0;
        while (nextFrame < 100 && std::chrono::steady_clock::now() < deadline) {
            dayo::core::ImageRgba8 image{1, 1, {255, 64, 32, 255}};
            if (interactiveQueue.tryPush(nextFrame, std::move(image))) {
                ++nextFrame;
            } else {
                // tryPush only moves on success; this verifies the rejection contract.
                // NOLINTNEXTLINE(bugprone-use-after-move)
                ok &= check(image.pixels.size() == 4, "full queue preserves unsubmitted image");
                std::this_thread::yield();
            }
        }
        interactiveQueue.requestClose();
        while (!interactiveQueue.finished() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        ok &= check(nextFrame == 100 && interactiveQueue.finished() && interactiveQueue.written() == 100 &&
                        !interactiveQueue.canAcceptFrame(),
                    "nonblocking output drains all accepted frames before completion");
        interactiveQueue.rethrowIfFailed();
        dayo::core::OutputSettings protectedSettings;
        protectedSettings.directory = outputDirectory;
        protectedSettings.format = dayo::core::OutputFormat::png;
        protectedSettings.firstFrame = protectedSettings.lastFrame = 101;
        dayo::core::OutputQueue protectedQueue(protectedSettings);
        const auto protectedPath = dayo::core::outputPath(protectedSettings, 101);
        dayo::core::writeFrame(protectedPath, pngImage, dayo::core::OutputFormat::png);
        protectedQueue.push(101, dayo::core::ImageRgba8{1, 1, {0, 0, 0, 255}});
        protectedQueue.close();
        bool lateOverwriteBlocked = false;
        try {
            protectedQueue.rethrowIfFailed();
        } catch (const std::runtime_error&) {
            lateOverwriteBlocked = true;
        }
        ok &= check(lateOverwriteBlocked && dayo::core::loadImageRgba8(protectedPath).pixels == pngImage.pixels,
                    "sequence output preserves files created after preflight");
        dayo::core::OutputSettings failingSettings;
        failingSettings.directory = outputDirectory;
        failingSettings.format = dayo::core::OutputFormat::png;
        const auto blockingDirectory = outputDirectory / "not-a-directory";
        std::ofstream blocker(blockingDirectory, std::ios::binary | std::ios::trunc);
        blocker << "file";
        blocker.close();
        failingSettings.directory = blockingDirectory;
        dayo::core::OutputQueue failingQueue(failingSettings);
        failingQueue.push(0, dayo::core::ImageRgba8{1, 1, {0, 0, 0, 255}});
        failingQueue.close();
        bool propagated = false;
        try {
            failingQueue.rethrowIfFailed();
        } catch (const std::exception&) {
            propagated = true;
        }
        ok &= check(propagated, "output worker error propagation");
        std::error_code outputError;
        std::filesystem::remove_all(outputDirectory, outputError);
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: output: " << exception.what() << '\n';
        ok = false;
    }
    try {
        const auto mediaPath = std::filesystem::temp_directory_path() / "mikumikudesu-media-test.wav";
        const auto exportPath = std::filesystem::temp_directory_path() / "mikumikudesu-audio-export-test.m4a";
        const auto videoPath = std::filesystem::temp_directory_path() / "mikumikudesu-video-export-test.mp4";
        {
            std::ofstream output(mediaPath, std::ios::binary);
            constexpr std::uint32_t sampleCount = 800;
            output.write("RIFF", 4);
            append(output, 36U + sampleCount * 2U);
            output.write("WAVEfmt ", 8);
            append(output, 16U);
            append(output, static_cast<std::uint16_t>(1));
            append(output, static_cast<std::uint16_t>(1));
            append(output, 8'000U);
            append(output, 16'000U);
            append(output, static_cast<std::uint16_t>(2));
            append(output, static_cast<std::uint16_t>(16));
            output.write("data", 4);
            append(output, sampleCount * 2U);
            for (std::uint32_t i = 0; i < sampleCount; ++i) {
                append(output, static_cast<std::int16_t>((i % 32U) * 512U));
            }
        }
#if DAYO_HAS_MEDIA
        dayo::core::MediaFile media(mediaPath);
        ok &= check(media.info().hasAudio && !media.info().hasVideo, "FFmpeg media probing");
        const auto audio = media.decodeAudio();
        std::vector<float> trimmedAudio;
        media.streamAudio(
            [&](std::span<const float> samples, std::uint32_t, std::uint32_t) {
                trimmedAudio.insert(trimmedAudio.end(), samples.begin(), samples.end());
            },
            0.05);
        ok &= check(trimmedAudio.size() + 4800 == audio.samples.size() &&
                        std::equal(trimmedAudio.begin(), trimmedAudio.end(), audio.samples.begin() + 4800),
                    "audio offset trims exact resampled stereo sample frames");
        ok &= check(audio.channels == 2 && audio.sampleRate == 48'000 && !audio.samples.empty(),
                    "FFmpeg audio decode and resample");
        dayo::core::AudioExportRequest exportRequest;
        exportRequest.source = mediaPath;
        exportRequest.destination = exportPath;
        exportRequest.overwrite = true;
        double exportRatio = 0.0;
        const auto exportResult = dayo::core::exportM4a(
            exportRequest, [&](const dayo::core::AudioExportProgress& progress) { exportRatio = progress.ratio(); });
        ok &= check(dayo::core::canExportM4a() && exportResult.encodedSamples > 0 && exportRatio >= 0.99 &&
                        std::filesystem::exists(exportPath),
                    "streaming AAC M4A export");
        ok &= check(exportResult.encodedSamples == 4800 && std::abs(exportResult.durationSeconds - 0.1) < 1e-8,
                    "partial AAC frame reports only valid samples");
        dayo::core::MediaFile exportedMedia(exportPath);
        ok &= check(exportedMedia.info().hasAudio && !exportedMedia.info().hasVideo &&
                        exportedMedia.info().durationSeconds > 0.05 && exportedMedia.info().durationSeconds < 0.2,
                    "M4A export round trip metadata");
        const auto exportedAudio = exportedMedia.decodeAudio();
        ok &= check(exportedAudio.sampleRate == 48'000 && exportedAudio.channels == 2 && !exportedAudio.samples.empty(),
                    "M4A export round trip decode");
        dayo::core::VideoExportRequest videoRequest;
        videoRequest.destination = videoPath;
        videoRequest.width = 64;
        videoRequest.height = 48;
        videoRequest.fps = 10.0;
        videoRequest.includeAudio = true;
        videoRequest.overwrite = true;
        dayo::core::VideoExporter videoExporter(videoRequest);
        videoExporter.writeAudio(audio.samples, audio.sampleRate, audio.channels);
        for (std::uint8_t value : {std::uint8_t{32}, std::uint8_t{96}, std::uint8_t{192}}) {
            dayo::core::ImageRgba8 image;
            image.width = videoRequest.width;
            image.height = videoRequest.height;
            image.pixels.resize(static_cast<std::size_t>(image.width) * image.height * 4U, value);
            for (std::size_t index = 3; index < image.pixels.size(); index += 4)
                image.pixels[index] = 255;
            videoExporter.writeVideoFrame(image);
        }
        const auto videoResult = videoExporter.finish();
        ok &=
            check(dayo::core::canExportVideo() && videoResult.encodedFrames == 3 && std::filesystem::exists(videoPath),
                  "streaming H.264 MP4 export");
        dayo::core::MediaFile exportedVideo(videoPath);
        ok &= check(exportedVideo.info().hasVideo && exportedVideo.info().hasAudio &&
                        exportedVideo.info().videoWidth == 64 && exportedVideo.info().videoHeight == 48 &&
                        std::abs(exportedVideo.info().durationSeconds - 0.3) < 0.03,
                    "MP4 export round trip metadata");
        const auto exportedFrame = exportedVideo.decodeVideoFrame(0.1);
        ok &= check(exportedFrame.width == 64 && exportedFrame.height == 48 && !exportedFrame.pixels.empty(),
                    "MP4 export round trip decode");
        const auto exportedVideoAudio = exportedVideo.decodeAudio();
        ok &= check(exportedVideoAudio.sampleRate == 48'000 && exportedVideoAudio.channels == 2 &&
                        !exportedVideoAudio.samples.empty(),
                    "MP4 video audio round trip decode");
        dayo::core::Scene backgroundScene;
        backgroundScene.setBackgroundScreenSource(dayo::core::ScreenTextureSource::backgroundImage);
        backgroundScene.setMedia(mediaPath);
        ok &= check(backgroundScene.background().screenSource == dayo::core::ScreenTextureSource::backgroundImage,
                    "audio-only media preserves the selected background source");
#endif
        std::error_code mediaError;
        std::filesystem::remove(mediaPath, mediaError);
        std::filesystem::remove(exportPath, mediaError);
        std::filesystem::remove(videoPath, mediaError);
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: media: " << exception.what() << '\n';
        ok = false;
    }
    try {
        dayo::core::PmxModel physicsModel;
        dayo::core::PmxRigidBody falling;
        falling.shape = 0;
        falling.size = {0.5F, 0.5F, 0.5F};
        falling.position = {0.0F, 2.0F, 0.0F};
        falling.mass = 1.0F;
        falling.mode = 1;
        // MikuMikuDayo convention: the raw mask is Bullet's allowed mask,
        // so 0xffff collides with every group including the floor.
        falling.collisionMask = 0xFFFFU;
        falling.bone = 0;
        physicsModel.rigidBodies.push_back(falling);
        dayo::core::MmdPhysics physics(physicsModel);
#if LIBMMD_HAS_BULLET
        ok &= check(physics.available() && physics.bodyCount() == 1, "Bullet PMX body creation");
        const auto before = physics.bodyTransform(0);
        for (int i = 0; i < 60; ++i)
            physics.step(1.0F / 60.0F);
        const auto after = physics.bodyTransform(0);
        ok &= check(after.position[1] < before.position[1], "Bullet gravity simulation");
        physics.setFloorCollision(true);
        physics.reset();
        for (int i = 0; i < 120; ++i)
            physics.step(1.0F / 60.0F);
        ok &= check(physics.bodyTransform(0).position[1] > -0.1F, "PMX collision mask permits Bullet floor collision");
        physics.setGravityNoise(1.0F, 2.0F);
        physicsModel.vertices.resize(1);
        physicsModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        physicsModel.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        physicsModel.vertices[0].bones[0] = 0;
        dayo::core::PmxBone rootBone;
        rootBone.position = {0.0F, 2.0F, 0.0F};
        physicsModel.bones.push_back(rootBone);
        dayo::core::MmdPhysics animatedPhysics(physicsModel);
        dayo::core::MmdAnimator physicalAnimator(physicsModel);
        physicalAnimator.setPhysics(&animatedPhysics);
        const auto physicalBefore = physicalAnimator.evaluate(0.0F, 0.0F);
        const auto physicalAfter = physicalAnimator.evaluate(1.0F, 1.0F / 30.0F);
        ok &= check(physicalAfter.vertices[0].position[1] < physicalBefore.vertices[0].position[1],
                    "Bullet body drives PMX bone skinning");

        dayo::core::PmxModel alignedModel;
        alignedModel.vertices.resize(2);
        alignedModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        alignedModel.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        alignedModel.vertices[0].bones[0] = 0;
        alignedModel.vertices[1] = alignedModel.vertices[0];
        alignedModel.vertices[1].position = {1.0F, 2.0F, 0.0F};
        dayo::core::PmxBone alignedBone;
        alignedBone.name = "aligned";
        alignedBone.position = {0.0F, 2.0F, 0.0F};
        alignedModel.bones.push_back(alignedBone);
        dayo::core::PmxRigidBody alignedBody;
        alignedBody.shape = 0;
        alignedBody.size = {0.5F, 0.5F, 0.5F};
        alignedBody.position = {0.0F, 2.0F, 0.0F};
        alignedBody.bone = 0;
        alignedBody.mass = 1.0F;
        alignedBody.mode = 2;
        alignedBody.collisionMask = 0;
        alignedModel.rigidBodies.push_back(alignedBody);
        dayo::core::MmdPhysics alignedPhysics(alignedModel);
        dayo::core::MmdAnimator alignedAnimator(alignedModel);
        alignedAnimator.setPhysics(&alignedPhysics);
        const auto alignedBefore = alignedAnimator.evaluate(0.0F, 0.0F);
        const auto alignedBodyBefore = alignedPhysics.bodyTransform(0);
        alignedPhysics.applyImpulse(0, {}, {0.0F, 0.0F, 10.0F}, false);
        const auto alignedAfter = alignedAnimator.evaluate(1.0F, 1.0F / 30.0F);
        const auto alignedBodyAfter = alignedPhysics.bodyTransform(0);
        ok &=
            check(alignedBodyAfter.position[1] < alignedBodyBefore.position[1] - 1e-3F &&
                      std::abs(alignedAfter.vertices[0].position[1] - alignedBefore.vertices[0].position[1]) < 1e-4F &&
                      std::abs(alignedAfter.vertices[1].position[1] - alignedBefore.vertices[1].position[1]) > 1e-4F,
                  "PMX mode 2 keeps the solver body position, preserves bone translation, and imports rotation");

        // DynamicAndBoneMerge keeps the animated global bone translation even
        // when the rigid body has a nonzero bind offset. A vertex at the bone
        // origin exposes that translation exactly while the second vertex
        // confirms that the simulated rotation is still imported.
        dayo::core::PmxModel offsetMode2Model;
        offsetMode2Model.vertices.resize(2);
        offsetMode2Model.vertices[0].position = {0.0F, 2.0F, 0.0F};
        offsetMode2Model.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        offsetMode2Model.vertices[0].bones[0] = 0;
        offsetMode2Model.vertices[1] = offsetMode2Model.vertices[0];
        offsetMode2Model.vertices[1].position = {1.0F, 2.0F, 0.0F};
        dayo::core::PmxBone offsetMode2Bone;
        offsetMode2Bone.name = "offset";
        offsetMode2Bone.position = {0.0F, 2.0F, 0.0F};
        offsetMode2Model.bones.push_back(offsetMode2Bone);
        dayo::core::PmxRigidBody offsetMode2Body;
        offsetMode2Body.shape = 0;
        offsetMode2Body.size = {0.5F, 0.5F, 0.5F};
        offsetMode2Body.position = {0.0F, 2.5F, 0.0F};
        offsetMode2Body.bone = 0;
        offsetMode2Body.mass = 1.0F;
        offsetMode2Body.mode = 2;
        offsetMode2Body.collisionMask = 0;
        offsetMode2Model.rigidBodies.push_back(offsetMode2Body);
        dayo::core::MmdPhysics offsetMode2Physics(offsetMode2Model);
        dayo::core::MmdAnimator offsetMode2Animator(offsetMode2Model);
        offsetMode2Animator.setPhysics(&offsetMode2Physics);
        const auto offsetMode2Before = offsetMode2Animator.evaluate(0.0F, 0.0F);
        offsetMode2Physics.applyImpulse(0, {}, {0.0F, 0.0F, 10.0F}, false);
        const auto offsetMode2Frame = offsetMode2Animator.evaluate(1.0F, 1.0F / 30.0F);
        const auto quatMultiply = [](const dayo::core::Float4& left, const dayo::core::Float4& right) {
            return dayo::core::Float4{
                left[3] * right[0] + left[0] * right[3] + left[1] * right[2] - left[2] * right[1],
                left[3] * right[1] - left[0] * right[2] + left[1] * right[3] + left[2] * right[0],
                left[3] * right[2] + left[0] * right[1] - left[1] * right[0] + left[2] * right[3],
                left[3] * right[3] - left[0] * right[0] - left[1] * right[1] - left[2] * right[2],
            };
        };
        const auto quatConjugate = [](const dayo::core::Float4& value) {
            return dayo::core::Float4{-value[0], -value[1], -value[2], value[3]};
        };
        const auto quatRotate = [&](const dayo::core::Float4& rotation, const dayo::core::Float3& value) {
            const dayo::core::Float4 rotated =
                quatMultiply(rotation, quatMultiply({value[0], value[1], value[2], 0.0F}, quatConjugate(rotation)));
            return dayo::core::Float3{rotated[0], rotated[1], rotated[2]};
        };
        // Without animation the animated bone position stays at its bind
        // position, independent of the rigid body's rotated offset.
        const dayo::core::Float3 expectedOffsetBone{0.0F, 2.0F, 0.0F};
        const auto& offsetBoneVertex = offsetMode2Frame.vertices[0].position;
        const auto offsetBoneError =
            std::sqrt((offsetBoneVertex[0] - expectedOffsetBone[0]) * (offsetBoneVertex[0] - expectedOffsetBone[0]) +
                      (offsetBoneVertex[1] - expectedOffsetBone[1]) * (offsetBoneVertex[1] - expectedOffsetBone[1]) +
                      (offsetBoneVertex[2] - expectedOffsetBone[2]) * (offsetBoneVertex[2] - expectedOffsetBone[2]));
        const auto& offsetTipBefore = offsetMode2Before.vertices[1].position;
        const auto& offsetTipAfter = offsetMode2Frame.vertices[1].position;
        const auto offsetTipMovement =
            std::sqrt((offsetTipAfter[0] - offsetTipBefore[0]) * (offsetTipAfter[0] - offsetTipBefore[0]) +
                      (offsetTipAfter[1] - offsetTipBefore[1]) * (offsetTipAfter[1] - offsetTipBefore[1]) +
                      (offsetTipAfter[2] - offsetTipBefore[2]) * (offsetTipAfter[2] - offsetTipBefore[2]));
        ok &= check(offsetBoneError < 1e-3F && offsetTipMovement > 1e-4F,
                    "PMX mode 2 with body offset preserves animated translation and imports rotation");

        // Nested mode 2 bodies must preserve each bone's animated global
        // translation even after a parent receives a physics rotation.
        dayo::core::PmxModel nestedMode2Model;
        nestedMode2Model.vertices.resize(1);
        nestedMode2Model.vertices[0].position = {0.0F, 2.0F, 0.0F};
        nestedMode2Model.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        nestedMode2Model.vertices[0].bones[0] = 2;
        nestedMode2Model.bones.resize(3);
        nestedMode2Model.bones[0].name = "hip";
        nestedMode2Model.bones[1].name = "parentSkirt";
        nestedMode2Model.bones[1].position = {0.0F, 1.0F, 0.0F};
        nestedMode2Model.bones[1].parent = 0;
        nestedMode2Model.bones[2].name = "childSkirt";
        nestedMode2Model.bones[2].position = {0.0F, 2.0F, 0.0F};
        nestedMode2Model.bones[2].parent = 1;
        dayo::core::PmxRigidBody hipBody;
        hipBody.shape = 0;
        hipBody.size = {0.2F, 0.2F, 0.2F};
        hipBody.position = {0.0F, 0.0F, 0.0F};
        hipBody.bone = 0;
        hipBody.collisionMask = 0;
        hipBody.mode = 0;
        nestedMode2Model.rigidBodies.push_back(hipBody);
        auto parentMode2Body = hipBody;
        parentMode2Body.position = {0.0F, 1.0F, 0.0F};
        parentMode2Body.bone = 1;
        parentMode2Body.mass = 1.0F;
        parentMode2Body.mode = 2;
        nestedMode2Model.rigidBodies.push_back(parentMode2Body);
        auto childMode2Body = parentMode2Body;
        childMode2Body.position = {0.0F, 2.0F, 0.0F};
        childMode2Body.bone = 2;
        nestedMode2Model.rigidBodies.push_back(childMode2Body);
        dayo::core::MmdPhysics nestedMode2Physics(nestedMode2Model);
        nestedMode2Physics.setGravity({0.0F, 0.0F, 0.0F});
        dayo::core::MmdAnimator nestedMode2Animator(nestedMode2Model);
        nestedMode2Animator.setPhysics(&nestedMode2Physics);
        static_cast<void>(nestedMode2Animator.evaluate(0.0F, 0.0F));
        nestedMode2Physics.applyImpulse(1, {}, {0.0F, 0.0F, 8.0F}, false);
        const auto nestedMode2Frame = nestedMode2Animator.evaluate(1.0F, 1.0F / 30.0F);
        const auto parentMode2Pose = nestedMode2Physics.bodyTransform(1);
        const auto parentRotatedChildOffset = quatRotate(parentMode2Pose.rotation, {0.0F, 1.0F, 0.0F});
        const dayo::core::Float3 expectedChildCenter{0.0F, 2.0F, 0.0F};
        const auto& nestedMode2Vertex = nestedMode2Frame.vertices[0].position;
        const auto nestedMode2CenterError = std::sqrt(
            (nestedMode2Vertex[0] - expectedChildCenter[0]) * (nestedMode2Vertex[0] - expectedChildCenter[0]) +
            (nestedMode2Vertex[1] - expectedChildCenter[1]) * (nestedMode2Vertex[1] - expectedChildCenter[1]) +
            (nestedMode2Vertex[2] - expectedChildCenter[2]) * (nestedMode2Vertex[2] - expectedChildCenter[2]));
        ok &= check(nestedMode2CenterError < 1e-3F && std::abs(parentRotatedChildOffset[0]) > 1e-3F,
                    "nested mode 2 child preserves animated global translation");

        dayo::core::PmxModel skirtChainModel;
        skirtChainModel.vertices.resize(2);
        skirtChainModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        skirtChainModel.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        skirtChainModel.vertices[0].bones[0] = 1;
        skirtChainModel.vertices[1] = skirtChainModel.vertices[0];
        skirtChainModel.vertices[1].position = {0.0F, 3.0F, 0.0F};
        skirtChainModel.vertices[1].bones[0] = 2;
        skirtChainModel.bones.resize(3);
        skirtChainModel.bones[0].name = "root";
        skirtChainModel.bones[1].name = "skirt0";
        skirtChainModel.bones[1].position = {0.0F, 2.0F, 0.0F};
        skirtChainModel.bones[1].parent = 0;
        skirtChainModel.bones[2].name = "skirt1";
        skirtChainModel.bones[2].position = {0.0F, 3.0F, 0.0F};
        skirtChainModel.bones[2].parent = 1;
        dayo::core::PmxRigidBody skirtRoot;
        skirtRoot.shape = 0;
        skirtRoot.size = {0.2F, 0.2F, 0.2F};
        skirtRoot.position = {0.0F, 0.0F, 0.0F};
        skirtRoot.bone = 0;
        // MikuMikuDayo convention: the raw mask is Bullet's allowed mask,
        // so 0xffff lets every body in this chain collide.
        skirtRoot.collisionMask = 0xFFFFU;
        skirtChainModel.rigidBodies.push_back(skirtRoot);
        auto skirtMode2 = skirtRoot;
        skirtMode2.position = {0.0F, 2.0F, 0.0F};
        skirtMode2.bone = 1;
        skirtMode2.mass = 0.2F;
        skirtMode2.mode = 2;
        skirtChainModel.rigidBodies.push_back(skirtMode2);
        auto skirtMode1 = skirtMode2;
        skirtMode1.position = {0.0F, 3.0F, 0.0F};
        skirtMode1.bone = 2;
        skirtMode1.mode = 1;
        skirtChainModel.rigidBodies.push_back(skirtMode1);
        const auto addLockedJoint = [&skirtChainModel](std::int32_t bodyA, std::int32_t bodyB, float height) {
            dayo::core::PmxJoint joint;
            joint.bodyA = bodyA;
            joint.bodyB = bodyB;
            joint.position = {0.0F, height, 0.0F};
            joint.translationMinimum = {};
            joint.translationMaximum = {};
            joint.rotationMinimum = {};
            joint.rotationMaximum = {};
            skirtChainModel.joints.push_back(joint);
        };
        addLockedJoint(0, 1, 2.0F);
        addLockedJoint(1, 2, 3.0F);
        dayo::core::VmdMotion skirtChainMotion;
        skirtChainMotion.bones.reserve(300);
        for (std::uint32_t frame = 0; frame < 300; ++frame) {
            dayo::core::VmdBoneKey key;
            key.name = "root";
            key.frame = frame;
            const auto angle = (frame % 2 == 0 ? 0.35F : -0.35F);
            key.translation = {(frame % 2 == 0 ? 1.5F : -1.5F), (frame % 3 == 0 ? 0.75F : -0.75F), 0.0F};
            key.rotation = {0.0F, 0.0F, std::sin(angle * 0.5F), std::cos(angle * 0.5F)};
            skirtChainMotion.bones.push_back(key);
        }
        dayo::core::MmdPhysics skirtChainPhysics(skirtChainModel);
        dayo::core::MmdAnimator skirtChainAnimator(skirtChainModel);
        skirtChainAnimator.setMotion(&skirtChainMotion);
        skirtChainAnimator.setPhysics(&skirtChainPhysics);
        bool skirtChainStable = true;
        for (std::uint32_t frame = 0; frame < 300; ++frame) {
            const auto animated =
                skirtChainAnimator.evaluate(static_cast<float>(frame), frame == 0 ? 0.0F : 1.0F / 30.0F);
            const auto mode2Body = skirtChainPhysics.bodyTransform(1);
            const auto mode1Body = skirtChainPhysics.bodyTransform(2);
            const auto finiteVector = [](const auto& value) {
                return std::ranges::all_of(value, [](float component) { return std::isfinite(component); });
            };
            const auto bodyDistance = [](const auto& left, const auto& right) {
                const auto x = left.position[0] - right.position[0];
                const auto y = left.position[1] - right.position[1];
                const auto z = left.position[2] - right.position[2];
                return std::sqrt(x * x + y * y + z * z);
            };
            // Mode 2 bodies keep the solver position (upstream parity), so
            // exact bone alignment is not expected under violent shaking.
            // The chain must stay finite and connected instead.
            skirtChainStable = skirtChainStable && finiteVector(mode2Body.position) &&
                               finiteVector(mode1Body.position) && animated.vertices.size() == 2 &&
                               finiteVector(animated.vertices[0].position) &&
                               finiteVector(animated.vertices[1].position) && bodyDistance(mode2Body, mode1Body) < 2.5F;
            if (!skirtChainStable)
                break;
        }
        ok &= check(skirtChainStable,
                    "mode 0 to mode 2 to mode 1 locked skirt chain stays finite and connected during fast animation");

        // Regression test for skirts passing through thighs. A kinematic
        // thigh collider swings into a mode 2 / mode 1 skirt chain whose
        // groups are allowed to collide. The solver must push the skirt
        // aside; the thigh must not end up resting inside the skirt panel.
        // The previous mode 2 post-step snap-back discarded the contact
        // solution every frame, which this test catches.
        dayo::core::PmxModel skirtCollisionModel;
        skirtCollisionModel.vertices.resize(2);
        skirtCollisionModel.vertices[0].position = {0.3F, 1.45F, 0.3F};
        skirtCollisionModel.vertices[0].normal = {0.0F, 0.0F, 1.0F};
        skirtCollisionModel.vertices[0].bones[0] = 2;
        skirtCollisionModel.vertices[1].position = {0.3F, 0.9F, 0.35F};
        skirtCollisionModel.vertices[1].normal = {0.0F, 0.0F, 1.0F};
        skirtCollisionModel.vertices[1].bones[0] = 3;
        skirtCollisionModel.bones.resize(4);
        skirtCollisionModel.bones[0].name = "hip";
        skirtCollisionModel.bones[0].position = {0.0F, 2.0F, 0.0F};
        skirtCollisionModel.bones[1].name = "thigh";
        skirtCollisionModel.bones[1].position = {0.3F, 1.2F, 0.0F};
        skirtCollisionModel.bones[1].parent = 0;
        skirtCollisionModel.bones[2].name = "skirt";
        // Deliberately offset from the panel body below so the bone
        // rebuild covers the nonzero-offset path as well.
        skirtCollisionModel.bones[2].position = {0.3F, 1.6F, 0.3F};
        skirtCollisionModel.bones[2].parent = 0;
        skirtCollisionModel.bones[3].name = "skirtTip";
        skirtCollisionModel.bones[3].position = {0.3F, 1.0F, 0.35F};
        skirtCollisionModel.bones[3].parent = 2;
        const auto makeCollisionBody = [](std::uint8_t shape, dayo::core::Float3 size, dayo::core::Float3 position,
                                          std::int32_t bone, std::uint8_t group, std::uint8_t mode, float mass) {
            dayo::core::PmxRigidBody body;
            body.shape = shape;
            body.size = size;
            body.position = position;
            body.bone = bone;
            body.group = group;
            // MikuMikuDayo convention: 0xffff collides with every group.
            body.collisionMask = 0xFFFFU;
            body.mode = mode;
            body.mass = mass;
            body.linearDamping = 0.2F;
            body.angularDamping = 0.5F;
            return body;
        };
        skirtCollisionModel.rigidBodies.push_back(
            makeCollisionBody(1, {0.12F, 0.35F, 0.12F}, {0.3F, 1.2F, 0.0F}, 1, 1, 0, 0.0F));
        skirtCollisionModel.rigidBodies.push_back(
            makeCollisionBody(1, {0.1F, 0.08F, 0.1F}, {0.3F, 1.95F, 0.3F}, 0, 2, 0, 0.0F));
        skirtCollisionModel.rigidBodies.push_back(
            makeCollisionBody(1, {0.12F, 0.2F, 0.04F}, {0.3F, 1.5F, 0.3F}, 2, 3, 2, 0.3F));
        skirtCollisionModel.rigidBodies.push_back(
            makeCollisionBody(1, {0.1F, 0.15F, 0.04F}, {0.3F, 1.0F, 0.35F}, 3, 4, 1, 0.2F));
        const auto addLooseJoint = [&skirtCollisionModel](std::int32_t bodyA, std::int32_t bodyB,
                                                          dayo::core::Float3 position) {
            dayo::core::PmxJoint joint;
            joint.type = 0;
            joint.bodyA = bodyA;
            joint.bodyB = bodyB;
            joint.position = position;
            joint.rotation = {};
            // Rotation is locked so the panel stays axis-aligned and the
            // face-to-face gap below measures real penetration. Translation
            // stays free so contact can push the skirt aside.
            joint.translationMinimum = {-0.3F, -0.3F, -0.3F};
            joint.translationMaximum = {0.3F, 0.3F, 0.3F};
            joint.rotationMinimum = {};
            joint.rotationMaximum = {};
            joint.translationSpring = {};
            joint.rotationSpring = {};
            skirtCollisionModel.joints.push_back(joint);
        };
        addLooseJoint(1, 2, {0.3F, 1.8F, 0.3F});
        addLooseJoint(2, 3, {0.3F, 1.25F, 0.32F});
        dayo::core::VmdMotion skirtCollisionMotion;
        skirtCollisionMotion.bones.reserve(300);
        for (std::uint32_t frame = 0; frame < 300; ++frame) {
            dayo::core::VmdBoneKey key;
            key.name = "thigh";
            key.frame = frame;
            // Swing the thigh forward into the skirt panel and hold it there.
            const float swing = frame < 30 ? static_cast<float>(frame) / 30.0F : 1.0F;
            key.translation = {0.0F, 0.0F, 0.3F * swing};
            skirtCollisionMotion.bones.push_back(key);
        }
        dayo::core::MmdPhysics skirtCollisionPhysics(skirtCollisionModel);
        dayo::core::MmdAnimator skirtCollisionAnimator(skirtCollisionModel);
        skirtCollisionAnimator.setMotion(&skirtCollisionMotion);
        skirtCollisionAnimator.setPhysics(&skirtCollisionPhysics);
        const auto vectorFinite = [](const auto& value) {
            return std::ranges::all_of(value, [](float component) { return std::isfinite(component); });
        };
        const float initialSkirtZ = skirtCollisionPhysics.bodyTransform(2).position[2];
        const auto initialSkirtVertices = skirtCollisionAnimator.evaluate(0.0F, 0.0F).vertices;
        bool skirtCollisionFinite = true;
        float minThighSkirtGap = std::numeric_limits<float>::max();
        for (std::uint32_t frame = 0; frame < 300; ++frame) {
            const auto animated =
                skirtCollisionAnimator.evaluate(static_cast<float>(frame), frame == 0 ? 0.0F : 1.0F / 30.0F);
            const auto thigh = skirtCollisionPhysics.bodyTransform(0);
            const auto skirt = skirtCollisionPhysics.bodyTransform(2);
            skirtCollisionFinite = skirtCollisionFinite && vectorFinite(thigh.position) &&
                                   vectorFinite(skirt.position) && animated.vertices.size() == 2 &&
                                   vectorFinite(animated.vertices[0].position) &&
                                   vectorFinite(animated.vertices[1].position);
            if (!skirtCollisionFinite)
                break;
            if (frame < 60)
                continue;
            // Boxes meet face to face along z with half depths 0.12 + 0.04.
            // A negative gap is penetration of the thigh into the skirt panel.
            const float gap = (skirt.position[2] - 0.04F) - (thigh.position[2] + 0.12F);
            minThighSkirtGap = std::min(minThighSkirtGap, gap);
        }
        const auto finalSkirtZ = skirtCollisionPhysics.bodyTransform(2).position[2];
        const auto finalSkirtVertices = skirtCollisionAnimator.evaluate(299.0F, 0.0F).vertices;
        ok &= check(skirtCollisionFinite, "thigh versus skirt collision stays finite");
        ok &= check(finalSkirtZ - initialSkirtZ > 0.05F, "thigh contact pushes the mode 2 skirt panel aside");
        ok &= check(minThighSkirtGap > -0.05F, "mode 2 skirt never contains the thigh collider");
        ok &= check(finalSkirtVertices.size() == 2 && initialSkirtVertices.size() == 2 &&
                        finalSkirtVertices[1].position[2] - initialSkirtVertices[1].position[2] > 0.05F,
                    "skinned mode 1 skirt tip follows the pushed chain");

        const auto transformError = [](const dayo::core::PhysicsTransform& left,
                                       const dayo::core::PhysicsTransform& right) {
            float error = 0.0F;
            for (std::size_t component = 0; component < left.position.size(); ++component)
                error = std::max(error, std::abs(left.position[component] - right.position[component]));
            float rotationDot = 0.0F;
            for (std::size_t component = 0; component < left.rotation.size(); ++component)
                rotationDot += left.rotation[component] * right.rotation[component];
            error = std::max(error, 1.0F - std::clamp(std::abs(rotationDot), 0.0F, 1.0F));
            return error;
        };

        dayo::core::MmdPhysics referenceRefreshPhysics(skirtCollisionModel);
        dayo::core::MmdPhysics highRefreshPhysics(skirtCollisionModel);
        dayo::core::MmdAnimator referenceRefreshAnimator(skirtCollisionModel);
        dayo::core::MmdAnimator highRefreshAnimator(skirtCollisionModel);
        referenceRefreshAnimator.setMotion(&skirtCollisionMotion);
        referenceRefreshAnimator.setPhysics(&referenceRefreshPhysics);
        highRefreshAnimator.setMotion(&skirtCollisionMotion);
        highRefreshAnimator.setPhysics(&highRefreshPhysics);
        float refreshIntervalError = 0.0F;
        for (std::uint32_t frame = 0; frame <= 120; ++frame) {
            const auto referenceDelta = frame == 0 ? 0.0F : 1.0F / 30.0F;
            static_cast<void>(referenceRefreshAnimator.evaluate(static_cast<float>(frame), referenceDelta));
            const auto highRefreshDelta = frame == 0 ? 0.0F : 1.0F / 144.0F;
            static_cast<void>(highRefreshAnimator.evaluate(static_cast<float>(frame), highRefreshDelta));
            for (std::size_t body = 0; body < skirtCollisionModel.rigidBodies.size(); ++body) {
                refreshIntervalError =
                    std::max(refreshIntervalError, transformError(referenceRefreshPhysics.bodyTransform(body),
                                                                  highRefreshPhysics.bodyTransform(body)));
            }
        }
        ok &= check(refreshIntervalError < 1e-4F, "PMX physics is independent of preview refresh interval");

        dayo::core::MmdPhysics expectedSequencePhysics(skirtCollisionModel);
        dayo::core::MmdPhysics sampledSequencePhysics(skirtCollisionModel);
        dayo::core::MmdAnimator expectedSequenceAnimator(skirtCollisionModel);
        dayo::core::MmdAnimator sampledSequenceAnimator(skirtCollisionModel);
        expectedSequenceAnimator.setMotion(&skirtCollisionMotion);
        expectedSequenceAnimator.setPhysics(&expectedSequencePhysics);
        sampledSequenceAnimator.setMotion(&skirtCollisionMotion);
        sampledSequenceAnimator.setPhysics(&sampledSequencePhysics);
        static_cast<void>(expectedSequenceAnimator.evaluate(0.0F, 0.0F));
        static_cast<void>(expectedSequenceAnimator.evaluate(1.0F, 1.0F / 30.0F));
        float previousSampleFrame = 0.0F;
        for (const float sampleFrame : {0.0F, 1.0F}) {
            const float physicsDelta = std::max(sampleFrame - previousSampleFrame, 0.0F) / 30.0F;
            static_cast<void>(sampledSequenceAnimator.evaluate(sampleFrame, physicsDelta));
            previousSampleFrame = sampleFrame;
        }
        float sequenceDeltaError = 0.0F;
        for (std::size_t body = 0; body < skirtCollisionModel.rigidBodies.size(); ++body)
            sequenceDeltaError =
                std::max(sequenceDeltaError, transformError(expectedSequencePhysics.bodyTransform(body),
                                                            sampledSequencePhysics.bodyTransform(body)));
        ok &= check(sequenceDeltaError < 1e-4F, "sequence renderer supplies frame-derived PMX physics delta");

        // Teto-pattern collision masks under the MikuMikuDayo convention:
        // legs use group 0 / mask 0xffff and collide with everything, while
        // skirt panels use groups 14-15 / mask 0x3fff and collide with the
        // body but never with each other. Measured on Tda式重音テトTypeS
        // (100 rigid bodies: 84 mode 1, 0 mode 2). Zero gravity isolates the
        // contact response so overlap can only resolve via collision.
        dayo::core::PmxModel tetoMaskModel;
        const auto makeMaskBody = [](std::uint8_t group, std::uint16_t mask, std::uint8_t mode,
                                     dayo::core::Float3 position, float mass, dayo::core::Float3 size) {
            dayo::core::PmxRigidBody body;
            body.shape = 1;
            body.size = size;
            body.position = position;
            body.group = group;
            body.collisionMask = mask;
            body.mode = mode;
            body.mass = mass;
            body.linearDamping = 1.0F;
            body.angularDamping = 1.0F;
            return body;
        };
        tetoMaskModel.rigidBodies.push_back(makeMaskBody(0, 0xFFFFU, 0, {0.0F, 1.0F, 0.0F}, 0.0F, {0.2F, 0.2F, 0.2F}));
        tetoMaskModel.rigidBodies.push_back(
            makeMaskBody(14, 0x3FFFU, 1, {0.25F, 1.0F, 0.0F}, 0.5F, {0.15F, 0.15F, 0.15F}));
        tetoMaskModel.rigidBodies.push_back(
            makeMaskBody(15, 0x3FFFU, 1, {0.45F, 1.0F, 0.0F}, 0.5F, {0.15F, 0.15F, 0.15F}));
        dayo::core::MmdPhysics tetoMaskPhysics(tetoMaskModel);
        tetoMaskPhysics.setGravity({0.0F, 0.0F, 0.0F});
        for (int step = 0; step < 120; ++step)
            tetoMaskPhysics.step(1.0F / 30.0F);
        const auto tetoLeg = tetoMaskPhysics.bodyTransform(0);
        const auto tetoSkirtA = tetoMaskPhysics.bodyTransform(1);
        const auto tetoSkirtB = tetoMaskPhysics.bodyTransform(2);
        const auto tetoLegSkirtGap = (tetoSkirtA.position[0] - 0.15F) - (tetoLeg.position[0] + 0.2F);
        const auto tetoSkirtOverlap = (tetoSkirtA.position[0] + 0.15F) - (tetoSkirtB.position[0] - 0.15F);
        ok &= check(vectorFinite(tetoLeg.position) && vectorFinite(tetoSkirtA.position) &&
                        vectorFinite(tetoSkirtB.position),
                    "teto-pattern mask collision stays finite");
        ok &= check(tetoLegSkirtGap > -0.05F, "leg collider pushes the overlapping skirt panel out");
        ok &= check(std::abs(tetoSkirtB.position[0] - 0.45F) < 1e-3F && tetoSkirtOverlap > 0.0F,
                    "skirt panels keep their exclusion and stay interpenetrated");
        dayo::core::PmxModel seekModel;
        seekModel.vertices.resize(1);
        seekModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        seekModel.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        seekModel.vertices[0].bones[0] = 1;
        seekModel.bones.resize(2);
        seekModel.bones[0].name = "root";
        seekModel.bones[0].position = {0.0F, 0.0F, 0.0F};
        seekModel.bones[1].name = "dynamic";
        seekModel.bones[1].position = {0.0F, 2.0F, 0.0F};
        seekModel.bones[1].parent = 0;
        dayo::core::PmxRigidBody seekAnchor;
        seekAnchor.shape = 0;
        seekAnchor.size = {0.5F, 0.5F, 0.5F};
        seekAnchor.position = {0.0F, 0.0F, 0.0F};
        seekAnchor.bone = 0;
        seekAnchor.collisionMask = 0;
        seekModel.rigidBodies.push_back(seekAnchor);
        auto seekDynamic = seekAnchor;
        seekDynamic.position = {0.0F, 2.0F, 0.0F};
        seekDynamic.bone = 1;
        seekDynamic.mass = 1.0F;
        seekDynamic.mode = 1;
        seekModel.rigidBodies.push_back(seekDynamic);
        dayo::core::PmxJoint seekJoint;
        seekJoint.bodyA = 0;
        seekJoint.bodyB = 1;
        seekJoint.position = {0.0F, 2.0F, 0.0F};
        seekJoint.translationMinimum = {-100.0F, -100.0F, -100.0F};
        seekJoint.translationMaximum = {100.0F, 100.0F, 100.0F};
        seekJoint.rotationMinimum = {-100.0F, -100.0F, -100.0F};
        seekJoint.rotationMaximum = {100.0F, 100.0F, 100.0F};
        seekModel.joints.push_back(seekJoint);
        dayo::core::MmdPhysics seekPhysics(seekModel);
        dayo::core::MmdAnimator seekAnimator(seekModel);
        dayo::core::VmdMotion seekMotion;
        dayo::core::VmdBoneKey seekStart;
        seekStart.name = "root";
        seekStart.frame = 0;
        dayo::core::VmdBoneKey seekTarget = seekStart;
        seekTarget.frame = 1047;
        seekTarget.translation = {0.0F, 3.0F, 0.0F};
        seekMotion.bones = {seekStart, seekTarget};
        seekAnimator.setMotion(&seekMotion);
        seekAnimator.setPhysics(&seekPhysics);
        static_cast<void>(seekAnimator.evaluate(0.0F, 0.0F));
        static_cast<void>(seekAnimator.evaluate(1.0F, 1.0F / 30.0F));
        const auto seekMoved = seekPhysics.bodyTransform(1);
        static_cast<void>(seekAnimator.evaluate(1047.0F, 0.0F));
        const auto seekResetAnchor = seekPhysics.bodyTransform(0);
        const auto seekResetDynamic = seekPhysics.bodyTransform(1);
        ok &= check(seekMoved.position[1] < 2.0F && std::abs(seekResetAnchor.position[1] - 3.0F) < 1e-4F &&
                        std::abs(seekResetDynamic.position[1] - 5.0F) < 1e-4F,
                    "forward timeline seek aligns Bullet state to the target bone pose");

        dayo::core::PmxModel jointModel;
        jointModel.vertices.resize(1);
        jointModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        jointModel.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        jointModel.vertices[0].bones[0] = 1;
        jointModel.bones.resize(2);
        jointModel.bones[0].name = "root";
        jointModel.bones[1].name = "dynamic";
        jointModel.bones[1].position = {0.0F, 2.0F, 0.0F};
        jointModel.bones[1].parent = 0;
        dayo::core::PmxRigidBody anchor;
        anchor.shape = 0;
        anchor.size = {0.5F, 0.5F, 0.5F};
        anchor.position = {0.0F, 0.0F, 0.0F};
        anchor.bone = 0;
        anchor.collisionMask = 0;
        jointModel.rigidBodies.push_back(anchor);
        auto dynamic = anchor;
        dynamic.position = {0.0F, 2.0F, 0.0F};
        dynamic.bone = 1;
        dynamic.mass = 1.0F;
        dynamic.mode = 1;
        jointModel.rigidBodies.push_back(dynamic);
        dayo::core::PmxJoint joint;
        joint.bodyA = 0;
        joint.bodyB = 1;
        joint.position = {0.0F, 2.0F, 0.0F};
        joint.translationMinimum = {-100.0F, -100.0F, -100.0F};
        joint.translationMaximum = {100.0F, 100.0F, 100.0F};
        joint.rotationMinimum = {-100.0F, -100.0F, -100.0F};
        joint.rotationMaximum = {100.0F, 100.0F, 100.0F};
        jointModel.joints.push_back(joint);
        dayo::core::MmdPhysics jointPhysics(jointModel);
        ok &= check(jointPhysics.available() && jointPhysics.bodyCount() == 2 && jointPhysics.jointCount() == 1,
                    "Bullet keeps a valid PMX joint constraint");
        dayo::core::MmdAnimator jointAnimator(jointModel);
        jointAnimator.setPhysics(&jointPhysics);
        const auto jointBefore = jointAnimator.evaluate(0.0F, 0.0F);
        const auto jointAfter = jointAnimator.evaluate(1.0F, 1.0F / 30.0F);
        ok &= check(jointAfter.vertices[0].position[1] < jointBefore.vertices[0].position[1],
                    "Bullet joint model still drives a dynamic PMX bone");

        auto disabledBodyJointModel = jointModel;
        disabledBodyJointModel.rigidBodies[0].physicsEnabled = false;
        dayo::core::MmdPhysics disabledBodyJointPhysics(disabledBodyJointModel);
        ok &= check(disabledBodyJointPhysics.bodyCount() == 2 && disabledBodyJointPhysics.jointCount() == 0,
                    "Bullet skips joints attached to disabled PMX bodies");

        auto invalidShapeJointModel = jointModel;
        invalidShapeJointModel.rigidBodies[0].shape = 0;
        invalidShapeJointModel.rigidBodies[0].size = {0.0F, 0.0F, 0.0F};
        dayo::core::MmdPhysics invalidShapeJointPhysics(invalidShapeJointModel);
        ok &= check(invalidShapeJointPhysics.bodyCount() == 2 && invalidShapeJointPhysics.jointCount() == 0,
                    "Bullet skips joints attached to unusable PMX shapes");

        dayo::core::PmxModel invalidInertiaModel;
        dayo::core::PmxRigidBody invalidInertiaBody;
        invalidInertiaBody.shape = 0;
        invalidInertiaBody.size = {0.0F, 0.0F, 0.0F};
        invalidInertiaBody.mass = 2.0F;
        invalidInertiaBody.mode = 1;
        invalidInertiaModel.rigidBodies.push_back(invalidInertiaBody);
        auto invalidInertiaAnchor = invalidInertiaBody;
        invalidInertiaAnchor.mass = 0.0F;
        invalidInertiaAnchor.mode = 0;
        invalidInertiaModel.rigidBodies.push_back(invalidInertiaAnchor);
        dayo::core::PmxJoint invalidInertiaJoint;
        invalidInertiaJoint.bodyA = 0;
        invalidInertiaJoint.bodyB = 1;
        invalidInertiaModel.joints.push_back(invalidInertiaJoint);
        dayo::core::MmdPhysics invalidInertiaPhysics(invalidInertiaModel);
        ok &= check(invalidInertiaPhysics.bodyCount() == 2 && invalidInertiaPhysics.jointCount() == 0,
                    "invalid inertia body uses zero effective mass and skips its constraint");
        ok &= check(invalidInertiaPhysics.bodyMode(0) == 0 && invalidInertiaPhysics.bodyMode(1) == 0,
                    "invalid inertia body exposes its sanitized kinematic mode");

        auto nonFinitePhysicsModel = invalidInertiaModel;
        nonFinitePhysicsModel.rigidBodies[0].linearDamping = std::numeric_limits<float>::quiet_NaN();
        bool rejectedNonFinitePhysics = false;
        try {
            dayo::core::MmdPhysics rejectedPhysics(nonFinitePhysicsModel);
            static_cast<void>(rejectedPhysics);
        } catch (const std::runtime_error&) {
            rejectedNonFinitePhysics = true;
        }
        ok &= check(rejectedNonFinitePhysics, "PMX physics rejects non-finite damping before Bullet");

        // PMX leaves unused dimensions at zero for spheres (Y/Z) and
        // capsules (Z). Those values are valid and must not erase the body
        // or downgrade its dynamic mode. A box still requires all dimensions.
        dayo::core::PmxModel shapeAwareModel;
        dayo::core::PmxRigidBody capsuleStatic;
        capsuleStatic.shape = 2;
        capsuleStatic.size = {0.5F, 1.0F, 0.0F};
        capsuleStatic.mode = 0;
        capsuleStatic.collisionMask = 0x82E0U;
        shapeAwareModel.rigidBodies.push_back(capsuleStatic);
        auto capsuleDynamic = capsuleStatic;
        capsuleDynamic.mode = 1;
        capsuleDynamic.mass = 1.0F;
        shapeAwareModel.rigidBodies.push_back(capsuleDynamic);
        auto capsuleAnimated = capsuleDynamic;
        capsuleAnimated.mode = 2;
        shapeAwareModel.rigidBodies.push_back(capsuleAnimated);
        dayo::core::PmxRigidBody sphereDynamic;
        sphereDynamic.shape = 0;
        sphereDynamic.size = {0.5F, 0.0F, 0.0F};
        sphereDynamic.mode = 1;
        sphereDynamic.mass = 1.0F;
        sphereDynamic.collisionMask = 0x82E0U;
        shapeAwareModel.rigidBodies.push_back(sphereDynamic);
        dayo::core::PmxRigidBody invalidBox = sphereDynamic;
        invalidBox.shape = 1;
        invalidBox.size = {0.5F, 0.5F, 0.0F};
        shapeAwareModel.rigidBodies.push_back(invalidBox);
        dayo::core::PmxJoint shapeAwareJoint;
        shapeAwareJoint.bodyA = 1;
        shapeAwareJoint.bodyB = 2;
        shapeAwareModel.joints.push_back(shapeAwareJoint);
        dayo::core::MmdPhysics shapeAwarePhysics(shapeAwareModel);
        ok &= check(shapeAwarePhysics.bodyCount() == 5 && shapeAwarePhysics.bodyMode(0) == 0 &&
                        shapeAwarePhysics.bodyMode(1) == 1 && shapeAwarePhysics.bodyMode(2) == 2 &&
                        shapeAwarePhysics.bodyMode(3) == 1 && shapeAwarePhysics.bodyMode(4) == 0,
                    "PMX sphere and capsule zero unused dimensions preserve body modes");
        ok &= check(shapeAwarePhysics.jointCount() == 1,
                    "PMX joint remains when capsule bodies use zero unused dimensions");
        invalidInertiaModel.bones.resize(1);
        invalidInertiaModel.bones[0].position = {0.0F, 2.0F, 0.0F};
        invalidInertiaModel.vertices.resize(1);
        invalidInertiaModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        invalidInertiaModel.vertices[0].bones[0] = 0;
        invalidInertiaModel.rigidBodies[0].bone = 0;
        invalidInertiaModel.rigidBodies[0].position = {0.0F, 2.0F, 0.0F};
        invalidInertiaModel.rigidBodies[1].bone = 0;
        invalidInertiaModel.rigidBodies[1].position = {0.0F, 2.0F, 0.0F};
        dayo::core::MmdPhysics sanitizedPhysics(invalidInertiaModel);
        dayo::core::MmdAnimator sanitizedAnimator(invalidInertiaModel);
        sanitizedAnimator.setPhysics(&sanitizedPhysics);
        const auto sanitizedBefore = sanitizedAnimator.evaluate(0.0F, 0.0F);
        const auto sanitizedAfter = sanitizedAnimator.evaluate(1.0F, 1.0F / 30.0F);
        ok &= check(std::abs(sanitizedAfter.vertices[0].position[1] - sanitizedBefore.vertices[0].position[1]) < 1e-4F,
                    "sanitized dynamic body does not snap its PMX bone");

        dayo::core::PmxModel postPhysicsModel;
        postPhysicsModel.metadata.modelName = "synthetic-post-physics-ik-model";
        postPhysicsModel.vertices.resize(1);
        postPhysicsModel.vertices[0].position = {1.0F, 1.0F, 0.0F};
        postPhysicsModel.vertices[0].normal = {0.0F, 0.0F, 1.0F};
        postPhysicsModel.vertices[0].bones[0] = 1;
        postPhysicsModel.bones.resize(4);
        postPhysicsModel.bones[0].name = "root";
        postPhysicsModel.bones[1].name = "post-link";
        postPhysicsModel.bones[1].position = {0.0F, 1.0F, 0.0F};
        postPhysicsModel.bones[1].parent = 0;
        postPhysicsModel.bones[2].name = "post-effector";
        postPhysicsModel.bones[2].position = {1.0F, 1.0F, 0.0F};
        postPhysicsModel.bones[2].parent = 1;
        postPhysicsModel.bones[3].name = "post-ik";
        postPhysicsModel.bones[3].position = {0.0F, 2.0F, 0.0F};
        postPhysicsModel.bones[3].parent = 0;
        postPhysicsModel.bones[3].flags = 0x1020U;
        postPhysicsModel.bones[3].ikTarget = 2;
        postPhysicsModel.bones[3].ikLoopCount = 8;
        postPhysicsModel.bones[3].ikLimitAngle = std::numbers::pi_v<float> * 0.5F;
        postPhysicsModel.bones[3].ikLinks.push_back({1, false, {}, {}});
        dayo::core::PmxRigidBody postPhysicsBody;
        postPhysicsBody.shape = 0;
        postPhysicsBody.size = {0.25F, 0.25F, 0.25F};
        postPhysicsBody.position = {0.0F, 2.0F, 0.0F};
        postPhysicsBody.bone = 3;
        postPhysicsBody.mass = 1.0F;
        postPhysicsBody.mode = 1;
        postPhysicsBody.collisionMask = 0;
        postPhysicsModel.rigidBodies.push_back(postPhysicsBody);
        dayo::core::MmdPhysics postPhysics(postPhysicsModel);
        postPhysics.setGravity({9.8F, -9.8F, 0.0F});
        dayo::core::MmdAnimator postPhysicsAnimator(postPhysicsModel);
        postPhysicsAnimator.setPhysics(&postPhysics);
        const auto postBodyBefore = postPhysics.bodyTransform(0);
        const auto postPhysicsBefore = postPhysicsAnimator.evaluate(0.0F, 0.0F);
        const auto postPhysicsAfter = postPhysicsAnimator.evaluate(1.0F, 1.0F / 30.0F);
        const auto& beforeVertex = postPhysicsBefore.vertices[0].position;
        const auto& afterVertex = postPhysicsAfter.vertices[0].position;
        const auto postPhysicsMovement = std::abs(afterVertex[0] - beforeVertex[0]) +
                                         std::abs(afterVertex[1] - beforeVertex[1]) +
                                         std::abs(afterVertex[2] - beforeVertex[2]);
        const auto postBodyAfter = postPhysics.bodyTransform(0);
        ok &= check(postBodyAfter.position != postBodyBefore.position && postPhysicsMovement > 1e-4F,
                    "post-physics IK uses the dynamic rigid-body result before skinning");

        auto reversePhaseModel = postPhysicsModel;
        reversePhaseModel.bones[1].flags = 0x1000U;
        reversePhaseModel.bones[2].flags = 0x1000U;
        reversePhaseModel.bones[3].flags = 0x0020U;
        reversePhaseModel.rigidBodies.clear();
        dayo::core::MmdAnimator reversePhaseAnimator(reversePhaseModel);
        const auto reversePhaseFrame = reversePhaseAnimator.evaluate(0.0F);
        ok &= check(reversePhaseFrame.vertices[0].position[1] > 1.0F,
                    "pre-physics IK preserves a rotation on a post-physics link");
#else
        ok &= check(!physics.available(), "optional Bullet fallback");
#endif
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: physics: " << exception.what() << '\n';
        ok = false;
    }
    try {
        dayo::core::PmxModel model;
        model.metadata.modelName = "synthetic-motion-model";
        model.vertices.resize(1);
        model.vertices[0].position = {0.0F, 2.0F, 0.0F};
        model.vertices[0].normal = {0.0F, 0.0F, 1.0F};
        model.vertices[0].bones[0] = 1;
        model.bones.resize(2);
        model.bones[0].name = "root";
        model.bones[0].position = {0.0F, 0.0F, 0.0F};
        model.bones[1].name = "child";
        model.bones[1].position = {0.0F, 1.0F, 0.0F};
        model.bones[1].parent = 0;

        dayo::core::VmdMotion motion;
        dayo::core::VmdBoneKey first;
        first.name = "child";
        first.frame = 0;
        first.interpolation.fill(127);
        dayo::core::VmdBoneKey last = first;
        last.frame = 10;
        last.rotation = {0.0F, 0.0F, std::sin(std::numbers::pi_v<float> * 0.25F),
                         std::cos(std::numbers::pi_v<float> * 0.25F)};
        motion.bones = {first, last};
        motion.lastFrame = 10;

        dayo::core::MmdAnimator animator(model);
        animator.setMotion(&motion);
        const auto compatibility = animator.motionCompatibility();
        ok &= check(compatibility.vmdBoneTrackCount == 1 && compatibility.matchedBoneTrackCount == 1,
                    "motion compatibility reports matched bone tracks");
        const auto before = animator.evaluate(0.0F);
        const auto after = animator.evaluate(10.0F);
        const auto seekBack = animator.evaluate(0.0F);
        const auto gpuFrame = animator.evaluate(10.0F, 0.0F, true);
        ok &= check(before.vertices.size() == 1 && after.vertices.size() == 1 &&
                        before.vertices[0].position != after.vertices[0].position,
                    "matched VMD bone changes skinned vertices");
        ok &= check(std::abs(after.vertices[0].position[0] + 1.0F) < 1e-4F &&
                        std::abs(after.vertices[0].position[1] - 1.0F) < 1e-4F,
                    "skinned vertex follows the animated bone rotation");
        ok &= check(seekBack.vertices[0].position == before.vertices[0].position,
                    "VMD track cursor falls back to binary search for backward seeks");
        const auto& gpuBone = gpuFrame.bones[1];
        const auto& bindPosition = gpuFrame.vertices[0].position;
        const dayo::core::Float3 quaternionAxis{
            gpuBone.rotation[0],
            gpuBone.rotation[1],
            gpuBone.rotation[2],
        };
        const auto dotAxis = quaternionAxis[0] * bindPosition[0] + quaternionAxis[1] * bindPosition[1] +
                             quaternionAxis[2] * bindPosition[2];
        const auto dotSelf = quaternionAxis[0] * quaternionAxis[0] + quaternionAxis[1] * quaternionAxis[1] +
                             quaternionAxis[2] * quaternionAxis[2];
        const dayo::core::Float3 crossAxis{
            quaternionAxis[1] * bindPosition[2] - quaternionAxis[2] * bindPosition[1],
            quaternionAxis[2] * bindPosition[0] - quaternionAxis[0] * bindPosition[2],
            quaternionAxis[0] * bindPosition[1] - quaternionAxis[1] * bindPosition[0],
        };
        dayo::core::Float3 gpuPosition{};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            gpuPosition[axis] = 2.0F * dotAxis * quaternionAxis[axis] +
                                (gpuBone.rotation[3] * gpuBone.rotation[3] - dotSelf) * bindPosition[axis] +
                                2.0F * gpuBone.rotation[3] * crossAxis[axis] + gpuBone.translation[axis];
        }
        ok &= check(gpuFrame.bones.size() == model.bones.size() &&
                        gpuFrame.vertices[0].position == model.vertices[0].position &&
                        std::abs(gpuPosition[0] - after.vertices[0].position[0]) < 1e-4F &&
                        std::abs(gpuPosition[1] - after.vertices[0].position[1]) < 1e-4F,
                    "GPU BDEF transform matches CPU skinning output");

        dayo::core::PmxModel vertexMorphModel;
        vertexMorphModel.vertices.resize(2);
        vertexMorphModel.vertices[0].position = {0.0F, 0.0F, 0.0F};
        vertexMorphModel.vertices[1].position = {0.0F, 0.0F, 0.0F};
        dayo::core::PmxMorph vertexMorph;
        vertexMorph.name = "two-offsets";
        vertexMorph.type = 1;
        dayo::core::PmxMorphOffset firstVertexOffset;
        firstVertexOffset.index = 0;
        firstVertexOffset.vector3 = {1.0F, 0.0F, 0.0F};
        dayo::core::PmxMorphOffset secondVertexOffset;
        secondVertexOffset.index = 1;
        secondVertexOffset.vector3 = {0.0F, 1.0F, 0.0F};
        vertexMorph.offsets = {firstVertexOffset, secondVertexOffset};
        vertexMorphModel.morphs.push_back(vertexMorph);
        dayo::core::VmdMotion vertexMorphMotion;
        vertexMorphMotion.morphs.push_back({.name = "two-offsets", .frame = 0, .weight = 0.5F});
        dayo::core::MmdAnimator vertexMorphCpuAnimator(vertexMorphModel);
        dayo::core::MmdAnimator vertexMorphGpuAnimator(vertexMorphModel);
        vertexMorphCpuAnimator.setMotion(&vertexMorphMotion);
        vertexMorphGpuAnimator.setMotion(&vertexMorphMotion);
        const auto vertexMorphCpu = vertexMorphCpuAnimator.evaluate(0.0F, 0.0F, false);
        const auto vertexMorphGpu = vertexMorphGpuAnimator.evaluate(0.0F, 0.0F, true);
        ok &= check(std::abs(vertexMorphCpu.vertices[0].position[0] - 0.5F) < 1e-4F &&
                        std::abs(vertexMorphCpu.vertices[1].position[1] - 0.5F) < 1e-4F &&
                        vertexMorphGpu.vertices[0].position == vertexMorphModel.vertices[0].position &&
                        vertexMorphGpu.vertices[1].position == vertexMorphModel.vertices[1].position &&
                        vertexMorphGpu.morphWeights.size() == 1 &&
                        std::abs(vertexMorphGpu.morphWeights[0] - 0.5F) < 1e-4F,
                    "GPU vertex morph weight is accumulated once for multiple vertex offsets");

        dayo::core::PmxModel sdefModel;
        sdefModel.vertices.resize(1);
        sdefModel.vertices[0].position = {1.0F, 0.0F, 0.0F};
        sdefModel.vertices[0].normal = {0.0F, 1.0F, 0.0F};
        sdefModel.vertices[0].weightType = dayo::core::PmxWeightType::sdef;
        sdefModel.vertices[0].bones = {0, 1, -1, -1};
        sdefModel.vertices[0].weights = {0.5F, 0.5F, 0.0F, 0.0F};
        sdefModel.vertices[0].sdefC = {0.0F, 0.0F, 0.0F};
        sdefModel.vertices[0].sdefR0 = {0.0F, 0.0F, 0.0F};
        sdefModel.vertices[0].sdefR1 = {0.0F, 0.0F, 0.0F};
        sdefModel.bones.resize(2);
        sdefModel.bones[0].name = "sdef-root";
        sdefModel.bones[1].name = "sdef-static";
        dayo::core::VmdMotion sdefMotion;
        sdefMotion.bones.push_back({.name = "sdef-root",
                                    .frame = 0,
                                    .rotation = {0.0F, 0.0F, std::sin(std::numbers::pi_v<float> * 0.25F),
                                                 std::cos(std::numbers::pi_v<float> * 0.25F)}});
        dayo::core::MmdAnimator sdefCpuAnimator(sdefModel);
        dayo::core::MmdAnimator sdefGpuAnimator(sdefModel);
        sdefCpuAnimator.setMotion(&sdefMotion);
        sdefGpuAnimator.setMotion(&sdefMotion);
        const auto sdefCpu = sdefCpuAnimator.evaluate(0.0F, 0.0F, false);
        const auto sdefGpu = sdefGpuAnimator.evaluate(0.0F, 0.0F, true);
        ok &= check(sdefGpu.vertices[0].position == sdefModel.vertices[0].position &&
                        sdefCpu.vertices[0].position != sdefGpu.vertices[0].position,
                    "GPU SDEF path preserves source data for shader deformation");

        sdefModel.vertices[0].weightType = dayo::core::PmxWeightType::qdef;
        sdefModel.vertices[0].weights = {0.5F, 0.5F, 0.0F, 0.0F};
        dayo::core::MmdAnimator qdefCpuAnimator(sdefModel);
        dayo::core::MmdAnimator qdefGpuAnimator(sdefModel);
        qdefCpuAnimator.setMotion(&sdefMotion);
        qdefGpuAnimator.setMotion(&sdefMotion);
        const auto qdefCpu = qdefCpuAnimator.evaluate(0.0F, 0.0F, false);
        const auto qdefGpu = qdefGpuAnimator.evaluate(0.0F, 0.0F, true);
        ok &= check(qdefGpu.vertices[0].position == sdefModel.vertices[0].position &&
                        qdefCpu.vertices[0].position != qdefGpu.vertices[0].position,
                    "GPU QDEF path preserves source data for dual-quaternion deformation");
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: synthetic animation: " << exception.what() << '\n';
        ok = false;
    }
    try {
        dayo::core::PmxModel grantModel;
        grantModel.metadata.modelName = "synthetic-grant-model";
        grantModel.vertices.resize(1);
        grantModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        grantModel.vertices[0].normal = {0.0F, 0.0F, 1.0F};
        grantModel.vertices[0].bones[0] = 1;
        grantModel.bones.resize(4);
        grantModel.bones[0].name = "root";
        grantModel.bones[1].name = "grant-target";
        grantModel.bones[1].position = {0.0F, 1.0F, 0.0F};
        grantModel.bones[1].parent = 0;
        grantModel.bones[1].deformLayer = 3;
        grantModel.bones[1].flags = 0x0180U;
        grantModel.bones[1].inheritParent = 2;
        grantModel.bones[1].inheritRatio = 1.0F;
        grantModel.bones[2].name = "grant-source";
        grantModel.bones[2].parent = 0;
        grantModel.bones[2].deformLayer = 2;
        grantModel.bones[2].flags = 0x0100U;
        grantModel.bones[2].inheritParent = 3;
        grantModel.bones[2].inheritRatio = 1.0F;
        grantModel.bones[3].name = "grant-source-root";
        grantModel.bones[3].parent = 0;
        grantModel.bones[3].deformLayer = 1;

        dayo::core::VmdMotion grantMotion;
        dayo::core::VmdBoneKey grantKey;
        grantKey.name = "grant-source-root";
        grantKey.frame = 0;
        grantKey.rotation = {0.0F, 0.0F, std::sin(std::numbers::pi_v<float> * 0.25F),
                             std::cos(std::numbers::pi_v<float> * 0.25F)};
        grantMotion.bones.push_back(grantKey);
        dayo::core::VmdBoneKey appendBaseKey;
        appendBaseKey.name = "grant-source";
        appendBaseKey.frame = 0;
        appendBaseKey.rotation = {0.0F, 0.0F, std::sin(std::numbers::pi_v<float> * 0.125F),
                                  std::cos(std::numbers::pi_v<float> * 0.125F)};
        grantMotion.bones.push_back(appendBaseKey);
        grantMotion.lastFrame = 1;
        dayo::core::MmdAnimator grantAnimator(grantModel);
        grantAnimator.setMotion(&grantMotion);
        const auto granted = grantAnimator.evaluate(0.0F);
        const auto half = std::sqrt(0.5F);
        ok &= check(std::abs(granted.vertices[0].position[0] + half) < 1e-4F &&
                        std::abs(granted.vertices[0].position[1] - (1.0F - half)) < 1e-4F,
                    "PMX local append uses the source local transform");

        grantModel.bones[1].flags = 0x0100U;
        dayo::core::MmdAnimator nonLocalGrantAnimator(grantModel);
        nonLocalGrantAnimator.setMotion(&grantMotion);
        const auto nonLocalGranted = nonLocalGrantAnimator.evaluate(0.0F);
        ok &= check(std::abs(nonLocalGranted.vertices[0].position[0] + 1.0F) < 1e-4F &&
                        std::abs(nonLocalGranted.vertices[0].position[1] - 1.0F) < 1e-4F,
                    "PMX non-local append includes a multiple-append source");

        dayo::core::PmxModel fixedAxisModel;
        fixedAxisModel.vertices.resize(1);
        fixedAxisModel.vertices[0].position = {0.0F, 2.0F, 0.0F};
        fixedAxisModel.vertices[0].normal = {0.0F, 0.0F, 1.0F};
        fixedAxisModel.vertices[0].bones[0] = 1;
        fixedAxisModel.bones.resize(2);
        fixedAxisModel.bones[0].name = "root";
        fixedAxisModel.bones[1].name = "fixed-axis";
        fixedAxisModel.bones[1].position = {0.0F, 1.0F, 0.0F};
        fixedAxisModel.bones[1].parent = 0;
        fixedAxisModel.bones[1].flags = 0x0400U;
        fixedAxisModel.bones[1].fixedAxis = {0.0F, 0.0F, 1.0F};
        dayo::core::VmdMotion fixedAxisMotion;
        dayo::core::VmdBoneKey fixedAxisKey;
        fixedAxisKey.name = "fixed-axis";
        fixedAxisKey.frame = 0;
        fixedAxisKey.rotation = {std::sin(std::numbers::pi_v<float> * 0.25F), 0.0F, 0.0F,
                                 std::cos(std::numbers::pi_v<float> * 0.25F)};
        fixedAxisMotion.bones.push_back(fixedAxisKey);
        dayo::core::MmdAnimator fixedAxisAnimator(fixedAxisModel);
        fixedAxisAnimator.setMotion(&fixedAxisMotion);
        const auto fixedAxisFrame = fixedAxisAnimator.evaluate(0.0F);
        ok &= check(fixedAxisFrame.vertices[0].position[2] > 0.5F,
                    "PMX fixed axis does not project an imported VMD rotation");

        dayo::core::PmxModel ikModel;
        ikModel.metadata.modelName = "synthetic-ik-model";
        ikModel.vertices.resize(1);
        ikModel.vertices[0].position = {1.5F, 0.0F, 0.0F};
        ikModel.vertices[0].normal = {0.0F, 0.0F, 1.0F};
        ikModel.vertices[0].bones[0] = 2;
        ikModel.bones.resize(4);
        ikModel.bones[0].name = "root";
        ikModel.bones[1].name = "ik-link";
        ikModel.bones[1].parent = 0;
        ikModel.bones[2].name = "ik-effector";
        ikModel.bones[2].position = {1.0F, 0.0F, 0.0F};
        ikModel.bones[2].parent = 1;
        ikModel.bones[3].name = "ik";
        ikModel.bones[3].position = {0.0F, 1.0F, 0.0F};
        ikModel.bones[3].parent = 0;
        ikModel.bones[3].flags = 0x0020U;
        ikModel.bones[3].ikTarget = 2;
        ikModel.bones[3].ikLoopCount = 8;
        ikModel.bones[3].ikLimitAngle = std::numbers::pi_v<float> * 0.5F;
        ikModel.bones[3].ikLinks.push_back({1, false, {}, {}});
        dayo::core::VmdMotion ikMotion;
        ikMotion.lastFrame = 1;
        ikMotion.ik.push_back({0, true, {{"ik", true}}});
        dayo::core::VmdMotion disabledIkMotion = ikMotion;
        disabledIkMotion.ik[0].states[0].enabled = false;
        dayo::core::MmdAnimator ikAnimator(ikModel);
        ikAnimator.setMotion(&disabledIkMotion);
        const auto ikDisabled = ikAnimator.evaluate(0.0F);
        ikAnimator.setMotion(&ikMotion);
        const auto ikEnabled = ikAnimator.evaluate(0.0F);
        ok &= check(std::abs(ikDisabled.vertices[0].position[1]) < 1e-4F && ikEnabled.vertices[0].position[1] > 1.0F,
                    "VMD IK state toggles PMX IK evaluation");
        auto oppositeModel = ikModel;
        oppositeModel.bones[3].position = {-1.0F, 0.0F, 0.0F};
        dayo::core::MmdAnimator oppositeAnimator(oppositeModel);
        const auto opposite = oppositeAnimator.evaluate(0.0F);
        ok &= check(opposite.vertices[0].position[0] < -1.49F, "IK escapes an exactly anti-parallel effector and goal");
        auto alignedModel = ikModel;
        alignedModel.vertices[0].position = {1.0F, 0.0F, 0.0F};
        alignedModel.bones[1].position = {0.0F, 1.0F, 0.0F};
        alignedModel.bones[3].position = {2.0F, 0.0F, 0.0F};
        alignedModel.bones[3].parent = -1;
        alignedModel.bones[3].ikLoopCount = 64;
        alignedModel.bones[3].ikLinks = {{0, false, {}, {}}, {1, false, {}, {}}};
        dayo::core::MmdAnimator alignedAnimator(alignedModel);
        const auto aligned = alignedAnimator.evaluate(0.0F);
        ok &= check(std::abs(aligned.vertices[0].position[0] - 2.0F) < 0.01F &&
                        std::abs(aligned.vertices[0].position[1]) < 0.01F,
                    "one aligned IK link does not terminate subsequent convergence sweeps");

        dayo::core::VmdMotion unsortedIkMotion = ikMotion;
        unsortedIkMotion.ik = {
            {120, true, {{"ik", false}}},
            {0, true, {{"ik", true}}},
            {60, true, {{"ik", false}}},
        };
        dayo::core::MmdAnimator unsortedIkAnimator(ikModel);
        unsortedIkAnimator.setMotion(&unsortedIkMotion);
        const auto unsortedIkAt0 = unsortedIkAnimator.evaluate(0.0F);
        const auto unsortedIkAt60 = unsortedIkAnimator.evaluate(60.0F);
        ok &= check(unsortedIkAt0.vertices[0].position[1] > 1.0F &&
                        std::abs(unsortedIkAt60.vertices[0].position[1]) < 1e-4F,
                    "VMD IK state evaluation handles unsorted keys");
        const auto normalizedIk = dayo::core::toVmdMotion(dayo::core::toMotionDocument(unsortedIkMotion));
        ok &= check(std::is_sorted(normalizedIk.ik.begin(), normalizedIk.ik.end(),
                                   [](const auto& left, const auto& right) { return left.frame < right.frame; }),
                    "VMD IK keys are sorted when attached");

        dayo::core::PmxModel noSoftBodyModel;
        noSoftBodyModel.vertices.resize(2);
        noSoftBodyModel.vertices[0].position = {0.0F, 0.0F, 0.0F};
        noSoftBodyModel.vertices[1].position = {10.0F, 0.0F, 0.0F};
        dayo::core::SoftBodySimulation noSoftBody(noSoftBodyModel);
        ok &= check(!noSoftBody.available(), "soft-body fallback stays unavailable without PMX soft bodies");
        noSoftBodyModel.indices = {0, 1};
        dayo::core::PmxMaterial softMaterial;
        softMaterial.indexCount = 1;
        noSoftBodyModel.materials.push_back(softMaterial);
        dayo::core::PmxMaterial rigidMaterial;
        rigidMaterial.indexCount = 1;
        noSoftBodyModel.materials.push_back(rigidMaterial);
        dayo::core::PmxSoftBody softBody;
        softBody.material = 0;
        softBody.pinnedVertices = {};
        noSoftBodyModel.softBodies.push_back(softBody);
        dayo::core::SoftBodySimulation softSimulation(noSoftBodyModel);
        std::vector<dayo::core::PmxVertex> skinned(2);
        skinned[0].position = {10.0F, 20.0F, 30.0F};
        skinned[1].position = {40.0F, 50.0F, 60.0F};
        softSimulation.step(1.0F / 30.0F, {0.0F, -9.8F, 0.0F});
        softSimulation.apply(skinned);
        ok &= check(
            softSimulation.available() && softSimulation.bodyCount() == 1 &&
                std::abs(skinned[0].position[0] - 10.0F) < 1e-4F && std::abs(skinned[0].position[2] - 30.0F) < 1e-4F &&
                skinned[0].position[1] < 20.0F && std::abs(skinned[1].position[0] - 40.0F) < 1e-4F &&
                std::abs(skinned[1].position[1] - 50.0F) < 1e-4F && std::abs(skinned[1].position[2] - 60.0F) < 1e-4F,
            "soft-body fallback applies displacement only to its material vertices");
        const auto simulateSoftBody = [&](int fps) {
            dayo::core::SoftBodySimulation simulation(noSoftBodyModel);
            for (int i = 0; i < fps * 5; ++i)
                simulation.step(1.0F / static_cast<float>(fps), {0.0F, -9.8F, 0.0F});
            auto vertices = noSoftBodyModel.vertices;
            simulation.apply(vertices);
            return vertices[0].position[1];
        };
        ok &= check(std::abs(simulateSoftBody(30) - simulateSoftBody(120)) < 0.02F,
                    "soft-body damping agrees across 30 and 120 Hz within integration error");
    } catch (const std::exception& exception) {
        std::cerr << "FAIL: PMX transform evaluation: " << exception.what() << '\n';
        ok = false;
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    return ok ? 0 : 1;
}
