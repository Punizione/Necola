#include "AdsScopeRenderTarget.h"

#include "../../Vars.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <MinHook.h>
#include <spdlog/spdlog.h>
#include <Windows.h>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#define ADS_SCOPE_LOG_INFO(...) \
    do { if (G::Vars.adsScopeLog) spdlog::info(__VA_ARGS__); } while (false)
#define ADS_SCOPE_LOG_WARN(...) \
    do { if (G::Vars.adsScopeLog) spdlog::warn(__VA_ARGS__); } while (false)
#define ADS_SCOPE_LOG_ERROR(...) \
    do { if (G::Vars.adsScopeLog) spdlog::error(__VA_ARGS__); } while (false)

double ElapsedMsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

namespace F {
namespace {

constexpr char kFullFrameTextureName[] = "_rt_FullFrameFB";
constexpr char kRenderTargetTextureGroup[] = "RenderTargets";
constexpr int kMaxModelMaterials = 256;
constexpr float kZoomTransitionDuration = 0.3f;
constexpr std::size_t kMaxStudioDataSize = 64u * 1024u * 1024u;
constexpr int kMaxStudioBodyParts = 64;
constexpr int kMaxStudioModelsPerBodyPart = 256;
constexpr int kMaxStudioMeshesPerModel = 256;
constexpr float kMaxScopeZoom = 32.0f;
constexpr float kDefaultScopeZoom = 2.0f;
constexpr float kMaxScopeFovInput = 175.0f;
constexpr double kSavedZoomPrecision = 1000.0;
constexpr std::int32_t kStudioHeaderId = 0x54534449; // "IDST"

struct MeshUvUsage {
    IMaterial* material = nullptr;
    int meshCount = 0;
    std::size_t vertexCount = 0;
    float minU = std::numeric_limits<float>::infinity();
    float minV = std::numeric_limits<float>::infinity();
    float maxU = -std::numeric_limits<float>::infinity();
    float maxV = -std::numeric_limits<float>::infinity();
    double sumU = 0.0;
    double sumV = 0.0;
    double sumUSquared = 0.0;
    double sumVSquared = 0.0;
    double sumUV = 0.0;
    bool boundsValid = false;
};

struct UvCoverageEvidence {
    float minU = std::numeric_limits<float>::infinity();
    float minV = std::numeric_limits<float>::infinity();
    float maxU = -std::numeric_limits<float>::infinity();
    float maxV = -std::numeric_limits<float>::infinity();
    float sampledWidth = 0.0f;
    float sampledHeight = 0.0f;
    bool valid = false;
};

bool IsReadableSpan(const void* address, std::size_t size)
{
    if (!address || size == 0u) return false;

    auto current = reinterpret_cast<std::uintptr_t>(address);
    const auto end = current + size;
    if (end < current) return false;

    while (current < end) {
        MEMORY_BASIC_INFORMATION memory = {};
        if (!VirtualQuery(reinterpret_cast<const void*>(current), &memory, sizeof(memory))
            || memory.State != MEM_COMMIT
            || (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) {
            return false;
        }

        switch (memory.Protect & 0xFFu) {
            case PAGE_READONLY:
            case PAGE_READWRITE:
            case PAGE_WRITECOPY:
            case PAGE_EXECUTE_READ:
            case PAGE_EXECUTE_READWRITE:
            case PAGE_EXECUTE_WRITECOPY:
                break;
            default:
                return false;
        }

        const auto regionBegin = reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
        const auto regionSize = static_cast<std::uintptr_t>(memory.RegionSize);
        if (regionSize > std::numeric_limits<std::uintptr_t>::max() - regionBegin) {
            return false;
        }
        const std::uintptr_t regionEnd = regionBegin + regionSize;
        if (regionEnd <= current) return false;
        current = std::min<std::uintptr_t>(regionEnd, end);
    }
    return true;
}

struct StudioHeaderProbe {
    const studiohdr_t* address = nullptr;
    bool prefixReadable = false;
    std::int32_t id = 0;
    std::int32_t version = 0;
    std::int32_t length = 0;
    std::int32_t numTextures = 0;
    bool valid = false;
    const char* reason = "null header";
};

StudioHeaderProbe ProbeStudioHeader(const studiohdr_t* studio)
{
    StudioHeaderProbe probe;
    probe.address = studio;
    if (!studio) return probe;

    if (!IsReadableSpan(studio, STUDIOHDR_VERIFIED_PREFIX_SIZE)) {
        probe.reason = "unreadable verified prefix";
        return probe;
    }

    probe.prefixReadable = true;
    probe.id = studio->id;
    probe.version = studio->version;
    probe.length = studio->length;
    probe.numTextures = studio->numtextures;

    if (probe.id != kStudioHeaderId) {
        probe.reason = "id is not IDST";
    } else if (probe.length < static_cast<std::int32_t>(
                   STUDIOHDR_VERIFIED_PREFIX_SIZE)) {
        probe.reason = "declared length is smaller than verified prefix";
    } else if (static_cast<std::size_t>(probe.length) > kMaxStudioDataSize) {
        probe.reason = "declared length exceeds safety limit";
    } else if (probe.numTextures < 0
               || probe.numTextures > kMaxModelMaterials) {
        probe.reason = "texture count is out of range";
    } else {
        probe.valid = true;
        probe.reason = "valid";
    }
    return probe;
}

using EndRenderTargetAllocationFn = void(__thiscall*)(IMaterialSystem*);
EndRenderTargetAllocationFn g_originalEndRenderTargetAllocation = nullptr;
void* g_endRenderTargetAllocationTarget = nullptr;

void __fastcall EndRenderTargetAllocationDetour(IMaterialSystem* materialSystem, void*)
{
    // This is deliberately performed before the original End call: at this
    // point the engine-owned Begin/End allocation window is still open.
    AdsScopeRT.OnNativeRenderTargetAllocation(materialSystem);
    g_originalEndRenderTargetAllocation(materialSystem);
}

const VMatrix& IdentityTextureTransform()
{
    static const VMatrix identity = {
        {1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f},
    };
    return identity;
}

template <typename T>
const T* CheckedRelativeArray(const studiohdr_t* header,
                              const void* relativeBase, std::int32_t offset,
                              std::int32_t count)
{
    if (!header || !relativeBase || offset < 0 || count <= 0) return nullptr;

    const auto headerBegin = reinterpret_cast<std::uintptr_t>(header);
    const auto headerEnd = headerBegin + static_cast<std::size_t>(header->length);
    const auto relativeBegin = reinterpret_cast<std::uintptr_t>(relativeBase);
    if (headerEnd < headerBegin || relativeBegin < headerBegin
        || relativeBegin >= headerEnd) {
        return nullptr;
    }

    const auto arrayBegin = relativeBegin + static_cast<std::size_t>(offset);
    const auto byteCount = static_cast<std::size_t>(count) * sizeof(T);
    const auto arrayEnd = arrayBegin + byteCount;
    if (arrayBegin < relativeBegin || arrayEnd < arrayBegin
        || arrayBegin < headerBegin || arrayEnd > headerEnd) {
        return nullptr;
    }
    return reinterpret_cast<const T*>(arrayBegin);
}

MeshUvUsage* FindMeshUsage(std::vector<MeshUvUsage>& usages, IMaterial* material)
{
    auto found = std::find_if(usages.begin(), usages.end(),
        [material](const MeshUvUsage& usage) { return usage.material == material; });
    return found == usages.end() ? nullptr : &*found;
}

const MeshUvUsage* FindMeshUsage(const std::vector<MeshUvUsage>& usages,
                                 IMaterial* material)
{
    auto found = std::find_if(usages.begin(), usages.end(),
        [material](const MeshUvUsage& usage) { return usage.material == material; });
    return found == usages.end() ? nullptr : &*found;
}

bool AnalyzeScopeMaterialMeshes(const DrawModelState_t& state,
                                const ModelRenderInfo_t& info,
                                const std::vector<IMaterial*>& modelMaterials,
                                const std::vector<IMaterial*>& candidates,
                                std::vector<MeshUvUsage>& usages,
                                const char*& failureReason)
{
    failureReason = "unknown runtime model-data failure";
    usages.clear();
    for (IMaterial* candidate : candidates) {
        if (!candidate || FindMeshUsage(usages, candidate)) continue;
        MeshUvUsage usage;
        usage.material = candidate;
        usages.push_back(usage);
    }
    if (usages.empty()) return true;

    if (state.m_lod < 0 || state.m_lod >= MAX_NUM_LODS) {
        failureReason = "current draw LOD is outside the studio LOD table";
        return false;
    }

    const studiohdr_t* studio = I::ModelInfo
        ? I::ModelInfo->GetStudiomodel(info.pModel) : nullptr;
    const StudioHeaderProbe studioProbe = ProbeStudioHeader(studio);
    if (!studioProbe.valid
        || !IsReadableSpan(studio, static_cast<std::size_t>(studio->length))) {
        failureReason = studioProbe.valid
            ? "declared studio data span is unreadable" : studioProbe.reason;
        return false;
    }

    if (studio->numtextures < 0 || studio->numtextures > kMaxModelMaterials
        || studio->numskinref <= 0 || studio->numskinref > kMaxModelMaterials
        || studio->numskinfamilies <= 0 || studio->numskinfamilies > 32
        || studio->numbodyparts <= 0
        || studio->numbodyparts > kMaxStudioBodyParts) {
        failureReason = "studio texture, skin, or body counts are out of range";
        return false;
    }

    const auto skinRefCount = studio->numskinref * studio->numskinfamilies;
    const auto skinRefs = CheckedRelativeArray<std::int16_t>(
        studio, studio, studio->skinindex, skinRefCount);
    const auto bodyParts = CheckedRelativeArray<mstudiobodyparts_t>(
        studio, studio, studio->bodypartindex, studio->numbodyparts);
    if (!skinRefs || !bodyParts) {
        failureReason = "studio skin or body table lies outside the resident header";
        return false;
    }

    if (info.body < 0) {
        failureReason = "current draw body value is invalid";
        return false;
    }
    // Retail rendering keeps the first skin-family table when the entity skin
    // does not name an additional family. Mirror that behavior instead of
    // rejecting a ViewModel the engine has already drawn successfully.
    const int skin = info.skin > 0 && info.skin < studio->numskinfamilies
        ? info.skin : 0;
    const int body = info.body;
    for (int bodyPartIndex = 0; bodyPartIndex < studio->numbodyparts;
         ++bodyPartIndex) {
        const mstudiobodyparts_t& bodyPart = bodyParts[bodyPartIndex];
        if (bodyPart.nummodels <= 0
            || bodyPart.nummodels > kMaxStudioModelsPerBodyPart
            || bodyPart.base <= 0) {
            failureReason = "studio body-part model selection is invalid";
            return false;
        }

        const int selectedModel = (body / bodyPart.base) % bodyPart.nummodels;
        const auto models = CheckedRelativeArray<mstudiomodel_t>(
            studio, &bodyPart, bodyPart.modelindex, bodyPart.nummodels);
        if (!models) {
            failureReason = "studio body-part model table lies outside the resident header";
            return false;
        }

        const mstudiomodel_t& model = models[selectedModel];
        if (model.numvertices < 0 || model.nummeshes < 0
            || model.nummeshes > kMaxStudioMeshesPerModel) {
            failureReason = "studio model vertex or mesh count is invalid";
            return false;
        }
        if (model.nummeshes == 0) continue;

        const auto meshes = CheckedRelativeArray<mstudiomesh_t>(
            studio, &model, model.meshindex, model.nummeshes);
        if (!meshes) {
            failureReason = "studio mesh table lies outside the resident header";
            return false;
        }

        // pVertexData is the base of the external vertex store, not this
        // mstudiomodel_t's local range. Use the canonical Studio accessor so
        // model.vertexindex is applied before each mesh's vertexoffset.
        const mstudiovertex_t* modelVertices = model.vertexdata.Vertex(0);
        if (!modelVertices) {
            failureReason = "current studio model has no resident vertex data";
            return false;
        }

        for (int meshIndex = 0; meshIndex < model.nummeshes; ++meshIndex) {
            const mstudiomesh_t& mesh = meshes[meshIndex];
            if (mesh.material < 0 || mesh.material >= studio->numskinref) {
                failureReason = "studio mesh material index is invalid";
                return false;
            }

            const int textureIndex = skinRefs[skin * studio->numskinref
                                              + mesh.material];
            if (textureIndex < 0
                || textureIndex >= static_cast<int>(modelMaterials.size())) {
                failureReason = "resolved skin material index is invalid";
                return false;
            }

            MeshUvUsage* usage = FindMeshUsage(usages, modelMaterials[textureIndex]);
            if (!usage) continue;
            const int lodVertexCount = mesh.vertexdata.numLODVertexes[state.m_lod];
            if (mesh.vertexoffset < 0 || lodVertexCount < 0
                || mesh.vertexoffset > model.numvertices
                || lodVertexCount > model.numvertices - mesh.vertexoffset) {
                failureReason = "scope mesh vertex range exceeds the studio model";
                return false;
            }
            if (lodVertexCount == 0) continue;

            const auto vertexSize = sizeof(mstudiovertex_t);
            const auto vertexOffset = static_cast<std::size_t>(mesh.vertexoffset);
            const auto vertexCount = static_cast<std::size_t>(lodVertexCount);
            if (vertexOffset > std::numeric_limits<std::size_t>::max() / vertexSize
                || vertexCount > std::numeric_limits<std::size_t>::max() / vertexSize) {
                failureReason = "scope mesh vertex byte range overflows";
                return false;
            }
            const auto byteOffset = vertexOffset * vertexSize;
            const auto modelVertexAddress =
                reinterpret_cast<std::uintptr_t>(modelVertices);
            if (byteOffset > std::numeric_limits<std::uintptr_t>::max()
                    - modelVertexAddress) {
                failureReason = "scope mesh vertex address overflows";
                return false;
            }
            const mstudiovertex_t* meshVertices =
                reinterpret_cast<const mstudiovertex_t*>(
                    modelVertexAddress + byteOffset);
            if (!IsReadableSpan(meshVertices, vertexCount * vertexSize)) {
                failureReason = "scope mesh external vertex span is unreadable";
                return false;
            }
            ++usage->meshCount;

            for (int vertexIndex = 0; vertexIndex < lodVertexCount; ++vertexIndex) {
                const mstudiovertex_t& vertex = meshVertices[vertexIndex];
                if (!std::isfinite(vertex.m_vecTexCoord.x)
                    || !std::isfinite(vertex.m_vecTexCoord.y)) {
                    failureReason = "scope mesh contains a non-finite UV coordinate";
                    return false;
                }
                usage->minU = std::min(usage->minU, vertex.m_vecTexCoord.x);
                usage->minV = std::min(usage->minV, vertex.m_vecTexCoord.y);
                usage->maxU = std::max(usage->maxU, vertex.m_vecTexCoord.x);
                usage->maxV = std::max(usage->maxV, vertex.m_vecTexCoord.y);
                ++usage->vertexCount;
                const double u = static_cast<double>(vertex.m_vecTexCoord.x);
                const double v = static_cast<double>(vertex.m_vecTexCoord.y);
                usage->sumU += u;
                usage->sumV += v;
                usage->sumUSquared += u * u;
                usage->sumVSquared += v * v;
                usage->sumUV += u * v;
            }
        }
    }

    for (MeshUvUsage& usage : usages) {
        const float width = usage.maxU - usage.minU;
        const float height = usage.maxV - usage.minV;
        usage.boundsValid = usage.meshCount > 0 && usage.vertexCount > 0
            && std::isfinite(width) && std::isfinite(height)
            && width > 0.0001f && height > 0.0001f;
    }
    failureReason = nullptr;
    return true;
}

void BuildVerticalUniformUvTransform(const MeshUvUsage& usage, VMatrix& output)
{
    std::memcpy(output, IdentityTextureTransform(), sizeof(VMatrix));
    const float height = usage.maxV - usage.minV;
    const float scale = 1.0f / height;
    const float centerU = (usage.minU + usage.maxU) * 0.5f;
    const float centerV = (usage.minV + usage.maxV) * 0.5f;

    // FullFrameFB scope meshes commonly compress the horizontal UV span to
    // compensate for a widescreen framebuffer. Derive one uniform scale only
    // from the vertical span, then center both axes without stretching that
    // author-provided aspect correction back into a square.
    output[0][0] = scale;
    output[0][3] = 0.5f - centerU * scale;
    output[1][1] = scale;
    output[1][3] = 0.5f - centerV * scale;
}

float TextureTransformScaleX(const VMatrix& transform, bool undefined)
{
    if (undefined) return 1.0f;

    // Source stores the transformed X basis in the first matrix column. Its
    // length preserves authored scale X even when the VMT also rotates the
    // texture. Scale Y and translation intentionally do not participate.
    const float scaleX = std::hypot(transform[0][0], transform[1][0]);
    return std::isfinite(scaleX) && scaleX > 0.0001f ? scaleX : 1.0f;
}

float RoundZoomToHundredth(float zoom)
{
    return std::round(zoom * 100.0f) / 100.0f;
}

double QuantizedSavedZoomValue(float zoom, float minimum, float maximum)
{
    const float normalizedMinimum = std::clamp(
        std::isfinite(minimum) ? minimum : 1.0f,
        1.0f, kDefaultScopeZoom);
    const float normalizedMaximum = std::clamp(
        std::isfinite(maximum) ? maximum : kMaxScopeZoom,
        kDefaultScopeZoom, kMaxScopeZoom);
    const float normalizedZoom = std::clamp(
        std::isfinite(zoom) ? zoom : kDefaultScopeZoom,
        normalizedMinimum, normalizedMaximum);

    auto tickAsFloat = [](std::int32_t tick) {
        return static_cast<float>(
            static_cast<double>(tick) / kSavedZoomPrecision);
    };

    std::int32_t minimumTick = static_cast<std::int32_t>(std::floor(
        static_cast<double>(normalizedMinimum) * kSavedZoomPrecision));
    if (tickAsFloat(minimumTick) < normalizedMinimum) ++minimumTick;

    std::int32_t maximumTick = static_cast<std::int32_t>(std::ceil(
        static_cast<double>(normalizedMaximum) * kSavedZoomPrecision));
    if (tickAsFloat(maximumTick) > normalizedMaximum) --maximumTick;

    const std::int32_t zoomTick = static_cast<std::int32_t>(std::round(
        static_cast<double>(normalizedZoom) * kSavedZoomPrecision));
    return static_cast<double>(std::clamp(
        zoomTick, minimumTick, maximumTick)) / kSavedZoomPrecision;
}

float QuantizeSavedZoom(float zoom, float minimum, float maximum)
{
    return static_cast<float>(
        QuantizedSavedZoomValue(zoom, minimum, maximum));
}

bool TransformUvPoint(const VMatrix& transform, float u, float v,
                      float& transformedU, float& transformedV)
{
    const float homogeneous = transform[3][0] * u + transform[3][1] * v
                            + transform[3][3];
    if (!std::isfinite(homogeneous) || std::fabs(homogeneous) <= 0.000001f) {
        return false;
    }

    transformedU = (transform[0][0] * u + transform[0][1] * v
                  + transform[0][3]) / homogeneous;
    transformedV = (transform[1][0] * u + transform[1][1] * v
                  + transform[1][3]) / homogeneous;
    return std::isfinite(transformedU) && std::isfinite(transformedV);
}

UvCoverageEvidence MeasureUvCoverage(const MeshUvUsage& usage,
                                     const VMatrix& transform)
{
    UvCoverageEvidence evidence;
    if (!usage.boundsValid) return evidence;

    const float corners[4][2] = {
        {usage.minU, usage.minV},
        {usage.minU, usage.maxV},
        {usage.maxU, usage.minV},
        {usage.maxU, usage.maxV},
    };
    for (const auto& corner : corners) {
        float u = 0.0f;
        float v = 0.0f;
        if (!TransformUvPoint(transform, corner[0], corner[1], u, v)) {
            return evidence;
        }
        evidence.minU = std::min(evidence.minU, u);
        evidence.minV = std::min(evidence.minV, v);
        evidence.maxU = std::max(evidence.maxU, u);
        evidence.maxV = std::max(evidence.maxV, v);
    }

    const float sampledMinU = std::clamp(evidence.minU, 0.0f, 1.0f);
    const float sampledMinV = std::clamp(evidence.minV, 0.0f, 1.0f);
    const float sampledMaxU = std::clamp(evidence.maxU, 0.0f, 1.0f);
    const float sampledMaxV = std::clamp(evidence.maxV, 0.0f, 1.0f);
    evidence.sampledWidth = std::max(0.0f, sampledMaxU - sampledMinU);
    evidence.sampledHeight = std::max(0.0f, sampledMaxV - sampledMinV);
    evidence.valid = std::isfinite(evidence.sampledWidth)
                  && std::isfinite(evidence.sampledHeight);
    return evidence;
}

double NormalizedUvSpread(double sum, double sumSquared,
                          std::size_t count, float span)
{
    if (count == 0 || !std::isfinite(span) || span <= 0.0001f) return 0.0;
    const double mean = sum / static_cast<double>(count);
    const double variance = std::max(
        0.0, sumSquared / static_cast<double>(count) - mean * mean);
    return std::sqrt(variance) / static_cast<double>(span);
}

double UvCorrelation(const MeshUvUsage& usage)
{
    if (usage.vertexCount == 0) return 0.0;
    const double count = static_cast<double>(usage.vertexCount);
    const double meanU = usage.sumU / count;
    const double meanV = usage.sumV / count;
    const double varianceU = std::max(0.0, usage.sumUSquared / count
                                           - meanU * meanU);
    const double varianceV = std::max(0.0, usage.sumVSquared / count
                                           - meanV * meanV);
    const double denominator = std::sqrt(varianceU * varianceV);
    if (!std::isfinite(denominator) || denominator <= 0.0000001) return 0.0;
    return (usage.sumUV / count - meanU * meanV) / denominator;
}

void LogUvEvidence(const char* kind, const MeshUvUsage* usage,
                   const VMatrix& transform, int textureWidth,
                   int textureHeight, const char* materialName)
{
    if (!G::Vars.adsScopeLog) return;
    if (!usage || !usage->boundsValid) {
        ADS_SCOPE_LOG_WARN("[ADS Scope] UV normalization plan unavailable: kind={} material={} meshes={} vertices={} reason=no finite resident UV bounds",
                     kind, materialName ? materialName : "<unnamed>",
                     usage ? usage->meshCount : 0,
                     usage ? usage->vertexCount : 0u);
        return;
    }

    const float rawWidth = usage->maxU - usage->minU;
    const float rawHeight = usage->maxV - usage->minV;
    const UvCoverageEvidence coverage = MeasureUvCoverage(*usage, transform);
    if (!coverage.valid) {
        ADS_SCOPE_LOG_WARN("[ADS Scope] UV normalization plan unavailable: kind={} material={} meshes={} vertices={} reason=texture transform produced invalid coordinates",
                     kind, materialName ? materialName : "<unnamed>",
                     usage->meshCount, usage->vertexCount);
        return;
    }

    const double spreadU = NormalizedUvSpread(
        usage->sumU, usage->sumUSquared, usage->vertexCount, rawWidth);
    const double spreadV = NormalizedUvSpread(
        usage->sumV, usage->sumVSquared, usage->vertexCount, rawHeight);
    const float effectiveWidth = coverage.sampledWidth
                               * static_cast<float>(std::max(1, textureWidth));
    const float effectiveHeight = coverage.sampledHeight
                                * static_cast<float>(std::max(1, textureHeight));
    const float rawEffectiveWidth = rawWidth
                                  * static_cast<float>(std::max(1, textureWidth));
    const float rawEffectiveHeight = rawHeight
                                   * static_cast<float>(std::max(1, textureHeight));
    const float horizontalGain = rawEffectiveWidth > 0.0001f
        ? effectiveWidth / rawEffectiveWidth : 0.0f;
    const float verticalGain = rawEffectiveHeight > 0.0001f
        ? effectiveHeight / rawEffectiveHeight : 0.0f;

    ADS_SCOPE_LOG_INFO("[ADS Scope] UV normalization plan: kind={} material={} meshes={} vertices={} raw=({:.6f},{:.6f})-({:.6f},{:.6f}) rawSpan=({:.6f},{:.6f}) spread=({:.6f},{:.6f}) correlation={:.6f} requestedTransform=[{:.6f},{:.6f},{:.6f};{:.6f},{:.6f},{:.6f}] plannedBounds=({:.6f},{:.6f})-({:.6f},{:.6f}) plannedSpan=({:.6f},{:.6f}) rawTexels=({:.1f},{:.1f}) plannedTexels=({:.1f},{:.1f}) gain=({:.3f},{:.3f}) coverage={:.2f}% topology=resident-vertices-only",
                 kind, materialName ? materialName : "<unnamed>",
                 usage->meshCount, usage->vertexCount,
                 usage->minU, usage->minV, usage->maxU, usage->maxV,
                 rawWidth, rawHeight, spreadU, spreadV,
                 UvCorrelation(*usage),
                 transform[0][0], transform[0][1], transform[0][3],
                 transform[1][0], transform[1][1], transform[1][3],
                 coverage.minU, coverage.minV,
                 coverage.maxU, coverage.maxV,
                 coverage.sampledWidth, coverage.sampledHeight,
                 rawEffectiveWidth, rawEffectiveHeight,
                 effectiveWidth, effectiveHeight,
                 horizontalGain, verticalGain,
                 coverage.sampledWidth * coverage.sampledHeight * 100.0f);
}

} // namespace

class ScopeMaterialOverridePacket {
public:
    enum class Operation : unsigned char {
        Apply,
        Restore,
    };

    explicit ScopeMaterialOverridePacket(ITexture* scopeTexture)
        : m_scopeTexture(scopeTexture)
    {
        if (m_scopeTexture) m_scopeTexture->AddRef();
    }

    ScopeMaterialOverridePacket(const ScopeMaterialOverridePacket&) = delete;
    ScopeMaterialOverridePacket& operator=(const ScopeMaterialOverridePacket&) = delete;

    void AddRef()
    {
        m_referenceCount.fetch_add(1, std::memory_order_relaxed);
    }

    void Release()
    {
        if (m_referenceCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
            delete this;
        }
    }

    void AddBinding(IMaterial* material, ITexture* originalTexture,
                    const VMatrix& originalTransform,
                    const VMatrix& scopeTransform,
                    bool replaceBaseTexture,
                    bool originalTransformUndefined)
    {
        Binding state;
        state.material = material;
        state.originalTexture = originalTexture;
        std::memcpy(state.originalTransform, originalTransform,
                    sizeof(state.originalTransform));
        std::memcpy(state.scopeTransform, scopeTransform,
                    sizeof(state.scopeTransform));
        state.replaceBaseTexture = replaceBaseTexture;
        state.originalTransformUndefined = originalTransformUndefined;
        m_bindings.push_back(state);

        if (material) material->AddRef();
        if (originalTexture) originalTexture->AddRef();
    }

    bool Empty() const
    {
        return m_bindings.empty();
    }

    void Execute(Operation operation) const
    {
        if (operation == Operation::Apply) {
            Apply();
        } else {
            Restore();
        }
    }

private:
    struct Binding {
        IMaterial* material = nullptr;
        ITexture* originalTexture = nullptr;
        VMatrix originalTransform = {};
        VMatrix scopeTransform = {};
        bool replaceBaseTexture = false;
        bool originalTransformUndefined = false;
    };

    ~ScopeMaterialOverridePacket()
    {
        for (const Binding& state : m_bindings) {
            if (state.originalTexture) state.originalTexture->Release();
            if (state.material) state.material->Release();
        }
        if (m_scopeTexture) m_scopeTexture->Release();
    }

    void Apply() const
    {
        for (const Binding& state : m_bindings) {
            if (!state.material) continue;

            bool foundTransform = false;
            IMaterialVar* transformVar = state.material->FindVar(
                "$basetexturetransform", &foundTransform, false);
            if (!foundTransform || !transformVar) continue;

            transformVar->SetMatrixValue(state.scopeTransform);
            if (!state.replaceBaseTexture || !m_scopeTexture) continue;

            bool foundBaseTexture = false;
            IMaterialVar* baseTextureVar = state.material->FindVar(
                "$basetexture", &foundBaseTexture, false);
            if (foundBaseTexture && baseTextureVar) {
                baseTextureVar->SetTextureValue(m_scopeTexture);
            }
        }
    }

    void Restore() const
    {
        for (const Binding& state : m_bindings) {
            if (!state.material) continue;

            if (state.replaceBaseTexture && state.originalTexture) {
                bool foundBaseTexture = false;
                IMaterialVar* baseTextureVar = state.material->FindVar(
                    "$basetexture", &foundBaseTexture, false);
                if (foundBaseTexture && baseTextureVar) {
                    baseTextureVar->SetTextureValue(state.originalTexture);
                }
            }

            bool foundTransform = false;
            IMaterialVar* transformVar = state.material->FindVar(
                "$basetexturetransform", &foundTransform, false);
            if (!foundTransform || !transformVar) continue;

            if (state.originalTransformUndefined) {
                transformVar->SetUndefined();
            } else {
                transformVar->SetMatrixValue(state.originalTransform);
            }
        }
    }

    std::atomic<int> m_referenceCount{1};
    std::vector<Binding> m_bindings;
    ITexture* m_scopeTexture = nullptr;
};

namespace {

class ScopeMaterialOverrideFunctor final : public CFunctor {
public:
    ScopeMaterialOverrideFunctor(ScopeMaterialOverridePacket* packet,
                                 ScopeMaterialOverridePacket::Operation operation)
        : m_packet(packet), m_operation(operation)
    {
        if (m_packet) m_packet->AddRef();
    }

    int AddRef() override
    {
        return m_referenceCount.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    int Release() override
    {
        const int remaining = m_referenceCount.fetch_sub(
            1, std::memory_order_acq_rel) - 1;
        if (remaining == 0) delete this;
        return remaining;
    }

    void operator()() override
    {
        if (m_packet) m_packet->Execute(m_operation);
    }

private:
    ~ScopeMaterialOverrideFunctor() override
    {
        if (m_packet) m_packet->Release();
    }

    std::atomic<int> m_referenceCount{1};
    ScopeMaterialOverridePacket* m_packet = nullptr;
    ScopeMaterialOverridePacket::Operation m_operation;
};

bool IsExecutableProtection(DWORD protection)
{
    if ((protection & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    switch (protection & 0xFFu) {
        case PAGE_EXECUTE:
        case PAGE_EXECUTE_READ:
        case PAGE_EXECUTE_READWRITE:
        case PAGE_EXECUTE_WRITECOPY:
            return true;
        default:
            return false;
    }
}

bool IsRetailCallQueueUsable(ICallQueue* callQueue, void*& verifiedVtable)
{
    verifiedVtable = nullptr;
    if (!callQueue || !IsReadableSpan(callQueue, sizeof(void*))) return false;

    void** vtable = *reinterpret_cast<void***>(callQueue);
    if (!vtable || !IsReadableSpan(vtable, sizeof(void*))) return false;

    void* queueFunctorInternal = vtable[0];
    if (!queueFunctorInternal) return false;

    HMODULE materialSystem = GetModuleHandleA("materialsystem.dll");
    if (!materialSystem) return false;

    MEMORY_BASIC_INFORMATION vtableMemory = {};
    MEMORY_BASIC_INFORMATION functionMemory = {};
    if (!VirtualQuery(vtable, &vtableMemory, sizeof(vtableMemory))
        || !VirtualQuery(queueFunctorInternal, &functionMemory,
                         sizeof(functionMemory))) {
        return false;
    }

    const bool valid = vtableMemory.AllocationBase == materialSystem
        && functionMemory.AllocationBase == materialSystem
        && IsExecutableProtection(functionMemory.Protect);
    if (valid) verifiedVtable = vtable;
    return valid;
}

} // namespace

bool AdsScopeRenderTarget::InstallNativeAllocationHook()
{
    if (m_nativeAllocationHookInstalled) return true;
    if (!I::MaterialSystem) {
        ADS_SCOPE_LOG_ERROR("[ADS Scope] Cannot install native RT allocation hook: material system is unavailable");
        return false;
    }

    const MH_STATUS initStatus = MH_Initialize();
    if (initStatus != MH_OK && initStatus != MH_ERROR_ALREADY_INITIALIZED) {
        ADS_SCOPE_LOG_ERROR("[ADS Scope] MinHook initialization failed before native RT allocation: {}",
                      MH_StatusToString(initStatus));
        return false;
    }

    constexpr size_t endRenderTargetAllocationSlot = 81;
    g_endRenderTargetAllocationTarget =
        (*reinterpret_cast<void***>(I::MaterialSystem))[endRenderTargetAllocationSlot];
    if (!g_endRenderTargetAllocationTarget) {
        ADS_SCOPE_LOG_ERROR("[ADS Scope] VMaterialSystem080 slot 81 is null");
        return false;
    }

    const MH_STATUS createStatus = MH_CreateHook(
        g_endRenderTargetAllocationTarget,
        reinterpret_cast<void*>(&EndRenderTargetAllocationDetour),
        reinterpret_cast<void**>(&g_originalEndRenderTargetAllocation));
    if (createStatus != MH_OK) {
        ADS_SCOPE_LOG_ERROR("[ADS Scope] Failed to hook native EndRenderTargetAllocation: {}",
                      MH_StatusToString(createStatus));
        return false;
    }

    const MH_STATUS enableStatus = MH_EnableHook(g_endRenderTargetAllocationTarget);
    if (enableStatus != MH_OK && enableStatus != MH_ERROR_ENABLED) {
        ADS_SCOPE_LOG_ERROR("[ADS Scope] Failed to enable native RT allocation hook: {}",
                      MH_StatusToString(enableStatus));
        return false;
    }

    m_nativeAllocationHookInstalled = true;
    ADS_SCOPE_LOG_INFO("[ADS Scope] Native RT allocation hook installed (VMaterialSystem080::EndRenderTargetAllocation)");
    return true;
}

void AdsScopeRenderTarget::OnNativeRenderTargetAllocation(IMaterialSystem* materialSystem)
{
    m_nativeAllocationObserved = true;
    if (m_renderTarget || m_renderTargetCreateAttempted || !materialSystem) return;

    m_renderTargetCreateAttempted = true;
    const int requestedSize = G::Vars.adsScopeRenderTargetSize;
    m_renderTarget = materialSystem->CreateNamedRenderTargetTextureEx2(
        TextureName,
        requestedSize,
        requestedSize,
        RT_SIZE_NO_CHANGE,
        materialSystem->GetBackBufferFormat(),
        MATERIAL_RT_DEPTH_SEPARATE,
        TEXTUREFLAGS_CLAMPS | TEXTUREFLAGS_CLAMPT,
        0);
    if (m_renderTarget) m_renderTarget->AddRef();

    if (!m_renderTarget || m_renderTarget->IsError() || !m_renderTarget->IsRenderTarget()
        || m_renderTarget->GetActualWidth() != requestedSize
        || m_renderTarget->GetActualHeight() != requestedSize) {
        if (m_renderTarget) {
            m_renderTarget->Release();
            m_renderTarget = nullptr;
        }
        ADS_SCOPE_LOG_ERROR("[ADS Scope] Native allocation failed or returned a non-{}x{} target for {}",
                      requestedSize, requestedSize, TextureName);
        return;
    }

    ADS_SCOPE_LOG_INFO("[ADS Scope] Registered {} inside the engine native RT allocation window ({}x{}, direct scene rendering)",
                 TextureName, requestedSize, requestedSize);
}

void AdsScopeRenderTarget::NormalizeConfig()
{
    // The monitor-style pass uses one target size, loaded from kpatch.ini
    // (AdsSupport.ScopeRenderTargetSize, sanitized in Vars::Load). Legacy
    // configuration values are normalized away before they can affect
    // allocation or reporting.
    G::Vars.adsScopeRenderEveryNFrames = std::clamp(G::Vars.adsScopeRenderEveryNFrames, 1, 4);

    auto finiteOr = [](float value, float fallback) {
        return std::isfinite(value) ? value : fallback;
    };
    G::Vars.adsScopeZoomMin = std::clamp(finiteOr(G::Vars.adsScopeZoomMin, 1.0f),
                                         1.0f, kDefaultScopeZoom);
    G::Vars.adsScopeZoomMax = std::clamp(finiteOr(G::Vars.adsScopeZoomMax,
                                                  kMaxScopeZoom),
                                         kDefaultScopeZoom,
                                         kMaxScopeZoom);
    G::Vars.adsScopeZoomStep = std::clamp(finiteOr(G::Vars.adsScopeZoomStep, 0.5f), 0.1f, 4.0f);
    // Retain ScopeZoomDefault in the config schema for backward compatibility.
    // It is now only the temporary fallback before a consumer material reveals
    // the unsaved-session entry magnification.
    G::Vars.adsScopeZoomDefault = std::clamp(kDefaultScopeZoom,
                                             G::Vars.adsScopeZoomMin,
                                             G::Vars.adsScopeZoomMax);

    for (auto& [modelName, zoom] : m_savedZoomByModel) {
        zoom = QuantizeSavedZoom(
            finiteOr(zoom, G::Vars.adsScopeZoomDefault),
            G::Vars.adsScopeZoomMin,
            G::Vars.adsScopeZoomMax);
    }
}

std::string AdsScopeRenderTarget::NormalizeModelZoomKey(const char* modelName)
{
    if (!modelName || !modelName[0]) return {};

    std::string key(modelName);
    for (char& character : key) {
        if (character == '\\') {
            character = '/';
        } else {
            character = static_cast<char>(
                std::tolower(static_cast<unsigned char>(character)));
        }
    }
    return key;
}

void AdsScopeRenderTarget::LoadZoomConfig(const nlohmann::json& doc)
{
    m_savedZoomByModel.clear();
    m_activeZoomModelKey.clear();

    const auto section = doc.find("AdsScopeZoom");
    if (section != doc.end() && section->is_object()) {
        G::Vars.adsScopeSaveZoom = section->value("SaveEnabled", false);
        const auto models = section->find("Models");
        if (models == section->end() || !models->is_object()) return;

        for (const auto& [rawModelName, value] : models->items()) {
            if (!value.is_number()) continue;

            float zoom = 0.0f;
            try {
                zoom = value.get<float>();
            } catch (...) {
                continue;
            }
            if (!std::isfinite(zoom)) continue;

            const std::string key = NormalizeModelZoomKey(rawModelName.c_str());
            if (key.empty()) continue;
            m_savedZoomByModel[key] = QuantizeSavedZoom(
                zoom, G::Vars.adsScopeZoomMin, G::Vars.adsScopeZoomMax);
        }
        return;
    }

    // A legacy global zoom cannot be assigned to a particular MDL safely.
    // Preserve only the old master switch until the next config write migrates
    // it into the independent section.
    const auto ads = doc.find("AdsSupport");
    G::Vars.adsScopeSaveZoom = ads != doc.end() && ads->is_object()
        ? ads->value("ScopeSaveZoom", false) : false;
}

void AdsScopeRenderTarget::SaveZoomConfig(nlohmann::json& doc) const
{
    auto& section = doc["AdsScopeZoom"];
    if (!section.is_object()) section = nlohmann::json::object();
    section["SaveEnabled"] = G::Vars.adsScopeSaveZoom;

    nlohmann::json models = nlohmann::json::object();
    for (const auto& [modelName, zoom] : m_savedZoomByModel) {
        if (modelName.empty() || !std::isfinite(zoom)) continue;
        const double normalizedZoom = QuantizedSavedZoomValue(
            zoom, G::Vars.adsScopeZoomMin, G::Vars.adsScopeZoomMax);
        // Assign a double reconstructed from decimal thousandths instead of
        // promoting the binary float directly. This keeps JSON from exposing
        // the float's round-trip tail (for example 2.299999952316284).
        models[modelName] = normalizedZoom;
    }
    section["Models"] = models;
}

void AdsScopeRenderTarget::Init()
{
    if (m_initialized) return;

    NormalizeConfig();
    m_zoom = std::clamp(kDefaultScopeZoom,
                        G::Vars.adsScopeZoomMin,
                        G::Vars.adsScopeZoomMax);
    m_zoomStart = m_zoom;
    m_zoomTarget = m_zoom;
    m_initialized = true;
}

void AdsScopeRenderTarget::Shutdown()
{
    ClearMaterialCache();
    if (m_renderTarget) {
        m_renderTarget->Release();
        m_renderTarget = nullptr;
    }
    m_initialized = false;
    m_renderTargetCreateAttempted = false;
    m_renderTargetReadyLogged = false;
    m_lastRenderedFrame = -1;
    m_zoomTransitionActive = false;
    m_savedZoomDirty = false;
    m_nativeAllocationMissingReported = false;
    m_scopePassLogged = false;
    m_scopePassActive = false;
}

void AdsScopeRenderTarget::OnLevelShutdown()
{
    ClearMaterialCache();
    m_lastRenderedFrame = -1;
    if (!m_renderTarget) m_renderTargetCreateAttempted = false;
}

void AdsScopeRenderTarget::OnLevelInit()
{
    // Creation must already have happened inside the engine-owned allocation
    // window. Level init only validates/adopts the named target.
    if (m_initialized && G::Vars.adsScopeRenderTarget) {
        EnsureRenderTarget();
    }
}

void AdsScopeRenderTarget::OnFeatureEnabledChanged(bool enabled, bool adsActive)
{
    if (!enabled) {
        ClearMaterialCache();
        m_lastRenderedFrame = -1;
        m_zoomTransitionActive = false;
        return;
    }

    if (!m_initialized) Init();
    EnsureRenderTarget();
    m_viewModelModelIndex = -1;
    m_viewModelEntityIndex = -1;
    UpdateMaterialBinding(adsActive);
}

bool AdsScopeRenderTarget::EnsureRenderTarget()
{
    if (m_renderTarget) {
        if (m_renderTarget->IsError() || !m_renderTarget->IsRenderTarget()
            || m_renderTarget->GetActualWidth() != G::Vars.adsScopeRenderTargetSize
            || m_renderTarget->GetActualHeight() != G::Vars.adsScopeRenderTargetSize) {
            ADS_SCOPE_LOG_ERROR("[ADS Scope] Rejecting {} because its actual size is {}x{}, expected {}x{}",
                          TextureName, m_renderTarget->GetActualWidth(),
                          m_renderTarget->GetActualHeight(), G::Vars.adsScopeRenderTargetSize,
                          G::Vars.adsScopeRenderTargetSize);
            m_renderTarget->Release();
            m_renderTarget = nullptr;
            return false;
        }
        if (!m_renderTargetReadyLogged) {
            ADS_SCOPE_LOG_INFO("[ADS Scope] Ready {} (requested={}x{}, actual={}x{})",
                         TextureName,
                         G::Vars.adsScopeRenderTargetSize,
                         G::Vars.adsScopeRenderTargetSize,
                         m_renderTarget->GetActualWidth(),
                         m_renderTarget->GetActualHeight());
            m_renderTargetReadyLogged = true;
        }
        return true;
    }
    if (!I::MaterialSystem || !G::Vars.adsScopeRenderTarget) return false;

    // Reuse an existing named target if another initialization path already made it.
    if (I::MaterialSystem->IsTextureLoaded(TextureName)) {
        ITexture* existing = I::MaterialSystem->FindTexture(TextureName, kRenderTargetTextureGroup, false);
        if (existing && !existing->IsError() && existing->IsRenderTarget()
            && existing->GetActualWidth() == G::Vars.adsScopeRenderTargetSize
            && existing->GetActualHeight() == G::Vars.adsScopeRenderTargetSize) {
            existing->AddRef();
            m_renderTarget = existing;
        } else if (existing && !existing->IsError()) {
            ADS_SCOPE_LOG_ERROR("[ADS Scope] Existing {} has incompatible dimensions or is not a render target",
                          TextureName);
        }
    }

    if (!m_renderTarget || m_renderTarget->IsError() || !m_renderTarget->IsRenderTarget()) {
        if (m_renderTarget) {
            m_renderTarget->Release();
            m_renderTarget = nullptr;
        }
        if (!m_renderTargetCreateAttempted && !m_nativeAllocationMissingReported) {
            ADS_SCOPE_LOG_ERROR("[ADS Scope] {} was not registered: the native RT allocation window was missed; late allocation is disabled",
                          TextureName);
            m_nativeAllocationMissingReported = true;
        }
        return false;
    }

    ADS_SCOPE_LOG_INFO("[ADS Scope] Ready {} (requested={}x{}, actual={}x{})",
                 TextureName,
                 G::Vars.adsScopeRenderTargetSize,
                 G::Vars.adsScopeRenderTargetSize,
                 m_renderTarget->GetActualWidth(),
                 m_renderTarget->GetActualHeight());
    m_renderTargetReadyLogged = true;
    return true;
}

bool AdsScopeRenderTarget::TextureNameEquals(const ITexture* texture, const char* expected)
{
    if (!texture || !expected) return false;
    const char* name = texture->GetName();
    return name && _stricmp(name, expected) == 0;
}

void AdsScopeRenderTarget::ClearMaterialBindings()
{
    const auto clearStart = std::chrono::steady_clock::now();
    const std::size_t bindingCount = m_materialBindings.size();
    for (auto& binding : m_materialBindings) {
        // Submitted draw packets own independent references and restore in
        // queue order. Session-cache teardown must not race the render thread
        // by reading or writing a shared material here.
        if (binding.originalTexture) binding.originalTexture->Release();
        if (binding.material) binding.material->Release();
    }

    m_materialBindings.clear();
    m_drawnModel = nullptr;
    m_drawnSkin = -1;
    m_drawnBody = -1;
    m_consumerScanComplete = false;
    m_consumerProbePassRendered = false;
    m_legacyDiagnosticDrawLogged = false;
    m_activeScanCacheKey.clear();
    if (G::Vars.adsScopeLog) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] clear bindings timing: bindings={} total={:.3f}ms",
                     bindingCount, ElapsedMsSince(clearStart));
    }
}

void AdsScopeRenderTarget::ClearMaterialCache()
{
    ParkActiveScanIntoCache();
    ClearMaterialBindings();
    for (auto& cached : m_scanCache) {
        ReleaseBindingList(cached.second.bindings);
    }
    m_scanCache.clear();
    m_activeScanCacheKey.clear();
    m_activeZoomModelKey.clear();
    m_scopeSessionActive = false;
    m_viewModelModelIndex = -1;
    m_viewModelEntityIndex = -1;
}

void AdsScopeRenderTarget::OnViewModelModelChanged(C_BaseViewModel* viewModel, bool adsActive)
{
    const int modelIndex = viewModel ? viewModel->m_nModelIndex() : -1;
    const int entityIndex = viewModel ? viewModel->entindex() : -1;
    if (modelIndex == m_viewModelModelIndex
        && entityIndex == m_viewModelEntityIndex) {
        UpdateMaterialBinding(adsActive);
        return;
    }

    const bool changedDuringScopeSession = m_scopeSessionActive
        && (m_viewModelModelIndex > 0 || m_viewModelEntityIndex > 0);
    ParkActiveScanIntoCache();
    ClearMaterialBindings();
    m_activeZoomModelKey.clear();
    if (changedDuringScopeSession) m_zoomAdjustedThisSession = false;
    m_viewModelModelIndex = modelIndex;
    m_viewModelEntityIndex = entityIndex;

    if (!m_initialized || !G::Vars.adsScopeRenderTarget || modelIndex <= 0
        || !I::ModelInfo || !I::MaterialSystem) {
        return;
    }

    EnsureRenderTarget();
    UpdateMaterialBinding(adsActive);
}

std::string AdsScopeRenderTarget::BuildScanCacheKey(const model_t* model,
                                                    int skin, int body)
{
    const char* modelName = model && I::ModelInfo
        ? I::ModelInfo->GetModelName(model) : nullptr;
    std::string key = NormalizeModelZoomKey(modelName);
    key += "|s";
    key += std::to_string(skin);
    key += "|b";
    key += std::to_string(body);
    return key;
}

void AdsScopeRenderTarget::ReleaseBindingList(std::vector<MaterialBinding>& bindings)
{
    for (auto& binding : bindings) {
        if (binding.originalTexture) binding.originalTexture->Release();
        if (binding.material) binding.material->Release();
    }
    bindings.clear();
}

void AdsScopeRenderTarget::ParkActiveScanIntoCache()
{
    if (m_activeScanCacheKey.empty()) return;

    ScanCacheEntry entry;
    entry.bindings = std::move(m_materialBindings);
    m_materialBindings.clear();

    while (m_scanCache.size() >= kMaxScanCacheEntries) {
        auto evicted = m_scanCache.begin();
        ReleaseBindingList(evicted->second.bindings);
        m_scanCache.erase(evicted);
    }
    m_scanCache[m_activeScanCacheKey] = std::move(entry);
    m_activeScanCacheKey.clear();
}

void AdsScopeRenderTarget::ObserveViewModelDraw(const DrawModelState_t& state,
                                                  const ModelRenderInfo_t& info)
{
    if (!m_scopeSessionActive || m_drawOverrideActive
        || !m_initialized || !G::Vars.adsScopeRenderTarget
        || info.entity_index <= 0 || info.entity_index != m_viewModelEntityIndex
        || !I::ModelInfo || !I::MaterialSystem) {
        return;
    }

    if (!info.pModel) return;

    const bool drawIdentityChanged = info.pModel != m_drawnModel
        || info.skin != m_drawnSkin
        || info.body != m_drawnBody;
    if (drawIdentityChanged) {
        ParkActiveScanIntoCache();
        const std::string nextKey = BuildScanCacheKey(info.pModel, info.skin, info.body);
        auto cached = m_scanCache.find(nextKey);
        if (cached != m_scanCache.end()) {
            // Identity seen before: adopt the parked bindings without touching
            // GetModelMaterials (the ~282 ms engine enumeration on
            // material-heavy models stays off the switch-back path).
            m_materialBindings = std::move(cached->second.bindings);
            m_scanCache.erase(cached);
            m_activeScanCacheKey = nextKey;
            m_consumerScanComplete = true;
            if (G::Vars.adsScopeLog) {
                ADS_SCOPE_LOG_INFO("[ADS Scope] scan cache adopted: key={} bindings={}",
                             nextKey, m_materialBindings.size());
            }
        } else {
            ClearMaterialBindings();
        }
        m_drawnModel = info.pModel;
        m_drawnSkin = info.skin;
        m_drawnBody = info.body;
    }

    if (G::Vars.adsScopeLog && !m_legacyDiagnosticDrawLogged) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB diagnostic local draw observed: entity={} modelIndex={} pModel={} pRenderable={}",
                     info.entity_index, m_viewModelModelIndex,
                     static_cast<const void*>(info.pModel),
                     static_cast<const void*>(info.pRenderable));
        m_legacyDiagnosticDrawLogged = true;
    }

    if (m_consumerScanComplete) return;

    // The model has already completed a real draw, so one fail-closed attempt
    // is enough for this ADS identity. A later ADS session retries from a clean
    // state; this session never rescans runtime model data every frame.
    ScanDrawnModelMaterials(state, info);
    m_consumerScanComplete = true;
    m_activeScanCacheKey = BuildScanCacheKey(info.pModel, info.skin, info.body);
}

bool AdsScopeRenderTarget::ScanDrawnModelMaterials(const DrawModelState_t& state,
                                                   const ModelRenderInfo_t& info)
{
    const auto scanStart = std::chrono::steady_clock::now();
    ScanStageTiming timing;
    const bool result = ScanDrawnModelMaterialsBody(state, info, timing);
    if (G::Vars.adsScopeLog) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] scan timing: total={:.3f}ms getModelMaterials={:.3f}ms uvLegacy={:.3f}ms uvDirect={:.3f}ms",
                     ElapsedMsSince(scanStart), timing.getModelMaterialsMs,
                     timing.uvLegacyMs, timing.uvDirectMs);
    }
    return result;
}

bool AdsScopeRenderTarget::ScanDrawnModelMaterialsBody(const DrawModelState_t& state,
                                                       const ModelRenderInfo_t& info,
                                                       ScanStageTiming& timing)
{
    if (!EnsureRenderTarget()) return false;
    const char* diagModelName = I::ModelInfo
        ? I::ModelInfo->GetModelName(info.pModel) : nullptr;
    const bool logDiagnosticInventory = G::Vars.adsScopeLog
        && (!diagModelName || m_diagInventoryLoggedModelKey != diagModelName);

    int materialCount = 0;
    if (I::ModelInfo->GetModelType(info.pModel) == mod_studio) {
        const studiohdr_t* drawStateStudio = state.m_pStudioHdr;
        const studiohdr_t* modelInfoStudio =
            I::ModelInfo->GetStudiomodel(info.pModel);
        const StudioHeaderProbe drawStateProbe =
            ProbeStudioHeader(drawStateStudio);
        const StudioHeaderProbe modelInfoProbe =
            ProbeStudioHeader(modelInfoStudio);

        if (logDiagnosticInventory) {
            const char* modelName = I::ModelInfo->GetModelName(info.pModel);
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB studio header sources: entity={} model={} drawState={} modelInfo={} same={}",
                         info.entity_index,
                         modelName ? modelName : "<unnamed>",
                         static_cast<const void*>(drawStateProbe.address),
                         static_cast<const void*>(modelInfoProbe.address),
                         drawStateProbe.address == modelInfoProbe.address);
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB draw-state header: readable={} id=0x{:08X} version={} length={} textures={} valid={} reason={}",
                         drawStateProbe.prefixReadable,
                         static_cast<std::uint32_t>(drawStateProbe.id),
                         drawStateProbe.version, drawStateProbe.length,
                         drawStateProbe.numTextures, drawStateProbe.valid,
                         drawStateProbe.reason);
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB model-info header: readable={} id=0x{:08X} version={} length={} textures={} valid={} reason={}",
                         modelInfoProbe.prefixReadable,
                         static_cast<std::uint32_t>(modelInfoProbe.id),
                         modelInfoProbe.version, modelInfoProbe.length,
                         modelInfoProbe.numTextures, modelInfoProbe.valid,
                         modelInfoProbe.reason);
        }

        if (!modelInfoProbe.valid) {
            if (logDiagnosticInventory) {
                const char* modelName = I::ModelInfo->GetModelName(info.pModel);
                ADS_SCOPE_LOG_WARN("[ADS Scope] FullFrameFB material enumeration rejected: entity={} model={} source=modelInfo reason={}",
                             info.entity_index,
                             modelName ? modelName : "<unnamed>",
                             modelInfoProbe.reason);
                m_diagInventoryLoggedModelKey = diagModelName ? diagModelName : "";
            }
            return false;
        }
        materialCount = modelInfoProbe.numTextures;
    } else {
        // Retail slot 17 deliberately returns a count only for brush models.
        materialCount = std::clamp(
            I::ModelInfo->GetModelMaterialCount(info.pModel),
            0, kMaxModelMaterials);
    }
    if (materialCount == 0) {
        if (logDiagnosticInventory) {
            const char* modelName = I::ModelInfo->GetModelName(info.pModel);
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB diagnostic material inventory: entity={} model={} skin={} body={} materialCount=0",
                         info.entity_index, modelName ? modelName : "<unnamed>",
                         info.skin, info.body);
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB diagnostic candidate summary: entity={} candidates=0",
                         info.entity_index);
            m_diagInventoryLoggedModelKey = diagModelName ? diagModelName : "";
        }
        return false;
    }

    std::vector<IMaterial*> materials(static_cast<size_t>(materialCount), nullptr);
    const auto getModelMaterialsStart = std::chrono::steady_clock::now();
    I::ModelInfo->GetModelMaterials(info.pModel, materialCount, materials.data());
    timing.getModelMaterialsMs = ElapsedMsSince(getModelMaterialsStart);

    if (logDiagnosticInventory) {
        const char* modelName = I::ModelInfo->GetModelName(info.pModel);
        ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB diagnostic material inventory: entity={} model={} skin={} body={} materialCount={}",
                     info.entity_index, modelName ? modelName : "<unnamed>",
                     info.skin, info.body, materialCount);
        for (int materialIndex = 0; materialIndex < materialCount; ++materialIndex) {
            IMaterial* material = materials[static_cast<size_t>(materialIndex)];
            bool foundBaseTexture = false;
            IMaterialVar* baseTextureVar = material && !material->IsErrorMaterial()
                ? material->FindVar("$basetexture", &foundBaseTexture, false)
                : nullptr;
            ITexture* baseTexture = foundBaseTexture && baseTextureVar
                ? baseTextureVar->GetTextureValue() : nullptr;
            const char* materialName = material ? material->GetName() : nullptr;
            const char* textureName = baseTexture ? baseTexture->GetName() : nullptr;
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB diagnostic material[{}]: material={} baseTexture={}",
                         materialIndex,
                         materialName ? materialName : "<null>",
                         textureName ? textureName : "<missing>");
        }
        m_diagInventoryLoggedModelKey = diagModelName ? diagModelName : "";
    }

    std::vector<IMaterial*> directCandidates;
    std::vector<IMaterial*> legacyCandidates;
    for (IMaterial* material : materials) {
        if (!material || material->IsErrorMaterial()) continue;
        bool foundBaseTexture = false;
        IMaterialVar* baseTextureVar = material->FindVar(
            "$basetexture", &foundBaseTexture, false);
        if (!foundBaseTexture || !baseTextureVar) continue;

        ITexture* baseTexture = baseTextureVar->GetTextureValue();
        const bool directCandidate = TextureNameEquals(baseTexture, TextureName);
        const bool legacyCandidate = G::Vars.adsScopeCompatibility
            && TextureNameEquals(baseTexture, kFullFrameTextureName);
        if (!directCandidate && !legacyCandidate) continue;

        if (directCandidate
            && std::find(directCandidates.begin(), directCandidates.end(), material)
                == directCandidates.end()) {
            directCandidates.push_back(material);
        }
        if (legacyCandidate
            && std::find(legacyCandidates.begin(), legacyCandidates.end(), material)
                == legacyCandidates.end()) {
            legacyCandidates.push_back(material);
        }
    }
    if (logDiagnosticInventory) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB diagnostic candidate summary: entity={} candidates={}",
                     info.entity_index, legacyCandidates.size());
    }

    std::vector<MeshUvUsage> legacyUsages;
    const char* legacyAnalysisFailure = nullptr;
    const auto uvLegacyStart = std::chrono::steady_clock::now();
    const bool legacyAnalysisReady = legacyCandidates.empty()
        || AnalyzeScopeMaterialMeshes(state, info, materials, legacyCandidates,
                                      legacyUsages, legacyAnalysisFailure);
    timing.uvLegacyMs = ElapsedMsSince(uvLegacyStart);
    if (!legacyAnalysisReady) {
        ADS_SCOPE_LOG_WARN("[ADS Scope] FullFrameFB compatibility disabled for this viewmodel draw: {}",
                     legacyAnalysisFailure ? legacyAnalysisFailure
                                           : "runtime UV analysis failed");
    }

    std::vector<MeshUvUsage> directUsages;
    const char* directAnalysisFailure = nullptr;
    const auto uvDirectStart = std::chrono::steady_clock::now();
    const bool directAnalysisReady = directCandidates.empty()
        || AnalyzeScopeMaterialMeshes(state, info, materials, directCandidates,
                                      directUsages, directAnalysisFailure);
    timing.uvDirectMs = ElapsedMsSince(uvDirectStart);
    if (!directAnalysisReady) {
        ADS_SCOPE_LOG_WARN("[ADS Scope] Direct-consumer UV normalization plan unavailable for this viewmodel draw: {}",
                     directAnalysisFailure ? directAnalysisFailure
                                           : "runtime UV analysis failed");
    }

    bool foundDirectConsumer = false;
    float directDerivedZoom = std::numeric_limits<float>::quiet_NaN();
    float compatibleDerivedZoom = std::numeric_limits<float>::quiet_NaN();
    bool directZoomConflict = false;
    bool compatibleZoomConflict = false;
    bool sawUsableMaterial = false;
    for (IMaterial* material : materials) {
        if (!material || material->IsErrorMaterial()) continue;
        sawUsableMaterial = true;

        bool foundBaseTexture = false;
        IMaterialVar* baseTextureVar = material->FindVar("$basetexture", &foundBaseTexture, false);
        if (!foundBaseTexture || !baseTextureVar) continue;

        ITexture* baseTexture = baseTextureVar->GetTextureValue();
        const bool directConsumer = TextureNameEquals(baseTexture, TextureName);
        const bool compatibleConsumer = G::Vars.adsScopeCompatibility
            && TextureNameEquals(baseTexture, kFullFrameTextureName);
        if (!directConsumer && !compatibleConsumer) continue;

        const bool duplicate = std::any_of(
            m_materialBindings.begin(), m_materialBindings.end(),
            [material](const MaterialBinding& item) { return item.material == material; });
        if (duplicate) continue;

        if (directConsumer) {
            foundDirectConsumer = true;
            const char* materialName = material->GetName();
            ADS_SCOPE_LOG_INFO("[ADS Scope] Direct consumer detected from viewmodel draw: entity={} skin={} body={} material={} texture={}",
                         info.entity_index, info.skin, info.body,
                         materialName ? materialName : "<unnamed>", TextureName);
        }

        const MeshUvUsage* scopeUsage = compatibleConsumer
            ? (legacyAnalysisReady ? FindMeshUsage(legacyUsages, material) : nullptr)
            : (directAnalysisReady ? FindMeshUsage(directUsages, material) : nullptr);
        const MeshUvUsage* legacyUsage = compatibleConsumer
            ? scopeUsage : nullptr;
        if (compatibleConsumer
            && (!legacyUsage || legacyUsage->meshCount != 1
                || !legacyUsage->boundsValid)) {
            const char* materialName = material->GetName();
            ADS_SCOPE_LOG_WARN("[ADS Scope] FullFrameFB compatibility skipped: material={} visibleMeshes={} reason={}",
                         materialName ? materialName : "<unnamed>",
                         legacyUsage ? legacyUsage->meshCount : 0,
                         !legacyAnalysisReady ? "runtime UV analysis unavailable"
                         : (legacyUsage && legacyUsage->meshCount > 1)
                             ? "material is shared by multiple visible meshes"
                             : "single-mesh UV bounds are unavailable");
            continue;
        }

        bool foundTransform = false;
        IMaterialVar* transformVar = material->FindVar(
            "$basetexturetransform", &foundTransform, false);
        if (!foundTransform || !transformVar) {
            const char* materialName = material->GetName();
            ADS_SCOPE_LOG_WARN("[ADS Scope] material override skipped: material={} has no writable $basetexturetransform",
                         materialName ? materialName : "<unnamed>");
            continue;
        }

        MaterialBinding binding;
        binding.material = material;
        binding.replaceBaseTexture = compatibleConsumer;
        binding.originalTexture = compatibleConsumer ? baseTexture : nullptr;
        binding.originalTransformUndefined = !transformVar->IsDefined();
        const VMatrix* originalTransform = transformVar->GetMatrixValue();
        if (originalTransform) {
            std::memcpy(binding.originalTransform, *originalTransform,
                        sizeof(binding.originalTransform));
        } else {
            std::memcpy(binding.originalTransform, IdentityTextureTransform(),
                        sizeof(binding.originalTransform));
        }

        const float transformScaleX = TextureTransformScaleX(
            binding.originalTransform,
            binding.originalTransformUndefined || !originalTransform);
        float derivedZoom = 1.0f / transformScaleX;
        if (compatibleConsumer) {
            const float uvHeight = legacyUsage->maxV - legacyUsage->minV;
            derivedZoom = RoundZoomToHundredth(derivedZoom / uvHeight);
        }
        derivedZoom = std::clamp(derivedZoom,
                                 G::Vars.adsScopeZoomMin,
                                 G::Vars.adsScopeZoomMax);

        float& preferredZoom = compatibleConsumer
            ? compatibleDerivedZoom : directDerivedZoom;
        bool& zoomConflict = compatibleConsumer
            ? compatibleZoomConflict : directZoomConflict;
        if (!std::isfinite(preferredZoom)) {
            preferredZoom = derivedZoom;
        } else if (std::abs(preferredZoom - derivedZoom) > 0.005f) {
            zoomConflict = true;
        }

        // Both draw paths still ignore the VMT transform itself. Its scale X
        // has already been converted into optical zoom above, so applying it
        // again here would crop the RT a second time.
        if (compatibleConsumer) {
            BuildVerticalUniformUvTransform(*legacyUsage, binding.scopeTransform);
        } else {
            std::memcpy(binding.scopeTransform, IdentityTextureTransform(),
                        sizeof(binding.scopeTransform));
        }

        const char* materialName = material->GetName();
        LogUvEvidence(compatibleConsumer ? "compatibility" : "direct",
                      scopeUsage, binding.scopeTransform,
                      m_renderTarget->GetActualWidth(),
                      m_renderTarget->GetActualHeight(), materialName);

        material->AddRef();
        if (binding.originalTexture) binding.originalTexture->AddRef();
        m_materialBindings.push_back(binding);

        if (compatibleConsumer) {
            ADS_SCOPE_LOG_INFO("[ADS Scope] FullFrameFB compatibility ready: material={} uv=({:.6f},{:.6f})-({:.6f},{:.6f}) transformScaleX={:.6f} derivedZoom={:.2f}x transform=vertical-uniform",
                         materialName ? materialName : "<unnamed>",
                         legacyUsage->minU, legacyUsage->minV,
                         legacyUsage->maxU, legacyUsage->maxV,
                         transformScaleX, derivedZoom);
        }
    }

    // One RT has one camera FOV. Prefer a compatible FullFrameFB lens when a
    // model contains both consumer kinds because matching the original lens is
    // the compatibility contract; otherwise use the first direct consumer.
    const bool useCompatibleZoom = std::isfinite(compatibleDerivedZoom);
    const float materialDerivedZoom = useCompatibleZoom
        ? compatibleDerivedZoom : directDerivedZoom;
    bool restoredModelZoom = false;
    float entryZoom = materialDerivedZoom;
    if (std::isfinite(materialDerivedZoom)) {
        m_activeZoomModelKey = NormalizeModelZoomKey(
            I::ModelInfo->GetModelName(info.pModel));
        if (G::Vars.adsScopeSaveZoom && !m_activeZoomModelKey.empty()) {
            const auto saved = m_savedZoomByModel.find(m_activeZoomModelKey);
            if (saved != m_savedZoomByModel.end()) {
                entryZoom = saved->second;
                restoredModelZoom = true;
            }
        }
    }

    if (std::isfinite(entryZoom) && m_scopeSessionActive
        && !m_zoomAdjustedThisSession) {
        m_zoom = entryZoom;
        m_zoomStart = entryZoom;
        m_zoomTarget = entryZoom;
        m_zoomTransitionActive = false;

        if (G::Vars.adsScopeLog) {
            ADS_SCOPE_LOG_INFO("[ADS Scope] model zoom ready: model={} zoom={:.2f}x source={}",
                         m_activeZoomModelKey.empty()
                             ? "<unnamed>" : m_activeZoomModelKey,
                         entryZoom,
                         restoredModelZoom ? "saved-model"
                         : useCompatibleZoom ? "FullFrameFB-uv-height-scale-x"
                                            : "direct-scale-x");
        }
    } else if (std::isfinite(entryZoom) && G::Vars.adsScopeSaveZoom
               && m_zoomAdjustedThisSession) {
        // A zoom command may arrive before the first draw resolves the model.
        // Associate that already-selected target with the newly confirmed MDL
        // instead of restoring a stale value or attributing it to the previous
        // ModPoly variant.
        SaveCurrentModelZoom();
    }
    const bool selectedZoomConflict = useCompatibleZoom
        ? compatibleZoomConflict : directZoomConflict;
    if (G::Vars.adsScopeLog && selectedZoomConflict) {
        ADS_SCOPE_LOG_WARN("[ADS Scope] multiple consumer materials request different initial zooms; selected first {} consumer",
                     useCompatibleZoom ? "FullFrameFB-compatible" : "direct");
    }

    if (G::Vars.adsScopeLog) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] draw consumer scan: entity={} skin={} body={} direct={} compatible={} complete={}",
                     info.entity_index, info.skin, info.body, foundDirectConsumer,
                     std::count_if(m_materialBindings.begin(), m_materialBindings.end(),
                         [](const MaterialBinding& item) { return item.replaceBaseTexture; }),
                     sawUsableMaterial);
    }

    return sawUsableMaterial;
}

void AdsScopeRenderTarget::UpdateMaterialBinding(bool adsActive)
{
    UpdateZoomTransition();

    const bool scopeActive = adsActive
        && m_initialized
        && G::Vars.enableAdsSupport
        && G::Vars.adsScopeRenderTarget
        && m_renderTarget;

    if (scopeActive && !m_scopeSessionActive) {
        // Material discovery belongs to the (model, skin, body) draw identity,
        // not to the ADS session. Bindings and the scan conclusion cached by a
        // previous session are reused as long as the identity matches;
        // ObserveViewModelDraw rescans on identity change. This keeps
        // GetModelMaterials (measured ~282 ms on an 87-material model)
        // off the repeated enter path.
        m_scopeSessionActive = true;
        BeginScopeSession();
    } else if (!scopeActive && m_scopeSessionActive) {
        // Release ADS-session ownership at the boundary but keep the cached
        // bindings/identity for the next session (exit is measured at
        // ~0.001 ms and must never pay the rescan cost back).
        m_activeZoomModelKey.clear();
        m_scopeSessionActive = false;
    }
}

void AdsScopeRenderTarget::BeginScopeSession()
{
    m_activeZoomModelKey.clear();
    const float entryZoom = kDefaultScopeZoom;
    m_zoom = std::clamp(entryZoom,
                        G::Vars.adsScopeZoomMin,
                        G::Vars.adsScopeZoomMax);
    m_zoomStart = m_zoom;
    m_zoomTarget = m_zoom;
    m_lastZoomCommandFrame = -1;
    m_zoomAdjustedThisSession = false;
    m_zoomTransitionActive = false;
    m_scopePassLogged = false;

    if (G::Vars.adsScopeLog) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] session start zoom={:.3f}x source={}",
                     m_zoom, "pending-model-fallback");
    }
}

void AdsScopeRenderTarget::UpdateZoomTransition()
{
    if (!m_zoomTransitionActive) return;
    if (!I::GlobalVars) {
        m_zoom = m_zoomTarget;
        m_zoomTransitionActive = false;
        return;
    }

    const float elapsed = I::GlobalVars->curtime - m_zoomTransitionStartTime;
    const float progress = std::clamp(elapsed / kZoomTransitionDuration, 0.0f, 1.0f);
    m_zoom = m_zoomStart + (m_zoomTarget - m_zoomStart) * progress;
    if (progress >= 1.0f) {
        m_zoom = m_zoomTarget;
        m_zoomTransitionActive = false;
    }
}

bool AdsScopeRenderTarget::CanAdjustZoom(bool adsActive) const
{
    return adsActive
        && m_initialized
        && G::Vars.enableAdsSupport
        && G::Vars.adsScopeRenderTarget
        && m_renderTarget;
}

bool AdsScopeRenderTarget::HasActiveConsumer() const
{
    if (!m_consumerScanComplete) return false;
    return std::any_of(m_materialBindings.begin(), m_materialBindings.end(),
        [](const MaterialBinding& binding) {
            if (!binding.material) return false;
            return !binding.replaceBaseTexture || G::Vars.adsScopeCompatibility;
        });
}

bool AdsScopeRenderTarget::CanAdjustWheelZoom(bool adsActive) const
{
    return CanAdjustZoom(adsActive) && HasActiveConsumer();
}

bool AdsScopeRenderTarget::AdjustZoom(int direction, bool adsActive)
{
    if (direction == 0 || !CanAdjustZoom(adsActive)) return false;

    UpdateZoomTransition();
    m_zoomAdjustedThisSession = true;
    const float oldTarget = m_zoomTarget;
    const float delta = direction > 0
        ? G::Vars.adsScopeZoomStep
        : -G::Vars.adsScopeZoomStep;
    const float nextTarget = std::clamp(oldTarget + delta,
                                        G::Vars.adsScopeZoomMin,
                                        G::Vars.adsScopeZoomMax);
    if (nextTarget == oldTarget) {
        // Consume the command at the configured boundary without restarting an
        // in-flight transition and making the final approach feel slower.
        return true;
    }

    const int commandFrame = I::GlobalVars ? I::GlobalVars->framecount : -1;
    const bool sameFrameBurst = m_zoomTransitionActive
        && commandFrame >= 0
        && commandFrame == m_lastZoomCommandFrame;

    // Several wheel messages can be delivered during one engine frame. Treat
    // them as one retarget operation: accumulate the destination without
    // repeatedly restarting the same 0.3 s segment at an identical timestamp.
    if (!sameFrameBurst) {
        m_zoomStart = m_zoom;
        m_zoomTransitionStartTime = I::GlobalVars ? I::GlobalVars->curtime : 0.0f;
    }
    m_zoomTarget = nextTarget;
    m_lastZoomCommandFrame = commandFrame;
    m_zoomTransitionActive = I::GlobalVars
        && std::abs(m_zoomStart - m_zoomTarget) > 0.0001f;
    if (!m_zoomTransitionActive) m_zoom = m_zoomTarget;

    if (G::Vars.adsScopeSaveZoom) {
        SaveCurrentModelZoom();
        m_savedZoomDirty = true;
    }

    if (G::Vars.adsScopeLog && oldTarget != m_zoomTarget) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] command target {:.2f}x -> {:.2f}x (linear {}s)",
                     oldTarget, m_zoomTarget, kZoomTransitionDuration);
    }
    return true;
}

void AdsScopeRenderTarget::SetSaveZoom(bool enabled)
{
    UpdateZoomTransition();
    G::Vars.adsScopeSaveZoom = enabled;
    if (enabled) SaveCurrentModelZoom();
    m_savedZoomDirty = false;
}

void AdsScopeRenderTarget::SaveCurrentModelZoom()
{
    if (!m_scopeSessionActive || m_activeZoomModelKey.empty()) return;
    m_savedZoomByModel[m_activeZoomModelKey] = QuantizeSavedZoom(
        m_zoomTarget, G::Vars.adsScopeZoomMin, G::Vars.adsScopeZoomMax);
}

bool AdsScopeRenderTarget::ConsumeSavedZoomDirty()
{
    UpdateZoomTransition();
    if (!G::Vars.adsScopeSaveZoom || !m_savedZoomDirty || m_zoomTransitionActive) {
        return false;
    }
    m_savedZoomDirty = false;
    return true;
}

bool AdsScopeRenderTarget::BeginScopeViewModelDraw(
    const ModelRenderInfo_t& info, DrawOverrideHandle& handle)
{
    handle.Reset();
    if (!m_scopeSessionActive || m_drawOverrideActive
        || info.entity_index <= 0 || info.entity_index != m_viewModelEntityIndex
        || info.pModel != m_drawnModel
        || info.skin != m_drawnSkin || info.body != m_drawnBody
        || !G::Vars.enableAdsSupport || !G::Vars.adsScopeRenderTarget
        || !m_renderTarget || !I::MaterialSystem) {
        return false;
    }

    auto* packet = new (std::nothrow) ScopeMaterialOverridePacket(m_renderTarget);
    if (!packet) return false;

    for (const MaterialBinding& binding : m_materialBindings) {
        if (!binding.material) continue;
        if (binding.replaceBaseTexture && !G::Vars.adsScopeCompatibility) continue;

        packet->AddBinding(binding.material, binding.originalTexture,
                           binding.originalTransform, binding.scopeTransform,
                           binding.replaceBaseTexture,
                           binding.originalTransformUndefined);
    }

    if (packet->Empty()) {
        packet->Release();
        return false;
    }

    IMatRenderContext* renderContext = I::MaterialSystem->GetRenderContext();
    if (!renderContext) {
        packet->Release();
        if (!m_invalidCallQueueLogged) {
            ADS_SCOPE_LOG_WARN("[ADS Scope] material override disabled: GetRenderContext returned null");
            m_invalidCallQueueLogged = true;
        }
        return false;
    }

    ICallQueue* callQueue = renderContext->GetCallQueue();
    if (!callQueue) {
        renderContext->Release();
        packet->Execute(ScopeMaterialOverridePacket::Operation::Apply);
        handle.mode = DrawOverrideHandle::Mode::Synchronous;
        handle.packet = packet;
        m_drawOverrideActive = true;
        return true;
    }

    void* callQueueVtable = *reinterpret_cast<void**>(callQueue);
    if (callQueueVtable != m_verifiedCallQueueVtable) {
        void* verifiedVtable = nullptr;
        if (IsRetailCallQueueUsable(callQueue, verifiedVtable)) {
            m_verifiedCallQueueVtable = verifiedVtable;
        } else {
            renderContext->Release();
            packet->Release();
            if (!m_invalidCallQueueLogged) {
                ADS_SCOPE_LOG_WARN("[ADS Scope] queued material override disabled: call queue is not owned by retail materialsystem.dll");
                m_invalidCallQueueLogged = true;
            }
            return false;
        }
    }

    if (!m_verifiedCallQueueVtable) {
        renderContext->Release();
        packet->Release();
        return false;
    }

    auto* applyFunctor = new (std::nothrow) ScopeMaterialOverrideFunctor(
        packet, ScopeMaterialOverridePacket::Operation::Apply);
    auto* restoreFunctor = new (std::nothrow) ScopeMaterialOverrideFunctor(
        packet, ScopeMaterialOverridePacket::Operation::Restore);
    if (!applyFunctor || !restoreFunctor) {
        if (applyFunctor) applyFunctor->Release();
        if (restoreFunctor) restoreFunctor->Release();
        renderContext->Release();
        packet->Release();
        return false;
    }

    handle.mode = DrawOverrideHandle::Mode::Queued;
    handle.restoreFunctor = restoreFunctor;
    handle.renderContext = renderContext;
    handle.callQueue = callQueue;
    m_drawOverrideActive = true;

    callQueue->QueueFunctor(applyFunctor);
    applyFunctor->Release();
    packet->Release();
    return true;
}

void AdsScopeRenderTarget::EndScopeViewModelDraw(DrawOverrideHandle& handle)
{
    switch (handle.mode) {
        case DrawOverrideHandle::Mode::Synchronous:
            if (handle.packet) {
                handle.packet->Execute(
                    ScopeMaterialOverridePacket::Operation::Restore);
                handle.packet->Release();
            }
            break;

        case DrawOverrideHandle::Mode::Queued:
            if (handle.callQueue && handle.restoreFunctor) {
                handle.callQueue->QueueFunctor(handle.restoreFunctor);
            }
            if (handle.restoreFunctor) handle.restoreFunctor->Release();
            if (handle.renderContext) handle.renderContext->Release();
            break;

        case DrawOverrideHandle::Mode::None:
            return;
    }

    handle.Reset();
    m_drawOverrideActive = false;
}

float AdsScopeRenderTarget::CalculateScopeFov(float mainFov) const
{
    constexpr float pi = 3.14159265358979323846f;
    const float safeMainFov = std::clamp(
        std::isfinite(mainFov) ? mainFov : 90.0f,
        1.0f, kMaxScopeFovInput);
    const float radians = safeMainFov * (pi / 180.0f);
    const float scopeRadians = 2.0f * std::atan(std::tan(radians * 0.5f) / m_zoom);
    return scopeRadians * (180.0f / pi);
}

bool AdsScopeRenderTarget::BeginScopePass(const CViewSetup& mainView, bool adsActive,
                                           CViewSetup& scopeView, ITexture*& renderTarget)
{
    renderTarget = nullptr;

    // Consumer discovery still occurs on the first real ViewModel draw, after
    // the scene hook has already had one opportunity to populate the RT. Once
    // that scan completes, a negative result suppresses all later scene passes
    // for the same model/skin/body identity.
    if (!adsActive || !G::Vars.enableAdsSupport || !m_initialized
        || !G::Vars.adsScopeRenderTarget || m_scopePassActive) {
        UpdateMaterialBinding(adsActive);
        return false;
    }
    if (!EnsureRenderTarget()) {
        UpdateMaterialBinding(adsActive);
        return false;
    }
    UpdateMaterialBinding(adsActive);
    if (m_consumerScanComplete) {
        if (!HasActiveConsumer()) return false;
    } else if (m_consumerProbePassRendered) {
        return false;
    }

    const int currentFrame = I::GlobalVars ? I::GlobalVars->framecount : -1;
    if (currentFrame >= 0 && m_lastRenderedFrame >= 0
        && currentFrame - m_lastRenderedFrame < G::Vars.adsScopeRenderEveryNFrames) {
        return false;
    }

    scopeView = mainView;
    scopeView.x = 0;
    scopeView.m_nUnscaledX = 0;
    scopeView.y = 0;
    scopeView.m_nUnscaledY = 0;
    scopeView.width = std::max(1, m_renderTarget->GetActualWidth());
    scopeView.m_nUnscaledWidth = scopeView.width;
    scopeView.height = std::max(1, m_renderTarget->GetActualHeight());
    scopeView.m_nUnscaledHeight = scopeView.height;
    scopeView.fov = CalculateScopeFov(mainView.fov);
    const float fallbackMainAspect = static_cast<float>(std::max(1, mainView.width))
                                   / static_cast<float>(std::max(1, mainView.height));
    scopeView.m_flAspectRatio = std::isfinite(mainView.m_flAspectRatio)
        && mainView.m_flAspectRatio > 0.0001f
        ? mainView.m_flAspectRatio : fallbackMainAspect;
    scopeView.m_bRenderToSubrectOfLargerScreen = false;
    scopeView.m_bOffCenter = false;

    renderTarget = m_renderTarget;
    m_scopePassActive = true;
    if (!m_consumerScanComplete) m_consumerProbePassRendered = true;
    m_lastRenderedFrame = currentFrame;
    if (!m_scopePassLogged) {
        ADS_SCOPE_LOG_INFO("[ADS Scope] First scope pass: target={} scene={}x{} fov={:.3f} mode=monitor-scene-direct",
                     TextureName, scopeView.width, scopeView.height,
                     scopeView.fov);
        m_scopePassLogged = true;
    }
    return true;
}

void AdsScopeRenderTarget::EndScopePass()
{
    m_scopePassActive = false;
}

} // namespace F

#undef ADS_SCOPE_LOG_INFO
#undef ADS_SCOPE_LOG_WARN
#undef ADS_SCOPE_LOG_ERROR
