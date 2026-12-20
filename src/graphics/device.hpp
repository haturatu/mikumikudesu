#pragma once

#include "core/image.hpp"
#include "graphics/handles.hpp"
#include "graphics/preview_effects.hpp"
#include "graphics/preview_quality.hpp"
#include "graphics/resource.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace dayo::platform {
class Window;
}

namespace dayo::graphics {

class IAccelerationBackend;

struct TextureReadbackRequest {
    handles::TextureHandle texture;
    std::uint32_t mipLevel{};
    std::uint32_t arrayLayer{};
};

enum class RendererKind { preview, subayai, bdpt };

// Native dynamic resources are private to one of the backend's frame-in-flight
// slots. Keep this ABI-wide so descriptor/resource owners use the same ring
// size as VulkanDevice::frames_.
inline constexpr std::size_t kNativeFramesInFlight = 2;

struct GraphicsConvention {
    bool depthZeroToOne{true};
    bool framebufferYFlip{true};
    bool rightHanded{};
};

struct DeviceCapabilities {
    std::string gpuName;
    std::string driverName;
    std::uint32_t vendorId{};
    std::uint32_t apiVersion{};
    bool discreteGpu{};
    bool swapchain{};
    bool offscreenOnly{};
    bool timelineSemaphore{};
    bool bufferDeviceAddress{};
    bool descriptorIndexing{};
    bool accelerationStructure{};
    bool rayTracingPipeline{};
    bool rayQuery{};
    bool fragmentShaderBarycentric{};
    bool samplerAnisotropy{};
    std::uint32_t maxUniformBufferRange{};
    bool logicOp{};
    bool independentBlend{};
    bool nativeSubayai{};
    bool nativeBdpt{};

    [[nodiscard]] bool supportsPreview() const noexcept {
        return swapchain || offscreenOnly;
    }
    [[nodiscard]] bool hardwareSupportsSubayai() const noexcept {
        return supportsPreview() && bufferDeviceAddress && descriptorIndexing && accelerationStructure && rayQuery &&
               fragmentShaderBarycentric;
    }
    [[nodiscard]] bool hardwareSupportsBdpt() const noexcept {
        return hardwareSupportsSubayai() && rayTracingPipeline;
    }
    [[nodiscard]] bool supportsSubayai() const noexcept {
        return nativeSubayai && hardwareSupportsSubayai();
    }
    [[nodiscard]] bool supportsBdpt() const noexcept {
        return nativeBdpt && hardwareSupportsBdpt();
    }
    [[nodiscard]] bool supports(RendererKind renderer) const noexcept;
    [[nodiscard]] std::string missingHardwareFeatures(RendererKind renderer) const;
    [[nodiscard]] std::string missingFeatures(RendererKind renderer) const;
    [[nodiscard]] std::string json() const;
};

struct BufferDesc {
    std::size_t size{};
    enum class Usage { vertex, index, uniform, storage, accelerationStructure } usage{};
    bool cpuVisible{};
};

struct TextureDesc {
    std::uint32_t width{};
    std::uint32_t height{};
    enum class Format { rgba8Unorm, rgba8Srgb, rgba16Float, rgba32Float, depth32Float } format{};
    bool storage{};
    bool renderTarget{};
};

struct PreviewVertex {
    float position[3]{};
    float normal[3]{};
    float uv[2]{};
    std::int32_t bones[4]{-1, -1, -1, -1};
    float weights[4]{1.0F, 0.0F, 0.0F, 0.0F};
    float sdefC[3]{};
    float sdefHalfDelta[3]{};
    std::uint32_t skinningType{};
    std::uint32_t gpuSkinning{};
    float edgeScale{1.0F};
    std::uint32_t morphStart{};
    std::uint32_t morphCount{};
};

struct PreviewMorphDelta {
    float delta[3]{};
    std::uint32_t morphIndex{};
};
static_assert(sizeof(PreviewMorphDelta) == 16);

enum class PreviewSkinningType : std::uint32_t {
    bdef1,
    bdef2,
    bdef4,
    sdef,
    qdef,
};

// Bitmask values are part of the legacy Preview ABI and remain implicitly
// combinable by callers.
enum PreviewDebugFlags : std::uint32_t { // NOLINT(cppcoreguidelines-use-enum-class)
    previewDebugDisableBaseTexture = 1U << 0U,
    previewDebugDisableSphere = 1U << 1U,
    previewDebugDisableToon = 1U << 2U,
    previewDebugNormals = 1U << 3U,
    previewDebugUv = 1U << 4U,
    previewDebugDisableSidedness = 1U << 5U,
};

struct PreviewBoneTransform {
    float rotation[4]{0.0F, 0.0F, 0.0F, 1.0F};
    float translation[4]{};
};

struct PreviewFocusSample {
    std::array<float, 3> worldPoint{};
    std::uint32_t materialIndex{0xffffffffU};
    std::uint32_t instanceIndex{};
    std::uint32_t instanceCount{1};
    std::vector<PreviewBoneTransform> bones;
};

struct PreviewMaterial {
    float diffuse[4]{1.0F, 1.0F, 1.0F, 1.0F};
    float ambient[3]{0.2F, 0.2F, 0.2F};
    float shininess{};
    float specular[3]{};
    float textureMultiply[4]{1.0F, 1.0F, 1.0F, 1.0F};
    float textureAdd[4]{};
    float sphereMultiply[4]{1.0F, 1.0F, 1.0F, 1.0F};
    float sphereAdd[4]{};
    float toonMultiply[4]{1.0F, 1.0F, 1.0F, 1.0F};
    float toonAdd[4]{};
    float edgeColor[4]{};
    float edgeSize{};
    bool doubleSided{};
    bool edgeEnabled{};
    std::uint32_t textureSlot{};
    std::uint32_t toonTextureSlot{};
    std::uint32_t sphereTextureSlot{};
    std::uint32_t toonMode{};
    std::uint32_t sphereMode{};
    float roughness{0.5F};
    float metallic{};
    float specularStrength{0.5F};
    float skin{};
    float anisotropy{};
    float sheen{};
    float clearcoat{};
    float transmission{};
    std::uint32_t strandTextureSlot{};
};

struct PreviewDraw {
    std::uint32_t firstIndex{};
    std::uint32_t indexCount{};
    std::uint32_t materialIndex{};
    std::uint32_t instanceCount{1};
};

// This is the renderer-facing storage-buffer layout. Keep it explicitly
// vector-aligned so it matches the StructuredBuffer declaration in preview.hlsl.
struct PreviewMaterialGpu {
    float diffuse[4]{};
    float ambientShininess[4]{};
    float specular[4]{};
    float textureMultiply[4]{};
    float textureAdd[4]{};
    float sphereMultiply[4]{};
    float sphereAdd[4]{};
    float toonMultiply[4]{};
    float toonAdd[4]{};
    float edgeColor[4]{};
    float edgeSize{};
    std::uint32_t flags{};
    std::uint32_t reserved[2]{};
    std::uint32_t textureSlots[4]{};
    float pbr[4]{};  // roughness, metallic, specular strength, skin
    float hair[4]{}; // anisotropy, sheen, clearcoat, reserved
};
static_assert(sizeof(PreviewMaterialGpu) == 224);

struct PreviewTexture {
    std::uint32_t width{};
    std::uint32_t height{};
    std::span<const std::uint8_t> rgba;
    bool hasTransparency{};
};

struct PreviewEnvironment {
    handles::TextureHandle prefiltered{};
    std::array<float, 27> sphericalHarmonics{};
    std::uint32_t mipLevels{};
    float intensity{1.0F};
};

struct PreviewScene {
    float cameraRotation[3]{};
    float cameraDistance{3.0F};
    float focusDistance{}; // Resolved view-space Z; never changes the camera pose.
    float animationTimeSeconds{};
    float target[3]{};
    float verticalFovRadians{0.785398163F};
    float lightDirection[3]{-0.5F, -1.0F, 0.5F};
    float lightColor[3]{0.6F, 0.6F, 0.6F};
    std::int32_t debugMaterial{-1};
    std::uint32_t debugFlags{};
    bool outlineEnabled{};
    bool perspective{true};
    enum class ScreenSource {
        previousFrame,
        backgroundVideo,
        backgroundImage,
        white
    } screenSource{ScreenSource::previousFrame};
    enum class ScreenCrop { none, crop4x3 } screenCrop{ScreenCrop::none};
    bool backgroundEnabled{true};
};

struct PreviewPushConstants {
    std::array<float, 4> camera{};
    std::array<float, 4> target{};
    std::array<float, 4> light{};
    std::uint32_t materialIndex{};
    std::uint32_t instanceCount{1};
    std::uint32_t backgroundPass{}; // Reuses a reserved ABI word; model draws leave this zero.
    std::uint32_t materialPadding{};
    std::array<float, 4> lightColor{};
    std::array<float, 4> viewport{};
    std::array<float, 4> debug{};
    std::array<float, 4> lens{}; // View-space aperture xy, axial focus Z, active flag.
};
static_assert(sizeof(PreviewPushConstants) == 128);

struct RenderTargetDesc {
    std::uint32_t width{};
    std::uint32_t height{};
};

struct PreviewViewport {
    std::uint64_t textureId{};
    std::uint32_t width{};
    std::uint32_t height{};

    [[nodiscard]] explicit operator bool() const noexcept {
        return textureId != 0 && width != 0 && height != 0;
    }
};

// Per-pass GPU time of the most recently completed preview frame, in
// nanoseconds. Zero means the pass did not run or the backend cannot measure it.
// The values come from the same timestamp submission as previewGpuNanoseconds().
struct PreviewPassTimings {
    std::uint64_t shadow{};
    std::uint64_t ambientOcclusion{};
    std::uint64_t subsurface{};
    std::uint64_t model{};
    std::uint64_t coc{};
    std::uint64_t dofDownsample{};
    std::uint64_t dofBlur{};
    std::uint64_t dofComposite{};
    std::uint64_t postProcess{};
    std::uint64_t toneMap{};
    std::uint64_t contactShadows{};
    std::uint64_t reflections{};
    std::uint64_t temporalResolve{};
    std::uint64_t spatialAntialiasing{};
};

using BufferHandle = std::uint64_t;
using TextureHandle = std::uint64_t;
using PipelineHandle = std::uint64_t;
using TextureViewHandle = std::uint64_t;
using SamplerHandle = std::uint64_t;
using ShaderHandle = std::uint64_t;
using AccelerationStructureHandle = std::uint64_t;

struct VertexBufferBindingEx {
    std::uint32_t binding{};
    handles::BufferHandle buffer{};
    std::size_t offset{};
};

struct VertexDrawEx {
    std::vector<VertexBufferBindingEx> vertexBuffers;
    std::uint32_t vertexCount{};
    std::uint32_t instanceCount{1};
    std::uint32_t firstVertex{};
    std::uint32_t firstInstance{};
};

struct IndexedDrawEx {
    handles::BufferHandle vertexBuffer{};
    handles::BufferHandle indexBuffer{};
    std::uint32_t firstIndex{};
    std::uint32_t indexCount{};
    std::int32_t vertexOffset{};
    std::uint32_t firstInstance{};
    std::uint32_t instanceCount{1};
    std::uint32_t modelIndex{};
    std::uint32_t materialIndex{};
    // Empty preserves the original single stream at binding zero. FX buffer
    // raster can bind one physical resource at each declared input slot.
    std::vector<VertexBufferBindingEx> vertexBuffers;
};

enum class ShaderStageMask : std::uint32_t {
    none = 0,
    vertex = 1U << 0U,
    fragment = 1U << 1U,
    compute = 1U << 2U,
    rayGeneration = 1U << 3U,
    miss = 1U << 4U,
    closestHit = 1U << 5U,
    anyHit = 1U << 6U,
    intersection = 1U << 7U,
    callable = 1U << 8U,
};

constexpr ShaderStageMask operator|(ShaderStageMask left, ShaderStageMask right) noexcept {
    return static_cast<ShaderStageMask>(static_cast<std::uint32_t>(left) | static_cast<std::uint32_t>(right));
}

constexpr ShaderStageMask& operator|=(ShaderStageMask& left, ShaderStageMask right) noexcept {
    left = left | right;
    return left;
}

struct ShaderDesc {
    std::span<const std::uint32_t> spirv;
    std::string entryPoint{"main"};
    ShaderStageMask stage{ShaderStageMask::compute};
};
struct PipelineDesc {
    std::vector<ShaderHandle> shaders;
    bool compute{};
};

enum class CullModeEx : std::uint8_t { none, front, back };
enum class FrontFaceEx : std::uint8_t { counterClockwise, clockwise };
enum class CompareOpEx : std::uint8_t { never, less, equal, lessOrEqual, greater, notEqual, greaterOrEqual, always };
enum class StencilOpEx : std::uint8_t {
    keep,
    zero,
    replace,
    incrementClamp,
    decrementClamp,
    invert,
    incrementWrap,
    decrementWrap
};
enum class LogicOpEx : std::uint8_t {
    clear,
    andOp,
    andReverse,
    copy,
    andInverted,
    noOp,
    xorOp,
    orOp,
    nor,
    equivalence,
    invert,
    orReverse,
    copyInverted,
    orInverted,
    nand,
    set
};
enum class BlendFactorEx : std::uint8_t {
    zero,
    one,
    srcColor,
    oneMinusSrcColor,
    dstColor,
    oneMinusDstColor,
    srcAlpha,
    oneMinusSrcAlpha,
    dstAlpha,
    oneMinusDstAlpha,
    srcAlphaSaturate
};
enum class BlendOpEx : std::uint8_t { add, subtract, reverseSubtract, min, max };
enum class VertexInputRateEx : std::uint8_t { vertex, instance };
enum class VertexInputFormatEx : std::uint8_t { r32Sfloat, r32g32Sfloat, r32g32b32Sfloat, r32g32b32a32Sfloat };

struct VertexBindingDescEx {
    std::uint32_t binding{};
    std::uint32_t stride{};
    VertexInputRateEx rate{VertexInputRateEx::vertex};
};

struct VertexAttributeDescEx {
    std::uint32_t location{};
    std::uint32_t binding{};
    VertexInputFormatEx format{VertexInputFormatEx::r32g32b32Sfloat};
    std::uint32_t offset{};
};

struct RasterizerStateEx {
    CullModeEx cullMode{CullModeEx::back};
    FrontFaceEx frontFace{FrontFaceEx::counterClockwise};
};

struct StencilOpStateEx {
    StencilOpEx fail{StencilOpEx::keep};
    StencilOpEx pass{StencilOpEx::keep};
    StencilOpEx depthFail{StencilOpEx::keep};
    CompareOpEx compare{CompareOpEx::always};
};

struct DepthStencilStateEx {
    bool depthTest{};
    bool depthWrite{};
    CompareOpEx depthCompare{CompareOpEx::less};
    bool stencilTest{};
    std::uint32_t stencilReadMask{0xFFU};
    std::uint32_t stencilWriteMask{0xFFU};
    StencilOpStateEx front;
    StencilOpStateEx back;
};

struct BlendAttachmentStateEx {
    bool enabled{};
    BlendFactorEx srcColor{BlendFactorEx::one};
    BlendFactorEx dstColor{BlendFactorEx::zero};
    BlendOpEx colorOp{BlendOpEx::add};
    BlendFactorEx srcAlpha{BlendFactorEx::one};
    BlendFactorEx dstAlpha{BlendFactorEx::zero};
    BlendOpEx alphaOp{BlendOpEx::add};
    std::uint8_t colorWriteMask{0x0FU};
};

struct GraphicsPipelineDescEx {
    handles::PipelineLayoutHandle layout{};
    std::vector<handles::ShaderHandle> shaders;
    // colorFormat remains as a compatibility field for existing single-RTV
    // callers. New FX programs should populate colorFormats instead.
    PixelFormat colorFormat{PixelFormat::rgba16Float};
    std::vector<PixelFormat> colorFormats;
    std::optional<PixelFormat> depthFormat;
    // A depth-only dynamic-rendering pipeline has no color attachment
    // formats. Keep the legacy colorFormat field for old callers while
    // making that intent explicit to backends.
    bool depthOnly{};
    RasterizerStateEx rasterizer;
    DepthStencilStateEx depthStencil;
    bool alphaToCoverage{};
    bool independentBlend{};
    bool logicOpEnable{};
    LogicOpEx logicOp{LogicOpEx::copy};
    std::vector<BlendAttachmentStateEx> blendAttachments;
    std::vector<VertexBindingDescEx> vertexBindings;
    std::vector<VertexAttributeDescEx> vertexAttributes;
};

struct RenderingAttachmentEx {
    handles::TextureHandle texture{};
    bool clear{};
    std::array<float, 4> clearColor{};
    std::uint32_t mipLevel{};
};

struct DepthAttachmentEx {
    handles::TextureHandle texture{};
    bool clear{};
    float clearDepth{1.0F};
    std::uint32_t clearStencil{};
    std::uint32_t mipLevel{};
};

struct RenderingTargetEx {
    handles::TextureHandle texture{};
    std::uint32_t mipLevel{};
};

struct RenderingInfoEx {
    std::vector<RenderingAttachmentEx> colors;
    std::optional<DepthAttachmentEx> depth;
    Extent3D extent{};
};
struct ComputePipelineDescEx {
    handles::PipelineLayoutHandle layout{};
    std::vector<handles::ShaderHandle> shaders;
};

enum class RayTracingHitGroupType : std::uint8_t { triangles, procedural };

struct RayTracingHitGroupDesc {
    RayTracingHitGroupType type{RayTracingHitGroupType::triangles};
    handles::ShaderHandle closestHit{};
    handles::ShaderHandle anyHit{};
    handles::ShaderHandle intersection{};
};

struct RayTracingPipelineDesc {
    std::vector<ShaderHandle> rayGeneration;
    std::vector<ShaderHandle> miss;
    std::vector<ShaderHandle> closestHit;
    std::vector<ShaderHandle> callable;
};
struct RayTracingPipelineDescEx {
    handles::PipelineLayoutHandle layout{};
    std::vector<handles::ShaderHandle> rayGeneration;
    std::vector<handles::ShaderHandle> miss;
    std::vector<handles::ShaderHandle> closestHit;
    std::vector<RayTracingHitGroupDesc> hitGroups;
    std::vector<handles::ShaderHandle> callable;
    std::uint32_t maxPayloadSize{};
    std::uint32_t maxAttributeSize{};
    std::uint32_t maxRecursionDepth{1};
};
struct DescriptorBinding {
    std::uint32_t slot{};
    BufferHandle buffer{};
    TextureViewHandle texture{};
    SamplerHandle sampler{};
};

enum class DescriptorKind : std::uint8_t {
    sampler,
    sampledImage,
    combinedImageSampler,
    storageImage,
    uniformBuffer,
    storageBuffer,
    accelerationStructure,
};

struct DescriptorSetLayoutBinding {
    std::uint32_t binding{};
    DescriptorKind kind{DescriptorKind::sampledImage};
    std::uint32_t count{1};
    ShaderStageMask stages{ShaderStageMask::none};
};

struct DescriptorSetLayoutDesc {
    std::vector<DescriptorSetLayoutBinding> bindings;
};

struct PushConstantRange {
    ShaderStageMask stages{ShaderStageMask::none};
    std::uint32_t offset{};
    std::uint32_t size{};
};

struct PipelineLayoutDesc {
    std::vector<handles::DescriptorSetLayoutHandle> setLayouts;
    std::vector<PushConstantRange> pushConstants;
};

enum class VertexFormat : std::uint8_t { r32g32b32Sfloat };
enum class IndexType : std::uint8_t { none, uint16, uint32 };

struct BlasTriangleGeometryDesc {
    handles::BufferHandle vertexBuffer{};
    std::size_t vertexOffset{};
    VertexFormat vertexFormat{VertexFormat::r32g32b32Sfloat};
    std::uint32_t vertexStride{};
    std::uint32_t vertexCount{};
    handles::BufferHandle indexBuffer{};
    std::size_t indexOffset{};
    IndexType indexType{IndexType::none};
    std::uint32_t indexCount{};
    bool opaque{true};
    bool allowUpdate{true};
};

struct BlasGeometryDesc {
    std::vector<BlasTriangleGeometryDesc> triangles;
};

struct AccelerationInstanceDesc {
    handles::AccelerationStructureHandle blas{};
    std::array<float, 12> transform{1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F};
    std::uint32_t instanceId{};
    std::uint32_t mask{0xFFU};
    std::uint32_t sbtRecordOffset{};
    std::uint32_t flags{};
};

// Typed (generation-checked) descriptors. The legacy uint64_t handles above
// are preserved for the Preview backend; new FX/RT paths use handles:: types.
struct DescriptorBindingEx {
    std::uint32_t slot{};
    std::uint32_t arrayElement{};
    handles::BufferHandle buffer{};
    handles::TextureHandle texture{};
    handles::SamplerHandle sampler{};
    handles::AccelerationStructureHandle accelerationStructure{};
    std::optional<std::uint32_t> mipLevel;
};

struct ExternalTextureImportDesc {
    TextureResourceDesc desc{};
    std::uint64_t externalMemoryId{};
    std::size_t offset{};
    std::size_t size{};
};

struct ShaderBindingTableDesc {
    handles::PipelineHandle pipeline{};
    std::uint32_t raygenCount{};
    std::uint32_t missCount{};
    std::uint32_t hitCount{};
    std::uint32_t callableCount{};
};

class CommandList {
  public:
    virtual ~CommandList() = default;
    virtual void transition(TextureHandle texture) = 0;
    virtual void bindPipeline(PipelineHandle pipeline) = 0;
    virtual void draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1) = 0;
    virtual void drawIndexedEx(const IndexedDrawEx&) {
        throw std::logic_error("Typed indexed draws are not implemented by this backend");
    }
    virtual void drawVertexBufferEx(const VertexDrawEx&) {
        throw std::logic_error("Typed vertex-buffer draws are not implemented by this backend");
    }
    virtual void drawIndexedBufferlessEx(handles::BufferHandle, std::uint32_t, std::uint32_t = 1) {
        throw std::logic_error("Typed vertex-bufferless indexed draws are not implemented by this backend");
    }
    virtual void dispatch(std::uint32_t x, std::uint32_t y, std::uint32_t z) = 0;
    virtual void traceRays(std::uint32_t width, std::uint32_t height) = 0;
    virtual void traceRays(handles::ShaderBindingTableHandle sbt, std::uint32_t width, std::uint32_t height,
                           std::uint32_t depth = 1) {
        static_cast<void>(sbt);
        static_cast<void>(depth);
        traceRays(width, height);
    }
    virtual void bindResources(std::span<const DescriptorBinding>) {
        throw std::logic_error("legacy command-list descriptor bindings are not implemented by this backend");
    }
    virtual void pushConstants(std::span<const std::byte>) {
        throw std::logic_error("legacy command-list push constants are not implemented by this backend");
    }
    virtual void copyTexture(TextureHandle, TextureHandle) {
        throw std::logic_error("legacy command-list texture copy is not implemented by this backend");
    }
    virtual void clearTexture(TextureHandle) {
        throw std::logic_error("legacy command-list texture clear is not implemented by this backend");
    }
    virtual void generateMipmaps(TextureHandle) {
        throw std::logic_error("legacy command-list mipmap generation is not implemented by this backend");
    }
    virtual void buildAccelerationStructure(AccelerationStructureHandle) {
        throw std::logic_error("legacy command-list acceleration structures are not implemented by this backend");
    }
    // Typed (generation-checked) recording. Preview command lists that do not
    // implement the typed path fail explicitly instead of dropping commands.
    virtual void copyTextureEx(handles::TextureHandle, handles::TextureHandle) {
        throw std::logic_error("Typed command-list texture copy is not implemented by this backend");
    }
    virtual void blitTextureEx(handles::TextureHandle, handles::TextureHandle, std::array<std::uint32_t, 4>) {
        throw std::logic_error("Typed command-list texture blit is not implemented by this backend");
    }
    virtual void clearTextureEx(handles::TextureHandle) {
        throw std::logic_error("Typed command-list texture clear is not implemented by this backend");
    }
    virtual void clearTextureEx(handles::TextureHandle, const std::array<float, 4>&) {
        throw std::logic_error("Typed command-list colored texture clear is not implemented by this backend");
    }
    virtual void clearBufferEx(handles::BufferHandle, std::uint32_t) {
        throw std::logic_error("Typed command-list buffer clear is not implemented by this backend");
    }
    virtual void clearBufferEx(handles::BufferHandle, const std::array<float, 4>&) {
        throw std::logic_error("Typed command-list four-component buffer clear is not implemented by this backend");
    }
    virtual void generateMipmapsEx(handles::TextureHandle) {
        throw std::logic_error("Typed command-list mipmap generation is not implemented by this backend");
    }
    virtual void copyBufferEx(handles::BufferHandle, handles::BufferHandle) {
        throw std::logic_error("Typed command-list buffer copy is not implemented by this backend");
    }
    // Writes a dynamic buffer through staging owned by the active frame and
    // records the copy into this command list. Unlike Device::uploadBufferEx,
    // this path never submits or waits on a transfer-only command buffer.
    virtual void uploadBufferEx(handles::BufferHandle, std::span<const std::byte>, std::size_t = 0) {
        throw std::logic_error("Typed command-list buffer upload is not implemented by this backend");
    }
    // Ends and submits the recorded GPU work, waits for its fence, then
    // resumes recording on the same command list. CPU readback hosts use
    // this boundary before issuing immediate transfers on another context.
    virtual void flushAndWaitForHostReadbackEx() {
        throw std::logic_error("Host readback boundary is not implemented by this backend");
    }
    virtual void bindPipelineEx(handles::PipelineHandle) {
        throw std::logic_error("Typed command-list pipelines are not implemented by this backend");
    }
    virtual void bindDescriptorSetEx(handles::DescriptorSetHandle, std::uint32_t = 0) {
        throw std::logic_error("Typed command-list descriptor sets are not implemented by this backend");
    }
    virtual void pushConstantsEx(std::span<const std::byte>) {
        throw std::logic_error("Typed command-list push constants are not implemented by this backend");
    }
    virtual void beginRenderingEx(handles::TextureHandle, bool = false) {
        throw std::logic_error("Typed command-list rendering is not implemented by this backend");
    }
    virtual void beginRenderingEx(const RenderingInfoEx&) {
        throw std::logic_error("Typed multi-attachment rendering is not implemented by this backend");
    }
    virtual void endRenderingEx() {
        throw std::logic_error("Typed command-list rendering is not implemented by this backend");
    }
    virtual void memoryBarrierEx() {
        throw std::logic_error("Typed command-list memory barriers are not implemented by this backend");
    }
    // Orders a transfer read before a following transfer write. This is
    // intentionally narrower than memoryBarrierEx so copy-to-copy hazards
    // do not depend on a later shader barrier.
    virtual void transferBarrierEx() {
        throw std::logic_error("Typed command-list transfer barriers are not implemented by this backend");
    }
    virtual void accelerationStructureBarrierEx() {
        throw std::logic_error("Typed acceleration barriers are not implemented by this backend");
    }
    virtual void buildBlasEx(handles::AccelerationStructureHandle, const BlasGeometryDesc&, bool) {
        throw std::logic_error("Typed BLAS command recording is not implemented by this backend");
    }
    virtual void buildTlasEx(handles::AccelerationStructureHandle, std::span<const AccelerationInstanceDesc>, bool) {
        throw std::logic_error("Typed TLAS command recording is not implemented by this backend");
    }
    virtual void transitionEx(handles::TextureHandle) {
        throw std::logic_error("Typed command-list texture transitions are not implemented by this backend");
    }
    virtual void traceRaysEx(handles::PipelineHandle, handles::ShaderBindingTableHandle, std::uint32_t, std::uint32_t,
                             std::uint32_t = 1) {
        throw std::logic_error("Typed command-list ray tracing is not implemented by this backend");
    }
};

// A native renderer returns the last typed color resource it wrote. The
// presentation backend owns the conversion into its swapchain/viewport
// target, so native runtimes never need to know about SDL or Vulkan images.
struct NativeFrameOutput {
    handles::TextureHandle texture{};
    Extent3D extent{};
    PixelFormat format{PixelFormat::rgba8Unorm};

    [[nodiscard]] bool valid() const noexcept {
        return texture.valid() && extent.width != 0 && extent.height != 0 && extent.depth == 1;
    }
};

using NativeFrameRecorder = std::function<std::optional<NativeFrameOutput>(CommandList&, const RenderTargetDesc&)>;

class Device {
  public:
    virtual ~Device() = default;
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    [[nodiscard]] virtual const DeviceCapabilities& capabilities() const noexcept = 0;
    [[nodiscard]] virtual const GraphicsConvention& convention() const noexcept = 0;
    [[nodiscard]] virtual RendererKind activeRenderer() const noexcept = 0;
    // The built-in deform pass is optional for non-Vulkan/Preview backends.
    // Native geometry uses these handles only when the backend exposes the
    // typed compute pipeline required to populate its BLAS input buffer.
    [[nodiscard]] virtual handles::PipelineHandle nativeDeformPipeline() const noexcept {
        return {};
    }
    [[nodiscard]] virtual handles::DescriptorSetLayoutHandle nativeDeformDescriptorLayout() const noexcept {
        return {};
    }
    // Native postprocess FX passes use the renderer-owned fullscreen triangle
    // vertex shader while retaining their effect-authored fragment shader.
    [[nodiscard]] virtual handles::ShaderHandle nativeFullscreenVertexShader() const noexcept {
        return {};
    }
    [[nodiscard]] virtual handles::PipelineHandle nativeEnvironmentEquirectPipeline() const noexcept {
        return {};
    }
    [[nodiscard]] virtual handles::DescriptorSetLayoutHandle nativeEnvironmentEquirectLayout() const noexcept {
        return {};
    }
    [[nodiscard]] virtual handles::PipelineHandle nativeEnvironmentPrefilterPipeline() const noexcept {
        return {};
    }
    [[nodiscard]] virtual handles::DescriptorSetLayoutHandle nativeEnvironmentPrefilterLayout() const noexcept {
        return {};
    }
    // Native RT runtimes can use the backend-neutral rebuild/refit policy
    // without downcasting the device. Preview/mock devices return nullptr.
    [[nodiscard]] virtual IAccelerationBackend* nativeAccelerationBackend() noexcept {
        return nullptr;
    }
    virtual void selectRenderer(RendererKind requested) = 0;
    virtual void resize() = 0;
    virtual void beginUiFrame() = 0;
    virtual void renderFrame() = 0;
    // Returns the frame-in-flight slot whose command buffer is currently
    // recording. Dynamic native resources use this to select a private slot
    // without updating resources still referenced by an older frame.
    [[nodiscard]] virtual std::size_t currentFrameSlot() const noexcept {
        return 0;
    }
    // The callback is invoked while the backend's frame command buffer is
    // recording. An empty result keeps the existing Preview recording path;
    // a valid result is composited into the viewport/swapchain by the
    // backend. Preview and mock devices accept only an empty callback.
    virtual void setNativeFrameRecorder(NativeFrameRecorder recorder) {
        if (recorder)
            throw std::logic_error("native frame recording is not implemented by this backend");
    }
    // Native implementation gates are published only after the coordinator
    // has successfully initialized the requested runtime. Hardware feature
    // discovery remains independent from this application/runtime state.
    virtual void setNativeRendererAvailability(bool, bool) {}
    virtual void setPreviewViewportExtent(const RenderTargetDesc&) {}
    [[nodiscard]] virtual PreviewViewport previewViewport() const noexcept {
        return {};
    }
    // Returns the most recently completed preview GPU interval. The sample may
    // belong to an earlier submitted frame because GPU work is asynchronous.
    // Backends that do not expose timestamp queries report zero.
    [[nodiscard]] virtual std::uint64_t previewGpuNanoseconds() const noexcept {
        return 0;
    }
    // A nonblocking one-pixel depth pick. A new request supersedes older picks.
    virtual void requestPreviewFocusPick(std::array<float, 2>) {}
    virtual void cancelPreviewFocusPick() {}
    // Null disables physical aperture sampling; (0,0) is an active central ray.
    virtual void setPreviewLensSample(std::optional<std::array<float, 2>>) {}
    [[nodiscard]] virtual std::optional<std::array<float, 3>> pollPreviewFocusPick() {
        return std::nullopt;
    }
    [[nodiscard]] virtual std::optional<PreviewFocusSample> pollPreviewFocusSample() {
        if (const auto point = pollPreviewFocusPick()) {
            PreviewFocusSample sample;
            sample.worldPoint = *point;
            return sample;
        }
        return std::nullopt;
    }
    // Per-pass breakdown of the same interval.
    [[nodiscard]] virtual PreviewPassTimings previewPassTimings() const noexcept {
        return {};
    }
    // Renders the current preview scene without ImGui and returns a CPU image.
    // Backends that do not provide an offscreen target report this explicitly.
    [[nodiscard]] virtual core::ImageRgba8 renderToImage(const RenderTargetDesc&) {
        throw std::logic_error("offscreen rendering is not implemented by this backend");
    }
    // Applies the preview's common Bloom/color-management/FXAA output pass to
    // an already integrated, premultiplied linear RGBA16F image. Spatial scene
    // effects and physical lens sampling must have been evaluated before this.
    [[nodiscard]] virtual core::ImageRgba8 renderPreviewHdrToImage(const RenderTargetDesc&,
                                                                   std::span<const std::uint8_t>) {
        throw std::logic_error("preview HDR final output is not implemented by this backend");
    }
    [[nodiscard]] virtual bool supportsPipelinedReadback() const noexcept {
        return false;
    }
    // At most three outstanding tickets. Collect each ticket exactly once before reusing its slot.
    [[nodiscard]] virtual std::uint64_t enqueueRenderToImage(const RenderTargetDesc&) {
        throw std::logic_error("pipelined readback is not implemented by this backend");
    }
    [[nodiscard]] virtual std::optional<core::ImageRgba8> collectRenderedImage(std::uint64_t, bool = true) {
        throw std::logic_error("pipelined readback is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::TextureHandle previewHdrTexture() const noexcept {
        return {};
    }
    [[nodiscard]] virtual core::ImageRgba8 previewDisplayBackground() const {
        return {1, 1, {255, 255, 255, 255}};
    }
    virtual void waitIdle() = 0;
    // An empty vertex/index pair unloads the model mesh.
    virtual void uploadPreviewMesh(std::span<const PreviewVertex> vertices, std::span<const std::uint32_t> indices) = 0;
    virtual void updatePreviewVertices(std::span<const PreviewVertex> vertices) = 0;
    virtual void updatePreviewBones(std::span<const PreviewBoneTransform> bones) = 0;
    virtual void uploadPreviewMorphDeltas(std::span<const PreviewMorphDelta> deltas) = 0;
    virtual void updatePreviewMorphWeights(std::span<const float> weights) = 0;
    virtual void updatePreviewMaterials(std::span<const PreviewMaterial> materials) = 0;
    virtual void updatePreviewDraws(std::span<const PreviewDraw> draws) = 0;
    virtual void uploadPreviewTextures(std::span<const PreviewTexture> textures) = 0;
    virtual void uploadPreviewBackground(std::span<const PreviewTexture> textures) = 0;
    // Returns the preview renderer to its empty/fallback state. Project
    // lifecycle resets use this to release GPU resources from the old scene.
    virtual void clearPreviewResources() = 0;
    virtual void updatePreviewScene(const PreviewScene& scene) = 0;
    virtual void updatePreviewEnvironment(const PreviewEnvironment&) {}
    // Quality effects requested by the project. The device resolves the settings
    // against its quality profile and device capabilities; callers read the
    // result back through previewResolvedEffects() so the UI can show the state
    // that is actually being rendered.
    virtual void setPreviewRenderSettings(const PreviewRenderSettings&) {}
    [[nodiscard]] virtual PreviewRenderSettings previewRenderSettings() const noexcept {
        return {};
    }
    [[nodiscard]] virtual ResolvedPreviewEffects previewResolvedEffects() const noexcept {
        return {};
    }
    // Bitmask of PreviewEffectSupport values the current device and quality
    // profile can run. Effects not listed here must be reported as unavailable.
    [[nodiscard]] virtual std::uint32_t previewEffectSupport() const noexcept {
        return 0;
    }
    [[nodiscard]] virtual bool supportsTextureFormat(PixelFormat, ResourceUsage) const noexcept {
        return false;
    }
    [[nodiscard]] virtual std::uint32_t environmentFaceSizeLimit() const noexcept {
        return 512;
    }
    virtual void setPreviewJitter(float, float) {}
    virtual void invalidatePreviewHistory() {}
    virtual void setPreviewStillQuality(bool) {}

    [[nodiscard]] virtual BufferHandle createBuffer(const BufferDesc& desc) = 0;
    [[nodiscard]] virtual TextureHandle createTexture(const TextureDesc& desc) = 0;
    // Optional portions of the backend contract. Preview backends keep these
    // methods unavailable; RT/FX backends override them when Vulkan features
    // are available. Unsupported calls fail explicitly instead of returning
    // a zero handle that could be mistaken for a valid resource.
    [[nodiscard]] virtual TextureViewHandle createTextureView(TextureHandle) {
        throw std::logic_error("Texture views are not implemented by this backend");
    }
    [[nodiscard]] virtual SamplerHandle createSampler() {
        throw std::logic_error("Samplers are not implemented by this backend");
    }
    [[nodiscard]] virtual ShaderHandle createShader(const ShaderDesc&) {
        throw std::logic_error("Shaders are not implemented by this backend");
    }
    [[nodiscard]] virtual PipelineHandle createGraphicsPipeline(const PipelineDesc&) {
        throw std::logic_error("Graphics pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual PipelineHandle createComputePipeline(const PipelineDesc&) {
        throw std::logic_error("Compute pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual PipelineHandle createRayTracingPipeline(const RayTracingPipelineDesc&) {
        throw std::logic_error("Ray-tracing pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual AccelerationStructureHandle createBLAS(BufferHandle) {
        throw std::logic_error("BLAS is not implemented by this backend");
    }
    [[nodiscard]] virtual AccelerationStructureHandle createTLAS(std::span<const AccelerationStructureHandle>) {
        throw std::logic_error("TLAS is not implemented by this backend");
    }

    // ---- Typed resource creation (3D/mip/array/typed usage) ----
    // TextureResourceDesc already carries dimension/extent/mipLevels/arrayLayers
    // so 2D, 3D, cube, mip chains, and texture arrays share one entry point.
    // All new virtuals default to logic_error so Preview backends keep building
    // without modification; FX/RT backends override them. Mock devices use the
    // same defaults for unit testing.
    [[nodiscard]] virtual handles::TextureHandle createTextureEx(const TextureResourceDesc&) {
        throw std::logic_error("Typed textures are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::BufferHandle createBufferEx(const BufferResourceDesc&) {
        throw std::logic_error("Typed buffers are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::SamplerHandle createSamplerEx() {
        throw std::logic_error("Typed samplers are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::SamplerHandle createSamplerEx(const SamplerResourceDesc& desc) {
        static_cast<void>(desc);
        return createSamplerEx();
    }
    [[nodiscard]] virtual handles::ShaderHandle createShaderEx(const ShaderDesc&) {
        throw std::logic_error("Typed shaders are not implemented by this backend");
    }
    virtual void destroyShaderEx(handles::ShaderHandle) {
        throw std::logic_error("Typed shader destroy is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::AccelerationStructureHandle createBlasEx(const BlasGeometryDesc&) {
        throw std::logic_error("Typed BLAS is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::AccelerationStructureHandle rebuildBlasEx(handles::AccelerationStructureHandle,
                                                                             const BlasGeometryDesc&) {
        throw std::logic_error("Typed BLAS rebuild is not implemented by this backend");
    }
    virtual void refitBlasEx(handles::AccelerationStructureHandle, const BlasGeometryDesc&) {
        throw std::logic_error("Typed BLAS refit is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::AccelerationStructureHandle createTlasEx(std::span<const AccelerationInstanceDesc>) {
        throw std::logic_error("Typed TLAS is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::AccelerationStructureHandle
    rebuildTlasEx(handles::AccelerationStructureHandle, std::span<const AccelerationInstanceDesc>) {
        throw std::logic_error("Typed TLAS rebuild is not implemented by this backend");
    }
    virtual void updateTlasEx(handles::AccelerationStructureHandle, std::span<const AccelerationInstanceDesc>) {
        throw std::logic_error("Typed TLAS update is not implemented by this backend");
    }
    virtual void destroyAccelerationStructureEx(handles::AccelerationStructureHandle) {
        throw std::logic_error("Typed acceleration-structure destroy is not implemented by this backend");
    }
    // ---- destroy / retirement ----
    // Backends that defer every typed destruction until GPU completion can
    // override this barrier. Callers must replace, rather than overwrite, resources.
    virtual void prepareResourceDestruction() {
        waitIdle();
    }
    virtual void destroyTextureEx(handles::TextureHandle) {
        throw std::logic_error("Typed texture destroy is not implemented by this backend");
    }
    virtual void destroyBufferEx(handles::BufferHandle) {
        throw std::logic_error("Typed buffer destroy is not implemented by this backend");
    }
    virtual void destroySamplerEx(handles::SamplerHandle) {
        throw std::logic_error("Typed sampler destroy is not implemented by this backend");
    }
    virtual void retireTextureEx(handles::TextureHandle, std::uint64_t /*frameIndex*/) {
        throw std::logic_error("Typed texture retirement is not implemented by this backend");
    }
    virtual void retireBufferEx(handles::BufferHandle, std::uint64_t /*frameIndex*/) {
        throw std::logic_error("Typed buffer retirement is not implemented by this backend");
    }
    // ---- descriptor ----
    [[nodiscard]] virtual handles::DescriptorSetHandle allocateDescriptorSetEx(std::span<const DescriptorBindingEx>) {
        throw std::logic_error("Typed descriptor sets are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::DescriptorSetHandle allocateDescriptorSetEx(handles::DescriptorSetLayoutHandle,
                                                                               std::span<const DescriptorBindingEx>) {
        throw std::logic_error("Typed descriptor sets are not implemented by this backend");
    }
    virtual void updateDescriptorSetEx(handles::DescriptorSetHandle, std::span<const DescriptorBindingEx>) {
        throw std::logic_error("Typed descriptor update is not implemented by this backend");
    }
    virtual void destroyDescriptorSetEx(handles::DescriptorSetHandle) {
        throw std::logic_error("Typed descriptor destroy is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::DescriptorSetLayoutHandle
    createDescriptorSetLayoutEx(const DescriptorSetLayoutDesc&) {
        throw std::logic_error("Typed descriptor set layouts are not implemented by this backend");
    }
    virtual void destroyDescriptorSetLayoutEx(handles::DescriptorSetLayoutHandle) {
        throw std::logic_error("Typed descriptor set layout destroy is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::PipelineLayoutHandle createPipelineLayoutEx(const PipelineLayoutDesc&) {
        throw std::logic_error("Typed pipeline layouts are not implemented by this backend");
    }
    virtual void destroyPipelineLayoutEx(handles::PipelineLayoutHandle) {
        throw std::logic_error("Typed pipeline layout destroy is not implemented by this backend");
    }
    // ---- pipeline / SBT ----
    [[nodiscard]] virtual handles::PipelineHandle createGraphicsPipelineEx(const PipelineDesc&) {
        throw std::logic_error("Typed graphics pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::PipelineHandle createGraphicsPipelineEx(const GraphicsPipelineDescEx&) {
        throw std::logic_error("Typed graphics pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::PipelineHandle createComputePipelineEx(const PipelineDesc&) {
        throw std::logic_error("Typed compute pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::PipelineHandle createComputePipelineEx(const ComputePipelineDescEx&) {
        throw std::logic_error("Typed compute pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::PipelineHandle createRayTracingPipelineEx(const RayTracingPipelineDesc&) {
        throw std::logic_error("Typed ray-tracing pipelines are not implemented by this backend");
    }
    [[nodiscard]] virtual handles::PipelineHandle createRayTracingPipelineEx(const RayTracingPipelineDescEx&) {
        throw std::logic_error("Typed ray-tracing pipelines are not implemented by this backend");
    }
    virtual void destroyPipelineEx(handles::PipelineHandle) {
        throw std::logic_error("Typed pipeline destroy is not implemented by this backend");
    }
    [[nodiscard]] virtual handles::ShaderBindingTableHandle createShaderBindingTable(const ShaderBindingTableDesc&) {
        throw std::logic_error("Shader binding tables are not implemented by this backend");
    }
    virtual void destroyShaderBindingTable(handles::ShaderBindingTableHandle) {
        throw std::logic_error("Shader binding table destroy is not implemented by this backend");
    }
    // ---- copy / clear (typed, incl. mip generation) ----
    virtual void copyBufferEx(handles::BufferHandle, handles::BufferHandle) {
        throw std::logic_error("Typed buffer copy is not implemented by this backend");
    }
    virtual void copyBufferToTextureEx(handles::BufferHandle, handles::TextureHandle) {
        throw std::logic_error("Typed buffer-to-texture copy is not implemented by this backend");
    }
    virtual void copyTextureToBufferEx(handles::TextureHandle, handles::BufferHandle) {
        throw std::logic_error("Typed texture-to-buffer copy is not implemented by this backend");
    }
    virtual void copyTextureEx(handles::TextureHandle, handles::TextureHandle) {
        throw std::logic_error("Typed texture copy is not implemented by this backend");
    }
    virtual void clearTextureEx(handles::TextureHandle, const std::array<float, 4>&) {
        throw std::logic_error("Typed texture clear is not implemented by this backend");
    }
    virtual void clearBufferEx(handles::BufferHandle, std::uint32_t) {
        throw std::logic_error("Typed buffer clear is not implemented by this backend");
    }
    virtual void clearBufferEx(handles::BufferHandle, const std::array<float, 4>&) {
        throw std::logic_error("Typed four-component buffer clear is not implemented by this backend");
    }
    virtual void generateMipmapsEx(handles::TextureHandle) {
        throw std::logic_error("Typed mipmap generation is not implemented by this backend");
    }
    // ---- external memory ----
    [[nodiscard]] virtual handles::TextureHandle importExternalTexture(const ExternalTextureImportDesc&) {
        throw std::logic_error("External texture import is not implemented by this backend");
    }
    // ---- readback / upload ----
    virtual void uploadTextureEx(handles::TextureHandle, std::span<const std::uint8_t>, std::uint32_t /*mipLevel*/,
                                 std::uint32_t /*arrayLayer*/) {
        throw std::logic_error("Typed texture upload is not implemented by this backend");
    }
    [[nodiscard]] virtual std::vector<std::uint8_t>
    readbackTextureEx(handles::TextureHandle, std::uint32_t /*mipLevel*/, std::uint32_t /*arrayLayer*/) {
        throw std::logic_error("Typed texture readback is not implemented by this backend");
    }
    // Packed payloads in request order; backend-specific staging alignment is excluded.
    [[nodiscard]] virtual std::vector<std::uint8_t>
    readbackTextureSubresources(std::span<const TextureReadbackRequest> requests) {
        std::vector<std::uint8_t> bytes;
        for (const auto& request : requests) {
            const auto pixels = readbackTextureEx(request.texture, request.mipLevel, request.arrayLayer);
            bytes.insert(bytes.end(), pixels.begin(), pixels.end());
        }
        return bytes;
    }
    virtual void uploadBufferEx(handles::BufferHandle, std::span<const std::byte>, std::size_t /*offset*/) {
        throw std::logic_error("Typed buffer upload is not implemented by this backend");
    }
    [[nodiscard]] virtual std::vector<std::byte> readbackBufferEx(handles::BufferHandle, std::size_t /*offset*/,
                                                                  std::size_t /*size*/) {
        throw std::logic_error("Typed buffer readback is not implemented by this backend");
    }

  protected:
    Device() = default;
};

[[nodiscard]] std::unique_ptr<Device> createVulkanDevice(platform::Window& window, bool validation,
                                                         VulkanOptions options = {});
[[nodiscard]] std::string_view toString(RendererKind renderer) noexcept;

} // namespace dayo::graphics
