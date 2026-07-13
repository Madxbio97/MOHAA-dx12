#include "tr_dx12_private.h"

#include "../skeletor/skeletor.h"

#include <algorithm>
#include <float.h>
#include <math.h>
#include <vector>

static const int DX12_STATIC_MODEL_LOD_LEVELS = 4;
static const int DX12_MAX_TIKI_SURFACE_PASSES = 3;

struct dx12_static_model_instance_t {
    char model[DX12_MAX_ASSET_PATH] = "";
    vec3_t origin = {};
    vec3_t angles = {};
    vec3_t axis[3] = {};
    float scale = 1.0f;
    int firstColor = 0;
    int numColors = 0;
    dtiki_t *tiki = NULL;
};

struct dx12_static_model_surface_t {
    qhandle_t hShader = 0;
    char modelName[DX12_MAX_ASSET_PATH] = "";
    char surfaceName[MAX_QPATH] = "";
    int firstIndex = 0;
    int numIndexes = 0;
    int lodFirstIndex[DX12_STATIC_MODEL_LOD_LEVELS] = {};
    int lodNumIndexes[DX12_STATIC_MODEL_LOD_LEVELS] = {};
    int sourceStaticModel = -1;
    qboolean translucent = qfalse;
    vec3_t mins = {};
    vec3_t maxs = {};
    vec3_t center = {};
    float radius = 0.0f;
};

struct dx12_static_model_batch_t {
    qhandle_t hShader = 0;
    char modelName[DX12_MAX_ASSET_PATH] = "";
    char surfaceName[MAX_QPATH] = "";
    int firstSurface = -1;
    int firstIndex = 0;
    int numIndexes = 0;
    int lodFirstIndex[DX12_STATIC_MODEL_LOD_LEVELS] = {};
    int lodNumIndexes[DX12_STATIC_MODEL_LOD_LEVELS] = {};
    qboolean translucent = qfalse;
    vec3_t mins = {};
    vec3_t maxs = {};
    vec3_t center = {};
    float radius = 0.0f;
    std::vector<int> staticModels;
};

struct dx12_static_model_batch_group_t {
    qhandle_t hShader = 0;
    char modelName[DX12_MAX_ASSET_PATH] = "";
    char surfaceName[MAX_QPATH] = "";
    int firstSurface = -1;
    qboolean translucent = qfalse;
    int cell[3] = {};
    int numIndexes = 0;
    int lodNumIndexes[DX12_STATIC_MODEL_LOD_LEVELS] = {};
    vec3_t mins = {};
    vec3_t maxs = {};
    std::vector<int> surfaces;
    std::vector<int> staticModels;
};

struct dx12_dynamic_bone_cache_entry_t {
    const refEntity_t *ent = NULL;
    const dtiki_t *tiki = NULL;
    skelBoneCache_t bones[TIKI_MAX_BONES] = {};
    D3D12_GPU_VIRTUAL_ADDRESS skinPaletteGpuAddress = 0;
};

static std::vector<dx12_static_model_instance_t> dx12_staticInstances;
static std::vector<dx12_static_model_surface_t> dx12_staticSurfaces;
static std::vector<dx12_static_model_batch_t> dx12_staticBatches;
static std::vector<byte> dx12_staticColors;
static std::vector<UINT> dx12_dynamicIndexScratch;
static std::vector<int> dx12_dynamicCollapseScratch;
static std::vector<byte> dx12_dynamicFrameScratch;
static std::vector<dx12_vertex_t> dx12_dynamicSurfaceVertexScratch;
static std::vector<dx12_dynamic_bone_cache_entry_t> dx12_dynamicBoneCache;
static UINT64 dx12_dynamicBoneCacheFrame = (UINT64)-1;
static ComPtr<ID3D12Resource> dx12_staticVertexBuffer;
static ComPtr<ID3D12Resource> dx12_staticIndexBuffer;
static D3D12_VERTEX_BUFFER_VIEW dx12_staticVbv = {};
static D3D12_INDEX_BUFFER_VIEW dx12_staticIbv = {};
static qboolean dx12_staticGpuReady = qfalse;
static cvar_t *r_dx12StaticBatchCellSize = NULL;
static cvar_t *r_dx12StaticBatchMaxIndexes = NULL;
static cvar_t *r_dx12StaticModelLod = NULL;
static cvar_t *r_dx12StaticLodStart = NULL;
static cvar_t *r_dx12StaticLodStep = NULL;
static cvar_t *r_dx12DynamicModelLod = NULL;
static cvar_t *r_dx12CharacterModelLod = NULL;
static cvar_t *r_dx12CharacterLodMode = NULL;
static cvar_t *r_dx12CharacterLodStart = NULL;
static cvar_t *r_dx12CharacterLodMinVerts = NULL;
static cvar_t *r_dx12DynamicModelCull = NULL;
static cvar_t *r_dx12GpuSkinning = NULL;
static cvar_t *r_uselod = NULL;
static cvar_t *r_staticlod = NULL;
static cvar_t *r_lodscale = NULL;
static cvar_t *r_lodcap = NULL;
static cvar_t *r_lodviewmodelcap = NULL;
static cvar_t *r_dx12EntityLighting = NULL;
static cvar_t *r_dx12EntityLightScale = NULL;
static cvar_t *r_dx12ViewmodelLightSmooth = NULL;
static cvar_t *r_dx12ModelLightcasters = NULL;
static cvar_t *r_dx12ModelLightcasterMax = NULL;
static cvar_t *r_dx12ModelLightcasterDistance = NULL;
static qboolean dx12_viewModelLightValid = qfalse;
static vec3_t dx12_viewModelLight = { 255.0f, 255.0f, 255.0f };
static int dx12_viewModelLightTime = -1;

struct dx12_dynamic_model_context_t {
    const refdef_t *fd = NULL;
    qboolean translucentPass = qfalse;
    qboolean viewModelPass = qfalse;
};

struct dx12_model_lightcaster_context_t {
    const refdef_t *fd = NULL;
    int added = 0;
    int maxLights = 0;
    float maxDistance = 0.0f;
};

struct dx12_tiki_lightcaster_cache_t {
    const dtiki_t *tiki = NULL;
    qhandle_t hShader = 0;
    int surfaceIndex = -1;
    vec3_t color = {};
    float radius = 0.0f;
    float intensity = 0.0f;
    float projection = 0.0f;
    float bloom = 0.0f;
    qboolean hasLight = qfalse;
};

struct dx12_gpu_skin_surface_upload_t {
    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    D3D12_INDEX_BUFFER_VIEW ibv = {};
    D3D12_GPU_VIRTUAL_ADDRESS paletteGpuAddress = 0;
    int numIndexes = 0;
    int inputIndexes = 0;
};

struct dx12_dynamic_shadow_surface_cache_entry_t {
    const refEntity_t *ent = NULL;
    const skelSurfaceGame_t *surface = NULL;
    int meshIndex = 0;
    int renderCount = 0;
    D3D12_GPU_VIRTUAL_ADDRESS paletteGpuAddress = 0;
    dx12_gpu_skin_surface_upload_t upload = {};
};

static std::vector<dx12_tiki_lightcaster_cache_t> dx12_tikiLightcasterCache;
static std::vector<dx12_dynamic_shadow_surface_cache_entry_t> dx12_dynamicShadowSurfaceCache;

static void DX12_EnsureDynamicBoneCacheFrame()
{
    if (dx12_dynamicBoneCacheFrame == dx12_stats.frameNumber) {
        return;
    }

    dx12_dynamicBoneCache.clear();
    if (dx12_dynamicBoneCache.capacity() < 128u) {
        dx12_dynamicBoneCache.reserve(128u);
    }
    dx12_dynamicShadowSurfaceCache.clear();
    if (dx12_dynamicShadowSurfaceCache.capacity() < 128u) {
        dx12_dynamicShadowSurfaceCache.reserve(128u);
    }
    dx12_dynamicBoneCacheFrame = dx12_stats.frameNumber;
}

static dx12_gpu_skin_surface_upload_t *DX12_FindDynamicShadowSurfaceUpload(
    const refEntity_t *ent,
    const skelSurfaceGame_t *surface,
    int meshIndex,
    int renderCount,
    D3D12_GPU_VIRTUAL_ADDRESS paletteGpuAddress)
{
    if (!ent || !surface || !paletteGpuAddress || renderCount <= 0) {
        return NULL;
    }

    for (size_t i = 0; i < dx12_dynamicShadowSurfaceCache.size(); i++) {
        dx12_dynamic_shadow_surface_cache_entry_t &entry = dx12_dynamicShadowSurfaceCache[i];
        if (entry.ent == ent && entry.surface == surface && entry.meshIndex == meshIndex &&
            entry.renderCount == renderCount && entry.paletteGpuAddress == paletteGpuAddress) {
            return &entry.upload;
        }
    }
    return NULL;
}

static void DX12_StoreDynamicShadowSurfaceUpload(
    const refEntity_t *ent,
    const skelSurfaceGame_t *surface,
    int meshIndex,
    int renderCount,
    D3D12_GPU_VIRTUAL_ADDRESS paletteGpuAddress,
    const dx12_gpu_skin_surface_upload_t *upload)
{
    if (!ent || !surface || !paletteGpuAddress || !upload || upload->numIndexes <= 0 || renderCount <= 0) {
        return;
    }
    if (dx12_dynamicShadowSurfaceCache.size() >= 512u) {
        return;
    }

    dx12_dynamicShadowSurfaceCache.emplace_back();
    dx12_dynamic_shadow_surface_cache_entry_t &entry = dx12_dynamicShadowSurfaceCache.back();
    entry.ent = ent;
    entry.surface = surface;
    entry.meshIndex = meshIndex;
    entry.renderCount = renderCount;
    entry.paletteGpuAddress = paletteGpuAddress;
    entry.upload = *upload;
}

void DX12_RegisterTikiShaders(dtiki_t *tiki)
{
    if (!tiki || !tiki->surfaces) {
        return;
    }

    for (int i = 0; i < tiki->num_surfaces; i++) {
        dtikisurface_t *surface = &tiki->surfaces[i];
        for (int j = 0; j < surface->numskins && j < MAX_TIKI_SHADER; j++) {
            surface->hShader[j] = surface->shader[j][0] ? DX12_RegisterShader(surface->shader[j]) : 0;
        }
    }
}

static qboolean DX12_StaticValidateLump(const lump_t *lump, long fileLength, int elementSize, const char *name)
{
    if (!lump || fileLength <= 0 || elementSize <= 0) {
        return qfalse;
    }
    if (lump->fileofs < 0 || lump->filelen < 0 || lump->fileofs > fileLength || lump->filelen > fileLength - lump->fileofs) {
        ri.Printf(PRINT_WARNING, "DX12: bad static model lump bounds for %s\n", name ? name : "<unknown>");
        return qfalse;
    }
    if (lump->filelen % elementSize != 0) {
        ri.Printf(PRINT_WARNING, "DX12: bad static model lump size for %s\n", name ? name : "<unknown>");
        return qfalse;
    }
    return qtrue;
}

static void DX12_StaticTransformPoint(const dx12_static_model_instance_t *instance, const vec3_t local, vec3_t out)
{
    const float scale = (instance->tiki ? instance->tiki->load_scale : 1.0f) * instance->scale;
    out[0] = instance->origin[0] + (instance->axis[0][0] * local[0] + instance->axis[1][0] * local[1] + instance->axis[2][0] * local[2]) * scale;
    out[1] = instance->origin[1] + (instance->axis[0][1] * local[0] + instance->axis[1][1] * local[1] + instance->axis[2][1] * local[2]) * scale;
    out[2] = instance->origin[2] + (instance->axis[0][2] * local[0] + instance->axis[1][2] * local[1] + instance->axis[2][2] * local[2]) * scale;
}

static qboolean DX12_StaticTransformNormal(const dx12_static_model_instance_t *instance, const vec3_t local, vec3_t out)
{
    if (!instance || !out) {
        return qfalse;
    }

    out[0] = instance->axis[0][0] * local[0] + instance->axis[1][0] * local[1] + instance->axis[2][0] * local[2];
    out[1] = instance->axis[0][1] * local[0] + instance->axis[1][1] * local[1] + instance->axis[2][1] * local[2];
    out[2] = instance->axis[0][2] * local[0] + instance->axis[1][2] * local[1] + instance->axis[2][2] * local[2];
    return VectorNormalize(out) > 0.0001f ? qtrue : qfalse;
}

static const byte *DX12_StaticColorForVertex(const dx12_static_model_instance_t *instance, int modelVertexOffset)
{
    static const byte white[4] = { 255, 255, 255, 255 };
    if (!instance || modelVertexOffset < 0 || dx12_staticColors.empty()) {
        return white;
    }

    const int colorIndex = instance->firstColor + modelVertexOffset;
    if (colorIndex < 0 || (size_t)(colorIndex * 4 + 3) >= dx12_staticColors.size()) {
        return white;
    }

    return &dx12_staticColors[(size_t)colorIndex * 4u];
}

static float DX12_StaticBatchCellSize()
{
    if (!r_dx12StaticBatchCellSize) {
        r_dx12StaticBatchCellSize = ri.Cvar_Get("r_dx12StaticBatchCellSize", "1024", CVAR_ARCHIVE);
    }
    if (!r_dx12StaticBatchCellSize || r_dx12StaticBatchCellSize->value <= 0.0f) {
        return 0.0f;
    }
    if (r_dx12StaticBatchCellSize->value < 256.0f) {
        return 256.0f;
    }
    if (r_dx12StaticBatchCellSize->value > 8192.0f) {
        return 8192.0f;
    }
    return r_dx12StaticBatchCellSize->value;
}

static int DX12_StaticBatchMaxIndexes()
{
    if (!r_dx12StaticBatchMaxIndexes) {
        r_dx12StaticBatchMaxIndexes = ri.Cvar_Get("r_dx12StaticBatchMaxIndexes", "24576", CVAR_ARCHIVE);
    }
    if (!r_dx12StaticBatchMaxIndexes || r_dx12StaticBatchMaxIndexes->integer <= 0) {
        return 0;
    }
    if (r_dx12StaticBatchMaxIndexes->integer < 768) {
        return 768;
    }
    if (r_dx12StaticBatchMaxIndexes->integer > 262144) {
        return 262144;
    }
    return r_dx12StaticBatchMaxIndexes->integer;
}

static void DX12_EnsureModelLodCvars()
{
    if (!r_uselod) {
        r_uselod = ri.Cvar_Get("r_uselod", "1", CVAR_TEMP);
    }
    if (!r_staticlod) {
        r_staticlod = ri.Cvar_Get("r_staticlod", "1", CVAR_CHEAT);
    }
    if (!r_lodscale) {
        r_lodscale = ri.Cvar_Get("r_lodscale", "1.1", CVAR_ARCHIVE);
    }
    if (!r_lodcap) {
        r_lodcap = ri.Cvar_Get("r_lodcap", "1.0", CVAR_ARCHIVE);
    }
    if (!r_lodviewmodelcap) {
        r_lodviewmodelcap = ri.Cvar_Get("r_lodviewmodelcap", "0.25", CVAR_ARCHIVE);
    }
    if (!r_dx12EntityLighting) {
        r_dx12EntityLighting = ri.Cvar_Get("r_dx12EntityLighting", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12EntityLightScale) {
        r_dx12EntityLightScale = ri.Cvar_Get("r_dx12EntityLightScale", "1.00", CVAR_ARCHIVE);
    }
    if (!r_dx12ViewmodelLightSmooth) {
        r_dx12ViewmodelLightSmooth = ri.Cvar_Get("r_dx12ViewmodelLightSmooth", "0.18", CVAR_ARCHIVE);
    }
    if (!r_dx12ModelLightcasters) {
        r_dx12ModelLightcasters = ri.Cvar_Get("r_dx12ModelLightcasters", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12ModelLightcasterMax) {
        r_dx12ModelLightcasterMax = ri.Cvar_Get("r_dx12ModelLightcasterMax", "8", CVAR_ARCHIVE);
    }
    if (!r_dx12ModelLightcasterDistance) {
        r_dx12ModelLightcasterDistance = ri.Cvar_Get("r_dx12ModelLightcasterDistance", "2400", CVAR_ARCHIVE);
    }
    if (!r_dx12StaticModelLod) {
        r_dx12StaticModelLod = ri.Cvar_Get("r_dx12StaticModelLod", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12StaticLodStart) {
        r_dx12StaticLodStart = ri.Cvar_Get("r_dx12StaticLodStart", "1400", CVAR_ARCHIVE);
    }
    if (!r_dx12StaticLodStep) {
        r_dx12StaticLodStep = ri.Cvar_Get("r_dx12StaticLodStep", "1100", CVAR_ARCHIVE);
    }
    if (!r_dx12DynamicModelLod) {
        r_dx12DynamicModelLod = ri.Cvar_Get("r_dx12DynamicModelLod", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12CharacterModelLod) {
        r_dx12CharacterModelLod = ri.Cvar_Get("r_dx12CharacterModelLod", "0", CVAR_ARCHIVE);
    }
    if (!r_dx12CharacterLodMode) {
        r_dx12CharacterLodMode = ri.Cvar_Get("r_dx12CharacterLodMode", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12CharacterLodStart) {
        r_dx12CharacterLodStart = ri.Cvar_Get("r_dx12CharacterLodStart", "768", CVAR_ARCHIVE);
    }
    if (!r_dx12CharacterLodMinVerts) {
        r_dx12CharacterLodMinVerts = ri.Cvar_Get("r_dx12CharacterLodMinVerts", "0.70", CVAR_ARCHIVE);
    }
    if (!r_dx12DynamicModelCull) {
        r_dx12DynamicModelCull = ri.Cvar_Get("r_dx12DynamicModelCull", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12GpuSkinning) {
        r_dx12GpuSkinning = ri.Cvar_Get("r_dx12GpuSkinning", "1", CVAR_ARCHIVE);
    }
}

static qboolean DX12_ModelLodEnabled()
{
    DX12_EnsureModelLodCvars();
    return (!r_uselod || r_uselod->integer) ? qtrue : qfalse;
}

static qboolean DX12_StaticModelLodEnabled()
{
    DX12_EnsureModelLodCvars();
    if (r_dx12StaticModelLod && !r_dx12StaticModelLod->integer) {
        return qfalse;
    }
    if (r_staticlod && !r_staticlod->integer) {
        return qfalse;
    }
    return DX12_ModelLodEnabled();
}

static qboolean DX12_DynamicModelLodEnabled()
{
    DX12_EnsureModelLodCvars();
    if (r_dx12DynamicModelLod && !r_dx12DynamicModelLod->integer) {
        return qfalse;
    }
    return DX12_ModelLodEnabled();
}

static qboolean DX12_CharacterModelLodEnabled()
{
    DX12_EnsureModelLodCvars();
    if (r_dx12CharacterLodMode) {
        return r_dx12CharacterLodMode->integer > 0 ? qtrue : qfalse;
    }
    return (r_dx12CharacterModelLod && r_dx12CharacterModelLod->integer) ? qtrue : qfalse;
}

static float DX12_ClampedCvarValue(cvar_t *cvar, float fallback, float minValue, float maxValue)
{
    float value = cvar ? cvar->value : fallback;
    if (value < minValue) {
        value = minValue;
    }
    if (value > maxValue) {
        value = maxValue;
    }
    return value;
}

static float DX12_CalcLodMetric(const refdef_t *fd, const vec3_t origin, float radius)
{
    if (!fd || radius <= 0.0f) {
        return 1.0f;
    }

    vec3_t delta;
    VectorSubtract(origin, fd->vieworg, delta);
    float distance = sqrtf(DotProduct(delta, delta));
    if (distance < 1.0f) {
        distance = 1.0f;
    }

    const float fovX = fd->fov_x > 1.0f ? fd->fov_x : 90.0f;
    return fabsf(radius) * (100.0f / fovX) / distance;
}

static int DX12_GetLodCutoff(const skelHeaderGame_t *skel, float lodMetric, int renderfx)
{
    if (!skel || !skel->pLOD || !DX12_ModelLodEnabled()) {
        return 0;
    }

    const lodControl_t *LOD = skel->pLOD;
    const float lodScale = DX12_ClampedCvarValue(r_lodscale, 1.1f, 0.05f, 8.0f);
    const float lodCap = DX12_ClampedCvarValue(r_lodcap, 1.0f, 0.0f, 1.0f);
    const float viewModelCap = DX12_ClampedCvarValue(r_lodviewmodelcap, 0.25f, 0.0f, 1.0f);
    float lodCapMetric;

    if (renderfx & RF_DEPTHHACK) {
        lodCapMetric = LOD->maxMetric + (LOD->minMetric - LOD->maxMetric) * viewModelCap;
    } else {
        const float cappedMetric = (LOD->minMetric - LOD->maxMetric) * lodCap + LOD->maxMetric;
        lodCapMetric = (lodMetric - LOD->maxMetric) * lodScale + LOD->maxMetric;
        if (lodCapMetric > cappedMetric) {
            lodCapMetric = cappedMetric;
        }
    }

    if (lodCapMetric >= LOD->minMetric) {
        return (int)LOD->curve[0].val;
    }
    if (lodCapMetric <= LOD->maxMetric) {
        return (int)LOD->curve[4].val;
    }
    if (lodCapMetric <= LOD->consts[3].cutoff) {
        return (int)(lodCapMetric * LOD->consts[3].scale + LOD->consts[3].base);
    }
    if (lodCapMetric <= LOD->consts[2].cutoff) {
        return (int)(lodCapMetric * LOD->consts[2].scale + LOD->consts[2].base);
    }
    if (lodCapMetric <= LOD->consts[1].cutoff) {
        return (int)(lodCapMetric * LOD->consts[1].scale + LOD->consts[1].base);
    }
    return (int)(lodCapMetric * LOD->consts[0].scale + LOD->consts[0].base);
}

static int DX12_LodRenderCountForCutoff(const skelSurfaceGame_t *surface, int lodCutoff)
{
    if (!surface || surface->numVerts <= 0) {
        return 0;
    }
    if (lodCutoff <= 0 || surface->numVerts <= 3 || !surface->pCollapseIndex) {
        return surface->numVerts;
    }
    if (surface->pCollapseIndex[2] < lodCutoff) {
        return 0;
    }

    int low = 3;
    int high = surface->numVerts;
    while (low < high) {
        const int mid = (low + high + 1) >> 1;
        if (surface->pCollapseIndex[mid - 1] >= lodCutoff) {
            low = mid;
        } else {
            high = mid - 1;
        }
    }
    return low;
}

static int DX12_LodRenderCountForMetric(const skelHeaderGame_t *skel, const skelSurfaceGame_t *surface, float lodMetric, int renderfx)
{
    if (!surface) {
        return 0;
    }
    return DX12_LodRenderCountForCutoff(surface, DX12_GetLodCutoff(skel, lodMetric, renderfx));
}

static float DX12_StaticBuildMetricForLevel(const skelHeaderGame_t *skel, int lodLevel)
{
    if (!skel || !skel->pLOD || lodLevel <= 0) {
        return 1.0f;
    }

    static const float fractions[DX12_STATIC_MODEL_LOD_LEVELS] = { 1.0f, 0.62f, 0.36f, 0.14f };
    const lodControl_t *LOD = skel->pLOD;
    const float fraction = fractions[lodLevel < DX12_STATIC_MODEL_LOD_LEVELS ? lodLevel : DX12_STATIC_MODEL_LOD_LEVELS - 1];
    return LOD->maxMetric + (LOD->minMetric - LOD->maxMetric) * fraction;
}

static void DX12_AppendSurfaceIndexesForRenderCount(
    const skelSurfaceGame_t *surface,
    int baseVertex,
    int renderCount,
    std::vector<UINT> &indexes,
    std::vector<int> *collapseScratch = NULL)
{
    if (!surface || !surface->pTriangles || surface->numTriangles <= 0 || renderCount <= 0) {
        return;
    }

    const int totalIndexes = surface->numTriangles * 3;
    if (renderCount >= surface->numVerts || !surface->pCollapse) {
        for (int i = 0; i < totalIndexes; i += 3) {
            const int i0 = surface->pTriangles[i + 0];
            const int i1 = surface->pTriangles[i + 1];
            const int i2 = surface->pTriangles[i + 2];
            if (i0 < 0 || i0 >= surface->numVerts || i1 < 0 || i1 >= surface->numVerts || i2 < 0 || i2 >= surface->numVerts) {
                continue;
            }
            indexes.push_back((UINT)(baseVertex + i0));
            indexes.push_back((UINT)(baseVertex + i1));
            indexes.push_back((UINT)(baseVertex + i2));
        }
        return;
    }

    std::vector<int> localCollapse;
    std::vector<int> &collapse = collapseScratch ? *collapseScratch : localCollapse;
    collapse.resize((size_t)surface->numVerts);
    for (int i = 0; i < renderCount; i++) {
        collapse[(size_t)i] = i;
    }
    for (int i = renderCount; i < surface->numVerts; i++) {
        const int mapped = surface->pCollapse[i];
        collapse[(size_t)i] = (mapped >= 0 && mapped < i) ? collapse[(size_t)mapped] : 0;
    }

    for (int i = 0; i < totalIndexes; i += 3) {
        const int i0 = surface->pTriangles[i + 0];
        const int i1 = surface->pTriangles[i + 1];
        const int i2 = surface->pTriangles[i + 2];
        if (i0 < 0 || i0 >= surface->numVerts || i1 < 0 || i1 >= surface->numVerts || i2 < 0 || i2 >= surface->numVerts) {
            continue;
        }

        const int c0 = collapse[(size_t)i0];
        const int c1 = collapse[(size_t)i1];
        const int c2 = collapse[(size_t)i2];
        if (c0 == c1 || c1 == c2 || c2 == c0) {
            break;
        }

        indexes.push_back((UINT)(baseVertex + c0));
        indexes.push_back((UINT)(baseVertex + c1));
        indexes.push_back((UINT)(baseVertex + c2));
    }
}

static void DX12_BuildDynamicSurfaceIndexScratch(const skelSurfaceGame_t *surface, int renderCount)
{
    dx12_dynamicIndexScratch.clear();
    if (!surface || surface->numTriangles <= 0) {
        return;
    }

    const size_t expectedIndexes = (size_t)surface->numTriangles * 3u;
    if (dx12_dynamicIndexScratch.capacity() < expectedIndexes) {
        dx12_dynamicIndexScratch.reserve(expectedIndexes);
    }

    DX12_AppendSurfaceIndexesForRenderCount(surface, 0, renderCount, dx12_dynamicIndexScratch, &dx12_dynamicCollapseScratch);
}

static void DX12_StaticClearBounds(vec3_t mins, vec3_t maxs)
{
    mins[0] = mins[1] = mins[2] = FLT_MAX;
    maxs[0] = maxs[1] = maxs[2] = -FLT_MAX;
}

static void DX12_StaticAddBoundsToBounds(const vec3_t srcMins, const vec3_t srcMaxs, vec3_t dstMins, vec3_t dstMaxs)
{
    for (int axis = 0; axis < 3; axis++) {
        if (srcMins[axis] < dstMins[axis]) {
            dstMins[axis] = srcMins[axis];
        }
        if (srcMaxs[axis] > dstMaxs[axis]) {
            dstMaxs[axis] = srcMaxs[axis];
        }
    }
}

static void DX12_StaticAddUniqueModel(std::vector<int> &models, int sourceStaticModel)
{
    if (sourceStaticModel < 0) {
        return;
    }
    if (std::find(models.begin(), models.end(), sourceStaticModel) == models.end()) {
        models.push_back(sourceStaticModel);
    }
}

static void DX12_StaticFinalizeBounds(const vec3_t mins, const vec3_t maxs, vec3_t center, float *radius)
{
    if (!radius) {
        return;
    }

    float radiusSquared = 0.0f;
    for (int axis = 0; axis < 3; axis++) {
        center[axis] = 0.5f * (mins[axis] + maxs[axis]);
        const float extent = maxs[axis] - center[axis];
        radiusSquared += extent * extent;
    }
    *radius = sqrtf(radiusSquared);
}

static float DX12_StaticClampFloat(float value, float low, float high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static qboolean DX12_StaticNormalizeVec3(vec3_t v, const vec3_t fallback)
{
    const float lengthSq = DotProduct(v, v);
    if (lengthSq <= 0.000001f) {
        if (fallback) {
            VectorCopy(fallback, v);
            return qtrue;
        }
        return qfalse;
    }

    const float invLength = 1.0f / sqrtf(lengthSq);
    VectorScale(v, invLength, v);
    return qtrue;
}

static void DX12_DynamicEntityBaseColor(const refEntity_t *ent, float color[4])
{
    if (!color) {
        return;
    }

    const qboolean useEntityColor =
        (ent && (ent->shaderRGBA[0] | ent->shaderRGBA[1] | ent->shaderRGBA[2] | ent->shaderRGBA[3])) ? qtrue : qfalse;
    color[0] = useEntityColor ? (float)ent->shaderRGBA[0] / 255.0f : 1.0f;
    color[1] = useEntityColor ? (float)ent->shaderRGBA[1] / 255.0f : 1.0f;
    color[2] = useEntityColor ? (float)ent->shaderRGBA[2] / 255.0f : 1.0f;
    color[3] = useEntityColor ? (float)ent->shaderRGBA[3] / 255.0f : 1.0f;
}

static void DX12_DynamicEntityLightOrigin(const refdef_t *fd, const refEntity_t *ent, qboolean viewModelPass, vec3_t origin)
{
    if (!origin) {
        return;
    }
    if (viewModelPass && fd) {
        VectorCopy(fd->vieworg, origin);
        return;
    }
    if (ent && (ent->renderfx & RF_LIGHTING_ORIGIN)) {
        VectorCopy(ent->lightingOrigin, origin);
        return;
    }
    if (ent) {
        VectorCopy(ent->origin, origin);
        return;
    }
    VectorClear(origin);
}

static void DX12_SmoothViewmodelLight(const refdef_t *fd, vec3_t light)
{
    if (!fd || !light) {
        return;
    }

    const float smooth = DX12_StaticClampFloat(r_dx12ViewmodelLightSmooth ? r_dx12ViewmodelLightSmooth->value : 0.18f, 0.0f, 0.95f);
    const int dt = dx12_viewModelLightTime >= 0 ? fd->time - dx12_viewModelLightTime : 0;
    if (!dx12_viewModelLightValid || dt < 0 || dt > 1000 || smooth <= 0.0f) {
        VectorCopy(light, dx12_viewModelLight);
        dx12_viewModelLightValid = qtrue;
        dx12_viewModelLightTime = fd->time;
        return;
    }

    const float frameBlend = DX12_StaticClampFloat((float)dt / 120.0f, 0.08f, 0.45f);
    const float blend = DX12_StaticClampFloat(frameBlend * (1.0f - smooth), 0.02f, 0.50f);
    for (int i = 0; i < 3; i++) {
        dx12_viewModelLight[i] += (light[i] - dx12_viewModelLight[i]) * blend;
        light[i] = dx12_viewModelLight[i];
    }
    dx12_viewModelLightTime = fd->time;
}

static void DX12_ApplyDynamicEntityLighting(const refdef_t *fd, const refEntity_t *ent, qboolean viewModelPass, float color[4])
{
    if (!color || (fd && (fd->rdflags & RDF_NOWORLDMODEL))) {
        return;
    }

    DX12_EnsureModelLodCvars();
    if (r_dx12EntityLighting && !r_dx12EntityLighting->integer) {
        return;
    }

    vec3_t lightOrigin;
    vec3_t gridLight;
    DX12_DynamicEntityLightOrigin(fd, ent, viewModelPass, lightOrigin);
    const qboolean sampled = DX12_LightGridValue(lightOrigin, gridLight);
    if (!sampled && (!fd || (fd->rdflags & RDF_NOWORLDMODEL))) {
        return;
    }
    if (viewModelPass) {
        DX12_SmoothViewmodelLight(fd, gridLight);
    }

    const float scale = DX12_StaticClampFloat(r_dx12EntityLightScale ? r_dx12EntityLightScale->value : 1.0f, 0.25f, 1.50f);
    const float minLight = viewModelPass ? 0.38f : 0.16f;
    for (int i = 0; i < 3; i++) {
        const float l = DX12_StaticClampFloat((gridLight[i] / 255.0f) * scale, minLight, 1.0f);
        color[i] *= l;
    }
}

static void DX12_StaticBuildSurfaceVertices(
    const dx12_static_model_instance_t *instance,
    const skelHeaderGame_t *skel,
    const skelSurfaceGame_t *surface,
    const skelBoneCache_t *bones,
    int meshIndex,
    int modelVertexOffset,
    std::vector<dx12_vertex_t> &verts)
{
    if (!instance || !skel || !surface || !surface->pVerts || !bones) {
        return;
    }

    const int baseVertex = (int)verts.size();
    verts.resize(verts.size() + (size_t)surface->numVerts);

    const skeletorVertex_t *vertex = surface->pVerts;
    for (int i = 0; i < surface->numVerts; i++) {
        vec3_t local = {};
        vec3_t normal = {};
        const byte *color = DX12_StaticColorForVertex(instance, modelVertexOffset + i);
        const skelWeight_t *weights = (const skelWeight_t *)((const byte *)vertex + sizeof(skeletorVertex_t) + (size_t)vertex->numMorphs * sizeof(skeletorMorph_t));

        for (int w = 0; w < vertex->numWeights; w++) {
            int channel = weights[w].boneIndex;
            if (meshIndex > 0 && channel >= 0 && channel < skel->numBones && ri.TIKI_GetLocalChannel) {
                channel = ri.TIKI_GetLocalChannel(instance->tiki, skel->pBones[channel].channel);
            }
            if (channel < 0 || channel >= TIKI_MAX_BONES) {
                continue;
            }

            const skelBoneCache_t *bone = &bones[channel];
            const float weight = weights[w].boneWeight;
            const float px = weights[w].offset[0] * bone->matrix[0][0] + weights[w].offset[1] * bone->matrix[1][0] + weights[w].offset[2] * bone->matrix[2][0] + bone->offset[0];
            const float py = weights[w].offset[0] * bone->matrix[0][1] + weights[w].offset[1] * bone->matrix[1][1] + weights[w].offset[2] * bone->matrix[2][1] + bone->offset[1];
            const float pz = weights[w].offset[0] * bone->matrix[0][2] + weights[w].offset[1] * bone->matrix[1][2] + weights[w].offset[2] * bone->matrix[2][2] + bone->offset[2];
            local[0] += px * weight;
            local[1] += py * weight;
            local[2] += pz * weight;

            normal[0] += (vertex->normal[0] * bone->matrix[0][0] + vertex->normal[1] * bone->matrix[1][0] + vertex->normal[2] * bone->matrix[2][0]) * weight;
            normal[1] += (vertex->normal[0] * bone->matrix[0][1] + vertex->normal[1] * bone->matrix[1][1] + vertex->normal[2] * bone->matrix[2][1]) * weight;
            normal[2] += (vertex->normal[0] * bone->matrix[0][2] + vertex->normal[1] * bone->matrix[1][2] + vertex->normal[2] * bone->matrix[2][2]) * weight;
        }

        vec3_t world;
        DX12_StaticTransformPoint(instance, local, world);
        vec3_t worldNormal = {};
        const qboolean normalValid = DX12_StaticTransformNormal(instance, normal, worldNormal);

        dx12_vertex_t &out = verts[(size_t)baseVertex + (size_t)i];
        out.x = world[0];
        out.y = world[1];
        out.z = world[2];
        out.w = 1.0f;
        out.u = vertex->texCoords[0];
        out.v = vertex->texCoords[1];
        out.r = (float)color[0] / 255.0f;
        out.g = (float)color[1] / 255.0f;
        out.b = (float)color[2] / 255.0f;
        out.a = (float)color[3] / 255.0f;
        out.wx = world[0];
        out.wy = world[1];
        out.wz = world[2];
        out.worldValid = 2.0f;
        out.nx = worldNormal[0];
        out.ny = worldNormal[1];
        out.nz = worldNormal[2];
        out.normalValid = normalValid ? 1.0f : 0.0f;

        vertex = (const skeletorVertex_t *)((const byte *)vertex + sizeof(skeletorVertex_t) + (size_t)vertex->numMorphs * sizeof(skeletorMorph_t) + (size_t)vertex->numWeights * sizeof(skelWeight_t));
    }
}

static qboolean DX12_StaticUploadBuffers(const std::vector<dx12_vertex_t> &verts, const std::vector<UINT> &indexes)
{
    if (!dx12.device || !dx12.queue || verts.empty() || indexes.empty()) {
        return qfalse;
    }

    const UINT64 vertexBytes = (UINT64)verts.size() * sizeof(dx12_vertex_t);
    const UINT64 indexBytes = (UINT64)indexes.size() * sizeof(UINT);
    if (vertexBytes > UINT_MAX || indexBytes > UINT_MAX) {
        ri.Printf(PRINT_WARNING, "DX12: static model GPU buffers too large\n");
        return qfalse;
    }

    D3D12_HEAP_PROPERTIES defaultHeap = DX12_HeapProperties(D3D12_HEAP_TYPE_DEFAULT);
    D3D12_RESOURCE_DESC vertexDesc = DX12_BufferDesc(vertexBytes);
    D3D12_RESOURCE_DESC indexDesc = DX12_BufferDesc(indexBytes);
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &vertexDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            NULL,
            IID_PPV_ARGS(&dx12_staticVertexBuffer)), "CreateCommittedResource(static model vertex)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &indexDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            NULL,
            IID_PPV_ARGS(&dx12_staticIndexBuffer)), "CreateCommittedResource(static model index)")) {
        return qfalse;
    }

    D3D12_HEAP_PROPERTIES uploadHeap = DX12_HeapProperties(D3D12_HEAP_TYPE_UPLOAD);
    ComPtr<ID3D12Resource> vertexUpload;
    ComPtr<ID3D12Resource> indexUpload;
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &vertexDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            NULL,
            IID_PPV_ARGS(&vertexUpload)), "CreateCommittedResource(static model vertex upload)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &indexDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            NULL,
            IID_PPV_ARGS(&indexUpload)), "CreateCommittedResource(static model index upload)")) {
        return qfalse;
    }

    D3D12_RANGE readRange = {};
    void *mapped = NULL;
    if (!DX12_Check(vertexUpload->Map(0, &readRange, &mapped), "Map(static model vertex upload)")) {
        return qfalse;
    }
    memcpy(mapped, verts.data(), (size_t)vertexBytes);
    vertexUpload->Unmap(0, NULL);

    mapped = NULL;
    if (!DX12_Check(indexUpload->Map(0, &readRange, &mapped), "Map(static model index upload)")) {
        return qfalse;
    }
    memcpy(mapped, indexes.data(), (size_t)indexBytes);
    indexUpload->Unmap(0, NULL);

    ComPtr<ID3D12CommandAllocator> uploadAllocator;
    ComPtr<ID3D12GraphicsCommandList> uploadList;
    if (!DX12_Check(dx12.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&uploadAllocator)), "CreateCommandAllocator(static model upload)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, uploadAllocator.Get(), NULL, IID_PPV_ARGS(&uploadList)), "CreateCommandList(static model upload)")) {
        return qfalse;
    }

    uploadList->CopyBufferRegion(dx12_staticVertexBuffer.Get(), 0, vertexUpload.Get(), 0, vertexBytes);
    uploadList->CopyBufferRegion(dx12_staticIndexBuffer.Get(), 0, indexUpload.Get(), 0, indexBytes);

    D3D12_RESOURCE_BARRIER barriers[2] = {};
    barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition.pResource = dx12_staticVertexBuffer.Get();
    barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[1].Transition.pResource = dx12_staticIndexBuffer.Get();
    barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_INDEX_BUFFER;
    uploadList->ResourceBarrier(2, barriers);

    uploadList->Close();
    ID3D12CommandList *lists[] = { uploadList.Get() };
    dx12.queue->ExecuteCommandLists(1, lists);
    DX12_SignalAndWait();

    dx12_staticVbv.BufferLocation = dx12_staticVertexBuffer->GetGPUVirtualAddress();
    dx12_staticVbv.SizeInBytes = (UINT)vertexBytes;
    dx12_staticVbv.StrideInBytes = sizeof(dx12_vertex_t);
    dx12_staticIbv.BufferLocation = dx12_staticIndexBuffer->GetGPUVirtualAddress();
    dx12_staticIbv.SizeInBytes = (UINT)indexBytes;
    dx12_staticIbv.Format = DXGI_FORMAT_R32_UINT;
    dx12_staticGpuReady = qtrue;
    return qtrue;
}

static void DX12_StaticBuildSurfaceBounds(dx12_static_model_surface_t *surface, const std::vector<dx12_vertex_t> &verts, const std::vector<UINT> &indexes)
{
    if (!surface || surface->numIndexes <= 0 || surface->firstIndex < 0 || (size_t)(surface->firstIndex + surface->numIndexes) > indexes.size()) {
        return;
    }

    DX12_StaticClearBounds(surface->mins, surface->maxs);
    for (int i = 0; i < surface->numIndexes; i++) {
        const UINT index = indexes[(size_t)surface->firstIndex + (size_t)i];
        if ((size_t)index >= verts.size()) {
            continue;
        }

        const dx12_vertex_t &v = verts[(size_t)index];
        const float xyz[3] = { v.wx, v.wy, v.wz };
        for (int axis = 0; axis < 3; axis++) {
            if (xyz[axis] < surface->mins[axis]) {
                surface->mins[axis] = xyz[axis];
            }
            if (xyz[axis] > surface->maxs[axis]) {
                surface->maxs[axis] = xyz[axis];
            }
        }
    }

    DX12_StaticFinalizeBounds(surface->mins, surface->maxs, surface->center, &surface->radius);
}

static qboolean DX12_StaticSurfaceAverageNormal(const dx12_static_model_surface_t *surface, const std::vector<dx12_vertex_t> &verts, const std::vector<UINT> &indexes, vec3_t normal)
{
    if (!surface || !normal || surface->numIndexes <= 0 || surface->firstIndex < 0 || (size_t)(surface->firstIndex + surface->numIndexes) > indexes.size()) {
        return qfalse;
    }

    VectorClear(normal);
    int samples = 0;
    for (int i = 0; i < surface->numIndexes; i++) {
        const UINT index = indexes[(size_t)surface->firstIndex + (size_t)i];
        if ((size_t)index >= verts.size()) {
            continue;
        }
        const dx12_vertex_t &v = verts[(size_t)index];
        if (v.normalValid <= 0.5f) {
            continue;
        }
        normal[0] += v.nx;
        normal[1] += v.ny;
        normal[2] += v.nz;
        samples++;
    }

    const vec3_t up = { 0.0f, 0.0f, 1.0f };
    if (samples > 0 && DX12_StaticNormalizeVec3(normal, up)) {
        return qtrue;
    }

    VectorCopy(up, normal);
    return qtrue;
}

static void DX12_MaybeAddStaticModelTextureLight(const dx12_static_model_instance_t *instance, const dx12_static_model_surface_t *surface, const std::vector<dx12_vertex_t> &verts, const std::vector<UINT> &indexes)
{
    if (!surface || surface->numIndexes <= 0 || surface->radius <= 1.0f) {
        return;
    }

    float baseRadius = 0.0f;
    float intensity = 0.0f;
    vec3_t color;
    qboolean matched = qfalse;
    dx12_material_t *material = DX12_MaterialForHandle(surface->hShader);
    if (material && material->name[0]) {
        matched = DX12_TextureLightInfoForName(material->name, &baseRadius, color, &intensity);
    }
    if (!matched && instance && instance->model[0]) {
        matched = DX12_TextureLightInfoForName(instance->model, &baseRadius, color, &intensity);
    }
    if (!matched) {
        return;
    }
    if (surface->radius > 900.0f && baseRadius < 700.0f) {
        return;
    }

    vec3_t normal;
    DX12_StaticSurfaceAverageNormal(surface, verts, indexes, normal);
    const float lightRadius = DX12_StaticClampFloat(baseRadius + DX12_StaticClampFloat(surface->radius * 0.28f, 0.0f, 240.0f), 96.0f, 1300.0f);
    const float offset = DX12_StaticClampFloat(lightRadius * 0.052f, 8.0f, 40.0f);
    vec3_t origin;
    VectorMA(surface->center, offset, normal, origin);
    float projection = 0.0f;
    float bloom = 0.0f;
    dx12_material_t *styleMaterial = DX12_MaterialForHandle(surface->hShader);
    if (styleMaterial && styleMaterial->name[0]) {
        DX12_TextureLightStyleForName(styleMaterial->name, &projection, &bloom);
    } else if (instance && instance->model[0]) {
        DX12_TextureLightStyleForName(instance->model, &projection, &bloom);
    }
    DX12_AddStaticTextureLightEx(origin, normal, lightRadius, color[0], color[1], color[2], intensity, projection, bloom);
}

static void DX12_StaticBuildSurfaceLodRanges(
    dx12_static_model_surface_t *outSurface,
    const skelHeaderGame_t *skel,
    const skelSurfaceGame_t *surface,
    int baseVertex,
    std::vector<UINT> &indexes)
{
    if (!outSurface || !surface) {
        return;
    }

    for (int lod = 0; lod < DX12_STATIC_MODEL_LOD_LEVELS; lod++) {
        int renderCount = surface->numVerts;
        if (lod > 0 && DX12_StaticModelLodEnabled() && skel && skel->pLOD && surface->pCollapse && surface->pCollapseIndex) {
            renderCount = DX12_LodRenderCountForMetric(skel, surface, DX12_StaticBuildMetricForLevel(skel, lod), 0);
        }

        outSurface->lodFirstIndex[lod] = (int)indexes.size();
        DX12_AppendSurfaceIndexesForRenderCount(surface, baseVertex, renderCount, indexes);
        outSurface->lodNumIndexes[lod] = (int)indexes.size() - outSurface->lodFirstIndex[lod];
    }

    outSurface->firstIndex = outSurface->lodFirstIndex[0];
    outSurface->numIndexes = outSurface->lodNumIndexes[0];
}

static int DX12_StaticBatchCell(float coordinate, float cellSize)
{
    if (cellSize <= 0.0f) {
        return 0;
    }
    return (int)floorf(coordinate / cellSize);
}

static int DX12_StaticFindBatchGroup(
    const std::vector<dx12_static_model_batch_group_t> &groups,
    const dx12_static_model_surface_t *surface,
    const int cell[3],
    int maxIndexes)
{
    if (!surface || surface->translucent) {
        return -1;
    }

    for (size_t i = 0; i < groups.size(); i++) {
        const dx12_static_model_batch_group_t &group = groups[i];
        if (group.translucent || group.hShader != surface->hShader) {
            continue;
        }
        if (group.cell[0] != cell[0] || group.cell[1] != cell[1] || group.cell[2] != cell[2]) {
            continue;
        }
        if (maxIndexes > 0 && group.numIndexes + surface->numIndexes > maxIndexes) {
            continue;
        }
        return (int)i;
    }

    return -1;
}

static void DX12_StaticBuildBatches(std::vector<UINT> &indexes)
{
    dx12_staticBatches.clear();
    if (dx12_staticSurfaces.empty() || indexes.empty()) {
        return;
    }

    const float cellSize = DX12_StaticBatchCellSize();
    const int maxIndexes = DX12_StaticBatchMaxIndexes();
    std::vector<UINT> oldIndexes = indexes;
    std::vector<UINT> newIndexes;
    std::vector<dx12_static_model_batch_group_t> groups;
    newIndexes.reserve(oldIndexes.size());
    groups.reserve(dx12_staticSurfaces.size());

    for (size_t i = 0; i < dx12_staticSurfaces.size(); i++) {
        const dx12_static_model_surface_t *surface = &dx12_staticSurfaces[i];
        if (surface->numIndexes <= 0 || surface->firstIndex < 0 || (size_t)(surface->firstIndex + surface->numIndexes) > oldIndexes.size()) {
            continue;
        }

        int cell[3] = {};
        if (!surface->translucent) {
            for (int axis = 0; axis < 3; axis++) {
                cell[axis] = DX12_StaticBatchCell(surface->center[axis], cellSize);
            }
        }

        int groupIndex = DX12_StaticFindBatchGroup(groups, surface, cell, maxIndexes);
        if (groupIndex < 0) {
            dx12_static_model_batch_group_t group;
            group.hShader = surface->hShader;
            group.translucent = surface->translucent;
            DX12_CopyString(group.modelName, sizeof(group.modelName), surface->modelName);
            DX12_CopyString(group.surfaceName, sizeof(group.surfaceName), surface->surfaceName);
            group.firstSurface = (int)i;
            group.cell[0] = cell[0];
            group.cell[1] = cell[1];
            group.cell[2] = cell[2];
            DX12_StaticClearBounds(group.mins, group.maxs);
            groups.push_back(group);
            groupIndex = (int)groups.size() - 1;
        }

        dx12_static_model_batch_group_t &group = groups[(size_t)groupIndex];
        group.surfaces.push_back((int)i);
        group.numIndexes += surface->numIndexes;
        for (int lod = 0; lod < DX12_STATIC_MODEL_LOD_LEVELS; lod++) {
            group.lodNumIndexes[lod] += surface->lodNumIndexes[lod];
        }
        DX12_StaticAddUniqueModel(group.staticModels, surface->sourceStaticModel);
        DX12_StaticAddBoundsToBounds(surface->mins, surface->maxs, group.mins, group.maxs);
    }

    for (size_t groupIndex = 0; groupIndex < groups.size(); groupIndex++) {
        const dx12_static_model_batch_group_t &group = groups[groupIndex];
        if (group.surfaces.empty() || group.numIndexes <= 0) {
            continue;
        }

        dx12_static_model_batch_t batch;
        batch.hShader = group.hShader;
        batch.translucent = group.translucent;
        DX12_CopyString(batch.modelName, sizeof(batch.modelName), group.modelName);
        DX12_CopyString(batch.surfaceName, sizeof(batch.surfaceName), group.surfaceName);
        batch.firstSurface = group.firstSurface;
        VectorCopy(group.mins, batch.mins);
        VectorCopy(group.maxs, batch.maxs);
        batch.staticModels = group.staticModels;
        DX12_StaticFinalizeBounds(batch.mins, batch.maxs, batch.center, &batch.radius);

        for (int lod = 0; lod < DX12_STATIC_MODEL_LOD_LEVELS; lod++) {
            batch.lodFirstIndex[lod] = (int)newIndexes.size();
            for (size_t surfaceIndex = 0; surfaceIndex < group.surfaces.size(); surfaceIndex++) {
                const dx12_static_model_surface_t *surface = &dx12_staticSurfaces[(size_t)group.surfaces[surfaceIndex]];
                const int firstIndex = surface->lodFirstIndex[lod];
                const int numIndexes = surface->lodNumIndexes[lod];
                if (numIndexes <= 0 || firstIndex < 0 || (size_t)(firstIndex + numIndexes) > oldIndexes.size()) {
                    continue;
                }
                for (int k = 0; k < numIndexes; k++) {
                    newIndexes.push_back(oldIndexes[(size_t)firstIndex + (size_t)k]);
                }
            }
            batch.lodNumIndexes[lod] = (int)newIndexes.size() - batch.lodFirstIndex[lod];
        }

        batch.firstIndex = batch.lodFirstIndex[0];
        batch.numIndexes = batch.lodNumIndexes[0];
        if (batch.numIndexes > 0) {
            dx12_staticBatches.push_back(batch);
        }
    }

    if (!newIndexes.empty()) {
        indexes.swap(newIndexes);
    }
}

static void DX12_StaticLoadColors(const void *fileBuffer, const lump_t *lump)
{
    dx12_staticColors.clear();
    if (!fileBuffer || !lump || lump->filelen <= 0) {
        return;
    }

    const byte *src = (const byte *)fileBuffer + lump->fileofs;
    const int numColors = lump->filelen / 3;
    dx12_staticColors.resize((size_t)numColors * 4u);
    for (int i = 0; i < numColors; i++) {
        dx12_staticColors[(size_t)i * 4u + 0u] = src[(size_t)i * 3u + 0u];
        dx12_staticColors[(size_t)i * 4u + 1u] = src[(size_t)i * 3u + 1u];
        dx12_staticColors[(size_t)i * 4u + 2u] = src[(size_t)i * 3u + 2u];
        dx12_staticColors[(size_t)i * 4u + 3u] = 255;
    }
}

static qboolean DX12_StaticRegisterTiki(dx12_static_model_instance_t *instance)
{
    char tikiName[DX12_MAX_ASSET_PATH];

    if (!instance || !instance->model[0] || !ri.TIKI_RegisterTikiFlags) {
        return qfalse;
    }

    if (_strnicmp(instance->model, "models", 6) == 0) {
        DX12_CopyString(tikiName, sizeof(tikiName), instance->model);
    } else {
        Com_sprintf(tikiName, sizeof(tikiName), "models/%s", instance->model);
    }
    if (ri.FS_CanonicalFilename) {
        ri.FS_CanonicalFilename(tikiName);
    }

    instance->tiki = ri.TIKI_RegisterTikiFlags(tikiName, qfalse);
    if (!instance->tiki) {
        ri.Printf(PRINT_DEVELOPER, "DX12: static model tiki not found: %s\n", tikiName);
        return qfalse;
    }

    DX12_RegisterTikiShaders(instance->tiki);
    return qtrue;
}

void DX12_ResetWorldStaticModels()
{
    dx12_staticInstances.clear();
    dx12_staticSurfaces.clear();
    dx12_staticBatches.clear();
    dx12_staticColors.clear();
    dx12_staticVertexBuffer.Reset();
    dx12_staticIndexBuffer.Reset();
    dx12_staticVbv = D3D12_VERTEX_BUFFER_VIEW();
    dx12_staticIbv = D3D12_INDEX_BUFFER_VIEW();
    dx12_staticGpuReady = qfalse;
}

void DX12_LoadWorldStaticModels(const void *fileBuffer, long fileLength, dheader_t *header)
{
    lump_t *dataLump;
    lump_t *modelLump;
    std::vector<dx12_vertex_t> verts;
    std::vector<UINT> indexes;

    DX12_ResetWorldStaticModels();
    if (!fileBuffer || fileLength <= 0 || !header) {
        return;
    }

    dataLump = Q_GetLumpByVersion(header, LUMP_STATICMODELDATA);
    modelLump = Q_GetLumpByVersion(header, LUMP_STATICMODELDEF);
    if (!DX12_StaticValidateLump(dataLump, fileLength, 3, "static model data") ||
        !DX12_StaticValidateLump(modelLump, fileLength, sizeof(cStaticModel_t), "static model defs") ||
        modelLump->filelen <= 0) {
        return;
    }

    DX12_StaticLoadColors(fileBuffer, dataLump);

    const cStaticModel_t *models = (const cStaticModel_t *)((const byte *)fileBuffer + modelLump->fileofs);
    const int numModels = modelLump->filelen / (int)sizeof(cStaticModel_t);
    dx12_staticInstances.reserve((size_t)numModels);

    for (int i = 0; i < numModels; i++) {
        dx12_static_model_instance_t instance;
        DX12_CopyString(instance.model, sizeof(instance.model), models[i].model);
        for (int j = 0; j < 3; j++) {
            instance.origin[j] = LittleFloat(models[i].origin[j]);
            instance.angles[j] = LittleFloat(models[i].angles[j]);
        }
        instance.scale = LittleFloat(models[i].scale);
        if (instance.scale == 0.0f) {
            instance.scale = 1.0f;
        }
        instance.firstColor = LittleLong(models[i].firstVertexData) / 3;
        instance.numColors = LittleLong(models[i].numVertexData);
        AngleVectorsLeft(instance.angles, instance.axis[0], instance.axis[1], instance.axis[2]);

        if (!DX12_StaticRegisterTiki(&instance)) {
            continue;
        }

        const int instanceIndex = (int)dx12_staticInstances.size();
        dx12_staticInstances.push_back(instance);
        dx12_static_model_instance_t *stored = &dx12_staticInstances[(size_t)instanceIndex];
        skelBoneCache_t bones[TIKI_MAX_BONES] = {};
        float radius = 0.0f;
        vec3_t mins = {};
        vec3_t maxs = {};
        if (ri.TIKI_GetSkelAnimFrame) {
            ri.TIKI_GetSkelAnimFrame(stored->tiki, bones, &radius, &mins, &maxs);
        }

        dtikisurface_t *tikiSurface = stored->tiki->surfaces;
        int modelVertexOffset = 0;
        for (int mesh = 0; mesh < stored->tiki->numMeshes; mesh++) {
            skelHeaderGame_t *skel = ri.TIKI_GetSkel ? ri.TIKI_GetSkel(stored->tiki->mesh[mesh]) : NULL;
            if (!skel) {
                continue;
            }

            const skelSurfaceGame_t *surface = skel->pSurfaces;
            for (int surfIndex = 0; surfIndex < skel->numSurfaces && surface && tikiSurface; surfIndex++, surface = surface->pNext, tikiSurface++) {
                if (surface->numVerts <= 0 || surface->numTriangles <= 0 || !surface->pTriangles) {
                    modelVertexOffset += surface->numVerts;
                    continue;
                }

                const int baseVertex = (int)verts.size();
                DX12_StaticBuildSurfaceVertices(stored, skel, surface, bones, mesh, modelVertexOffset, verts);

                dx12_static_model_surface_t outSurface;
                outSurface.hShader = tikiSurface->hShader[0] ? (qhandle_t)tikiSurface->hShader[0] : dx12_whiteMaterial;
                DX12_CopyString(outSurface.modelName, sizeof(outSurface.modelName), stored->model);
                DX12_CopyString(outSurface.surfaceName, sizeof(outSurface.surfaceName), tikiSurface->name[0] ? tikiSurface->name : surface->name);
                outSurface.sourceStaticModel = i;
                outSurface.translucent = DX12_MaterialUsesTranslucentPass(outSurface.hShader);
                DX12_StaticBuildSurfaceLodRanges(&outSurface, skel, surface, baseVertex, indexes);
                if (outSurface.numIndexes > 0) {
                    DX12_StaticBuildSurfaceBounds(&outSurface, verts, indexes);
                    DX12_MaybeAddStaticModelTextureLight(stored, &outSurface, verts, indexes);
                    dx12_staticSurfaces.push_back(outSurface);
                }

                modelVertexOffset += surface->numVerts;
            }
        }
    }

    DX12_StaticBuildBatches(indexes);

    if (!verts.empty() && !indexes.empty() && DX12_StaticUploadBuffers(verts, indexes)) {
        DX12_RecordWorldGpuBatches(dx12_stats.worldLoadedGpuBatches + (int)dx12_staticBatches.size());
        ri.Printf(PRINT_ALL, "DX12: loaded static models (%d instances, %d surfaces, %d verts, %d indexes)\n",
            (int)dx12_staticInstances.size(), (int)dx12_staticSurfaces.size(), (int)verts.size(), (int)indexes.size());
    }
}

static qboolean DX12_StaticModelBatchCulled(const refdef_t *fd, const dx12_static_model_batch_t *batch)
{
    return (batch && DX12_BoundingSphereCulled(fd, batch->center, batch->radius)) ? qtrue : qfalse;
}

static qboolean DX12_StaticModelBatchVisible(const dx12_static_model_batch_t *batch)
{
    if (!batch || batch->staticModels.empty()) {
        return qtrue;
    }

    for (size_t i = 0; i < batch->staticModels.size(); i++) {
        if (DX12_WorldStaticModelVisible(batch->staticModels[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static int DX12_StaticModelBatchLodLevel(const refdef_t *fd, const dx12_static_model_batch_t *batch)
{
    if (!fd || !batch || !DX12_StaticModelLodEnabled()) {
        return 0;
    }

    const float start = DX12_ClampedCvarValue(r_dx12StaticLodStart, 1400.0f, 256.0f, 20000.0f);
    const float step = DX12_ClampedCvarValue(r_dx12StaticLodStep, 1100.0f, 256.0f, 20000.0f);
    vec3_t delta;
    VectorSubtract(batch->center, fd->vieworg, delta);
    float distance = sqrtf(DotProduct(delta, delta)) - batch->radius * 0.25f;
    if (distance < 0.0f) {
        distance = 0.0f;
    }

    int lod = 0;
    if (distance >= start + step * 2.0f) {
        lod = 3;
    } else if (distance >= start + step) {
        lod = 2;
    } else if (distance >= start) {
        lod = 1;
    }

    while (lod > 0 && batch->lodNumIndexes[lod] <= 0) {
        lod--;
    }
    return lod;
}

static qboolean DX12_ModelMaterialShouldForceNoCull(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return qfalse;
    }
    if (material->twoSided || material->alphaTest || material->hasCutoutAlpha) {
        return qtrue;
    }
    for (int i = 0; i < material->layerCount && i < (int)DX12_MAX_MATERIAL_LAYERS; i++) {
        dx12_material_t *layer = DX12_MaterialForHandle(material->layerHandles[i]);
        if (layer && (layer->twoSided || layer->alphaTest || layer->hasCutoutAlpha)) {
            return qtrue;
        }
    }
    return qfalse;
}

static void DX12_DrawStaticModelBatch(const refdef_t *fd, const dx12_static_model_batch_t *batch, qboolean translucentPass)
{
    if (!batch || batch->numIndexes <= 0 || !dx12_staticGpuReady) {
        return;
    }

    const int lodLevel = DX12_StaticModelBatchLodLevel(fd, batch);
    const int drawFirstIndex = batch->lodFirstIndex[lodLevel];
    const int drawNumIndexes = batch->lodNumIndexes[lodLevel];
    if (drawNumIndexes <= 0) {
        return;
    }

    dx12_stats.worldGpuBatchesTested++;
    dx12_stats.worldInputTris += batch->numIndexes / 3;

    if (!DX12_StaticModelBatchVisible(batch)) {
        dx12_stats.worldGpuBatchesCulled++;
        return;
    }

    if (DX12_StaticModelBatchCulled(fd, batch)) {
        dx12_stats.worldGpuBatchesCulled++;
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(batch->hShader);
    if (!material) {
        return;
    }

    int draws = 0;
    auto drawMaterial = [&](qhandle_t hShader) {
        dx12_material_t *drawMaterial = DX12_MaterialForHandle(hShader);
        if (!drawMaterial || DX12_MaterialUsesTranslucentPass(hShader) != translucentPass) {
            return;
        }
        const qboolean forceNoCull = DX12_ModelMaterialShouldForceNoCull(hShader);
        qboolean pickerHighlight = qfalse;
        if (DX12_SurfacePickerWantsDraws()) {
            dx12_surface_picker_desc_t pickerDesc;
            pickerDesc.category = "static-model";
            pickerDesc.pass = translucentPass ? "translucent" : "opaque";
            pickerDesc.source = "DX12_DrawStaticModelBatch";
            pickerDesc.modelName = batch->modelName[0] ? batch->modelName : "static batch";
            pickerDesc.surfaceName = batch->surfaceName;
            pickerDesc.hShader = hShader;
            pickerDesc.firstIndex = drawFirstIndex;
            pickerDesc.numIndexes = drawNumIndexes;
            pickerDesc.sourceModel = batch->staticModels.empty() ? -1 : batch->staticModels[0];
            pickerDesc.sourceSurface = batch->firstSurface;
            pickerDesc.indexed = qtrue;
            pickerDesc.depthTest = qtrue;
            pickerDesc.translucentPass = translucentPass;
            pickerDesc.forceNoCull = forceNoCull;
            const int pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
            pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
        }
        dx12.commandList->SetPipelineState(DX12_WorldPsoForMaterialEx(hShader, translucentPass, forceNoCull));
        DX12_BindMaterial(hShader);
        if (pickerHighlight) {
            DX12_SurfacePickerSetOverride(qtrue);
        }
        dx12.commandList->DrawIndexedInstanced((UINT)drawNumIndexes, 1, (UINT)drawFirstIndex, 0, 0);
        if (pickerHighlight) {
            DX12_SurfacePickerSetOverride(qfalse);
        }
        dx12_stats.worldDrawnTris += drawNumIndexes / 3;
        DX12_RecordDrawCall(qtrue, drawNumIndexes);
        draws++;
    };

    drawMaterial(batch->hShader);
    const int layerCount = DX12_MaterialLayerCount(batch->hShader);
    for (int layer = 0; layer < layerCount; layer++) {
        drawMaterial(DX12_MaterialLayerHandle(batch->hShader, layer));
    }
    if (draws > 0) {
        dx12_stats.worldGpuBatchesDrawn++;
    }
}

static qboolean DX12_ModelMaterialCastsShadow(qhandle_t hShader)
{
    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return qfalse;
    }
    if (material->translucent || material->alphaTest || material->blendMode != DX12_BLEND_OPAQUE) {
        return qfalse;
    }
    return qtrue;
}

static void DX12_DrawStaticModelShadowBatch(const refdef_t *fd, const dx12_static_model_batch_t *batch)
{
    if (!fd || !batch || batch->numIndexes <= 0 || !dx12_staticGpuReady || batch->translucent || !DX12_ModelMaterialCastsShadow(batch->hShader)) {
        return;
    }

    if (DX12_ShadowCasterSphereCulled(batch->center, batch->radius)) {
        return;
    }

    if (!DX12_StaticModelBatchVisible(batch)) {
        return;
    }

    const int lodLevel = DX12_StaticModelBatchLodLevel(fd, batch);
    const int drawFirstIndex = batch->lodFirstIndex[lodLevel];
    const int drawNumIndexes = batch->lodNumIndexes[lodLevel];
    if (drawNumIndexes <= 0) {
        return;
    }

    dx12.commandList->DrawIndexedInstanced((UINT)drawNumIndexes, 1, (UINT)drawFirstIndex, 0, 0);
}

static qboolean DX12_EntityAxisValid(const refEntity_t *ent)
{
    if (!ent) {
        return qfalse;
    }

    const float len0 = DotProduct(ent->axis[0], ent->axis[0]);
    const float len1 = DotProduct(ent->axis[1], ent->axis[1]);
    const float len2 = DotProduct(ent->axis[2], ent->axis[2]);
    return (len0 > 0.0001f && len1 > 0.0001f && len2 > 0.0001f) ? qtrue : qfalse;
}

static void DX12_DynamicTransformPoint(const refEntity_t *ent, const dtiki_t *tiki, const vec3_t local, vec3_t out)
{
    vec3_t axis[3];
    const float entityScale = ent->scale != 0.0f ? ent->scale : 1.0f;
    const float scale = (tiki ? tiki->load_scale : 1.0f) * entityScale;

    if (DX12_EntityAxisValid(ent)) {
        AxisCopy(ent->axis, axis);
    } else {
        AxisClear(axis);
    }

    out[0] = ent->origin[0] + (axis[0][0] * local[0] + axis[1][0] * local[1] + axis[2][0] * local[2]) * scale;
    out[1] = ent->origin[1] + (axis[0][1] * local[0] + axis[1][1] * local[1] + axis[2][1] * local[2]) * scale;
    out[2] = ent->origin[2] + (axis[0][2] * local[0] + axis[1][2] * local[1] + axis[2][2] * local[2]) * scale;
}

static qboolean DX12_DynamicTransformNormal(const refEntity_t *ent, const vec3_t local, vec3_t out)
{
    vec3_t axis[3];
    if (!ent || !out) {
        return qfalse;
    }

    if (DX12_EntityAxisValid(ent)) {
        AxisCopy(ent->axis, axis);
    } else {
        AxisClear(axis);
    }

    out[0] = axis[0][0] * local[0] + axis[1][0] * local[1] + axis[2][0] * local[2];
    out[1] = axis[0][1] * local[0] + axis[1][1] * local[1] + axis[2][1] * local[2];
    out[2] = axis[0][2] * local[0] + axis[1][2] * local[1] + axis[2][2] * local[2];
    return VectorNormalize(out) > 0.0001f ? qtrue : qfalse;
}

static qboolean DX12_GpuSkinningEnabled()
{
    DX12_EnsureModelLodCvars();
    return (r_dx12GpuSkinning && r_dx12GpuSkinning->integer) ? qtrue : qfalse;
}

static UINT DX12_FrameUploadCapacity()
{
    return (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS);
}

static UINT DX12_AlignUploadOffset(UINT offset, UINT alignment)
{
    if (alignment <= 1) {
        return offset;
    }
    return (offset + alignment - 1u) & ~(alignment - 1u);
}

static qboolean DX12_AllocateFrameUpload(UINT bytes, UINT alignment, UINT *offset, byte **mapped)
{
    if (!offset || !mapped || !dx12.vertexMapped[dx12.frameIndex]) {
        return qfalse;
    }
    const UINT alignedOffset = DX12_AlignUploadOffset(dx12.vertexOffset, alignment);
    if (bytes == 0 || alignedOffset + bytes > DX12_FrameUploadCapacity()) {
        return qfalse;
    }

    *offset = alignedOffset;
    *mapped = dx12.vertexMapped[dx12.frameIndex] + alignedOffset;
    dx12.vertexOffset = alignedOffset + bytes;
    return qtrue;
}

static void DX12_BuildGpuSkinPalette(const refEntity_t *ent, const dtiki_t *tiki, const skelBoneCache_t *bones, dx12_skin_bone_palette_t *palette)
{
    if (!ent || !bones || !palette) {
        return;
    }

    memset(palette, 0, sizeof(*palette));

    vec3_t axis[3];
    if (DX12_EntityAxisValid(ent)) {
        AxisCopy(ent->axis, axis);
    } else {
        AxisClear(axis);
    }

    const float entityScale = ent->scale != 0.0f ? ent->scale : 1.0f;
    const float scale = (tiki ? tiki->load_scale : 1.0f) * entityScale;

    for (UINT boneIndex = 0; boneIndex < DX12_MAX_SKIN_BONES; boneIndex++) {
        const skelBoneCache_t *bone = &bones[boneIndex];
        for (int worldAxis = 0; worldAxis < 3; worldAxis++) {
            palette->rows[boneIndex][worldAxis][0] =
                scale * (axis[0][worldAxis] * bone->matrix[0][0] +
                         axis[1][worldAxis] * bone->matrix[0][1] +
                         axis[2][worldAxis] * bone->matrix[0][2]);
            palette->rows[boneIndex][worldAxis][1] =
                scale * (axis[0][worldAxis] * bone->matrix[1][0] +
                         axis[1][worldAxis] * bone->matrix[1][1] +
                         axis[2][worldAxis] * bone->matrix[1][2]);
            palette->rows[boneIndex][worldAxis][2] =
                scale * (axis[0][worldAxis] * bone->matrix[2][0] +
                         axis[1][worldAxis] * bone->matrix[2][1] +
                         axis[2][worldAxis] * bone->matrix[2][2]);
            palette->rows[boneIndex][worldAxis][3] =
                ent->origin[worldAxis] + scale * (axis[0][worldAxis] * bone->offset[0] +
                                                  axis[1][worldAxis] * bone->offset[1] +
                                                  axis[2][worldAxis] * bone->offset[2]);
        }
    }
}

static const skeletorVertex_t *DX12_NextSkeletorVertex(const skeletorVertex_t *vertex)
{
    if (!vertex) {
        return NULL;
    }
    return (const skeletorVertex_t *)((const byte *)vertex + sizeof(skeletorVertex_t) + (size_t)vertex->numMorphs * sizeof(skeletorMorph_t) + (size_t)vertex->numWeights * sizeof(skelWeight_t));
}

static int DX12_ResolveSkinChannel(dtiki_t *tiki, const skelHeaderGame_t *skel, int meshIndex, int boneIndex)
{
    int channel = boneIndex;
    if (meshIndex > 0 && skel && channel >= 0 && channel < skel->numBones && ri.TIKI_GetLocalChannel) {
        channel = ri.TIKI_GetLocalChannel(tiki, skel->pBones[channel].channel);
    }
    if (channel < 0 || channel >= (int)DX12_MAX_SKIN_BONES) {
        return -1;
    }
    return channel;
}

static void DX12_InsertSkinWeight(dx12_skinned_vertex_t *out, int slot, UINT bone, const vec3_t offset, float weight)
{
    switch (slot) {
    case 0:
        out->ox0 = offset[0]; out->oy0 = offset[1]; out->oz0 = offset[2]; out->weight0 = weight; out->bone0 = bone;
        break;
    case 1:
        out->ox1 = offset[0]; out->oy1 = offset[1]; out->oz1 = offset[2]; out->weight1 = weight; out->bone1 = bone;
        break;
    case 2:
        out->ox2 = offset[0]; out->oy2 = offset[1]; out->oz2 = offset[2]; out->weight2 = weight; out->bone2 = bone;
        break;
    case 3:
        out->ox3 = offset[0]; out->oy3 = offset[1]; out->oz3 = offset[2]; out->weight3 = weight; out->bone3 = bone;
        break;
    }
}

static void DX12_NormalizeSkinVertex(dx12_skinned_vertex_t *out)
{
    float total = out->weight0 + out->weight1 + out->weight2 + out->weight3;
    if (total <= 0.0001f) {
        out->weight0 = 1.0f;
        return;
    }

    const float invTotal = 1.0f / total;
    out->weight0 *= invTotal;
    out->weight1 *= invTotal;
    out->weight2 *= invTotal;
    out->weight3 *= invTotal;
}

static void DX12_FillGpuSkinnedVertex(
    dx12_skinned_vertex_t *out,
    dtiki_t *tiki,
    const skelHeaderGame_t *skel,
    int meshIndex,
    const skeletorVertex_t *vertex,
    const float color[4])
{
    if (!out || !vertex) {
        return;
    }

    *out = dx12_skinned_vertex_t();
    out->u = vertex->texCoords[0];
    out->v = vertex->texCoords[1];
    out->r = color[0];
    out->g = color[1];
    out->b = color[2];
    out->a = color[3];
    out->nx = vertex->normal[0];
    out->ny = vertex->normal[1];
    out->nz = vertex->normal[2];
    vec3_t localNormal = { out->nx, out->ny, out->nz };
    out->normalValid = VectorNormalize(localNormal) > 0.0001f ? 1.0f : 0.0f;
    if (out->normalValid > 0.5f) {
        out->nx = localNormal[0];
        out->ny = localNormal[1];
        out->nz = localNormal[2];
    }

    const skelWeight_t *weights = (const skelWeight_t *)((const byte *)vertex + sizeof(skeletorVertex_t) + (size_t)vertex->numMorphs * sizeof(skeletorMorph_t));
    float slotWeights[4] = {};
    int slotCount = 0;

    for (int w = 0; w < vertex->numWeights; w++) {
        const int channel = DX12_ResolveSkinChannel(tiki, skel, meshIndex, weights[w].boneIndex);
        if (channel < 0 || weights[w].boneWeight <= 0.0f) {
            continue;
        }

        int slot = -1;
        if (slotCount < 4) {
            slot = slotCount++;
        } else {
            int lightest = 0;
            for (int i = 1; i < 4; i++) {
                if (slotWeights[i] < slotWeights[lightest]) {
                    lightest = i;
                }
            }
            if (weights[w].boneWeight > slotWeights[lightest]) {
                slot = lightest;
            }
        }

        if (slot >= 0) {
            slotWeights[slot] = weights[w].boneWeight;
            DX12_InsertSkinWeight(out, slot, (UINT)channel, weights[w].offset, weights[w].boneWeight);
        }
    }

    DX12_NormalizeSkinVertex(out);
}

static void DX12_CopyFrameBonesToCache(const skelAnimFrame_t *frame, int numBones, skelBoneCache_t *bones)
{
    if (!frame || !bones || numBones <= 0) {
        return;
    }

    if (numBones > TIKI_MAX_BONES) {
        numBones = TIKI_MAX_BONES;
    }

    for (int i = 0; i < numBones; i++) {
        VectorCopy(frame->bones[i][3], bones[i].offset);
        bones[i].matrix[0][0] = frame->bones[i][0][0];
        bones[i].matrix[0][1] = frame->bones[i][0][1];
        bones[i].matrix[0][2] = frame->bones[i][0][2];
        bones[i].matrix[0][3] = 0.0f;
        bones[i].matrix[1][0] = frame->bones[i][1][0];
        bones[i].matrix[1][1] = frame->bones[i][1][1];
        bones[i].matrix[1][2] = frame->bones[i][1][2];
        bones[i].matrix[1][3] = 0.0f;
        bones[i].matrix[2][0] = frame->bones[i][2][0];
        bones[i].matrix[2][1] = frame->bones[i][2][1];
        bones[i].matrix[2][2] = frame->bones[i][2][2];
        bones[i].matrix[2][3] = 0.0f;
    }
}

static qboolean DX12_GetDynamicEntityBones(const refEntity_t *ent, dtiki_t *tiki, skelBoneCache_t *bones)
{
    if (!ent || !tiki || !bones) {
        return qfalse;
    }

    memset(bones, 0, sizeof(skelBoneCache_t) * TIKI_MAX_BONES);

    if (ri.TIKI_SetPoseInternal && ri.TIKI_GetSkeletor && ri.GetFrameInternal && ri.TIKI_GetNumChannels) {
        void *skeletor = ri.TIKI_GetSkeletor(tiki, ent->entityNumber);
        const int numChannels = ri.TIKI_GetNumChannels(tiki);
        if (skeletor && numChannels > 0) {
            ri.TIKI_SetPoseInternal(skeletor, ent->frameInfo, ent->bone_tag, ent->bone_quat, ent->actionWeight);

            dx12_dynamicFrameScratch.resize(sizeof(skelAnimFrame_t) + (size_t)numChannels * sizeof(SkelMat4));
            skelAnimFrame_t *frame = (skelAnimFrame_t *)dx12_dynamicFrameScratch.data();
            ri.GetFrameInternal(tiki, ent->entityNumber, frame);
            DX12_CopyFrameBonesToCache(frame, numChannels, bones);
            return qtrue;
        }
    }

    if (ri.TIKI_GetSkelAnimFrame) {
        float radius = 0.0f;
        vec3_t mins = {};
        vec3_t maxs = {};
        ri.TIKI_GetSkelAnimFrame(tiki, bones, &radius, &mins, &maxs);
        return qtrue;
    }

    return qfalse;
}

static dx12_dynamic_bone_cache_entry_t *DX12_GetDynamicEntityBoneCache(const refEntity_t *ent, dtiki_t *tiki)
{
    if (!ent || !tiki) {
        return NULL;
    }

    DX12_EnsureDynamicBoneCacheFrame();

    for (size_t i = 0; i < dx12_dynamicBoneCache.size(); i++) {
        dx12_dynamic_bone_cache_entry_t &entry = dx12_dynamicBoneCache[i];
        if (entry.ent == ent && entry.tiki == tiki) {
            dx12_stats.dynamicBoneCacheHits++;
            return &entry;
        }
    }

    dx12_stats.dynamicBoneCacheMisses++;
    dx12_dynamicBoneCache.emplace_back();
    dx12_dynamic_bone_cache_entry_t &entry = dx12_dynamicBoneCache.back();
    entry.ent = ent;
    entry.tiki = tiki;
    if (!DX12_GetDynamicEntityBones(ent, tiki, entry.bones)) {
        dx12_dynamicBoneCache.pop_back();
        return NULL;
    }

    return &entry;
}

static void DX12_DynamicBuildSurfaceVertices(
    const refEntity_t *ent,
    dtiki_t *tiki,
    const skelHeaderGame_t *skel,
    const skelSurfaceGame_t *surface,
    const skelBoneCache_t *bones,
    int meshIndex,
    int renderCount,
    const float color[4],
    std::vector<dx12_vertex_t> &verts)
{
    if (!ent || !tiki || !skel || !surface || !surface->pVerts || !bones) {
        return;
    }

    int vertexCount = renderCount > 0 ? renderCount : surface->numVerts;
    if (vertexCount > surface->numVerts) {
        vertexCount = surface->numVerts;
    }
    if (vertexCount <= 0) {
        return;
    }

    const int baseVertex = (int)verts.size();
    verts.resize(verts.size() + (size_t)vertexCount);

    const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    const float *vertexColor = color ? color : white;

    const skeletorVertex_t *vertex = surface->pVerts;
    for (int i = 0; i < vertexCount; i++) {
        vec3_t local = {};
        vec3_t normal = {};
        const skelWeight_t *weights = (const skelWeight_t *)((const byte *)vertex + sizeof(skeletorVertex_t) + (size_t)vertex->numMorphs * sizeof(skeletorMorph_t));

        for (int w = 0; w < vertex->numWeights; w++) {
            int channel = weights[w].boneIndex;
            if (meshIndex > 0 && channel >= 0 && channel < skel->numBones && ri.TIKI_GetLocalChannel) {
                channel = ri.TIKI_GetLocalChannel(tiki, skel->pBones[channel].channel);
            }
            if (channel < 0 || channel >= TIKI_MAX_BONES) {
                continue;
            }

            const skelBoneCache_t *bone = &bones[channel];
            const float weight = weights[w].boneWeight;
            const float px = weights[w].offset[0] * bone->matrix[0][0] + weights[w].offset[1] * bone->matrix[1][0] + weights[w].offset[2] * bone->matrix[2][0] + bone->offset[0];
            const float py = weights[w].offset[0] * bone->matrix[0][1] + weights[w].offset[1] * bone->matrix[1][1] + weights[w].offset[2] * bone->matrix[2][1] + bone->offset[1];
            const float pz = weights[w].offset[0] * bone->matrix[0][2] + weights[w].offset[1] * bone->matrix[1][2] + weights[w].offset[2] * bone->matrix[2][2] + bone->offset[2];
            local[0] += px * weight;
            local[1] += py * weight;
            local[2] += pz * weight;

            normal[0] += (vertex->normal[0] * bone->matrix[0][0] + vertex->normal[1] * bone->matrix[1][0] + vertex->normal[2] * bone->matrix[2][0]) * weight;
            normal[1] += (vertex->normal[0] * bone->matrix[0][1] + vertex->normal[1] * bone->matrix[1][1] + vertex->normal[2] * bone->matrix[2][1]) * weight;
            normal[2] += (vertex->normal[0] * bone->matrix[0][2] + vertex->normal[1] * bone->matrix[1][2] + vertex->normal[2] * bone->matrix[2][2]) * weight;
        }

        vec3_t world;
        DX12_DynamicTransformPoint(ent, tiki, local, world);
        vec3_t worldNormal = {};
        const qboolean normalValid = DX12_DynamicTransformNormal(ent, normal, worldNormal);

        dx12_vertex_t &out = verts[(size_t)baseVertex + (size_t)i];
        out.x = world[0];
        out.y = world[1];
        out.z = world[2];
        out.w = 1.0f;
        out.u = vertex->texCoords[0];
        out.v = vertex->texCoords[1];
        out.r = vertexColor[0];
        out.g = vertexColor[1];
        out.b = vertexColor[2];
        out.a = vertexColor[3];
        out.wx = world[0];
        out.wy = world[1];
        out.wz = world[2];
        out.worldValid = 3.0f;
        out.nx = worldNormal[0];
        out.ny = worldNormal[1];
        out.nz = worldNormal[2];
        out.normalValid = normalValid ? 1.0f : 0.0f;

        vertex = (const skeletorVertex_t *)((const byte *)vertex + sizeof(skeletorVertex_t) + (size_t)vertex->numMorphs * sizeof(skeletorMorph_t) + (size_t)vertex->numWeights * sizeof(skelWeight_t));
    }
}

static qhandle_t DX12_DynamicSurfaceShader(const refEntity_t *ent, const dtikisurface_t *surface, int surfaceFlags)
{
    if (!ent || !surface) {
        return dx12_whiteMaterial;
    }

    if (ent->customShader && !(ent->renderfx & RF_CUSTOMSHADERPASS)) {
        return ent->customShader;
    }

    int shaderNum = ent->skinNum + (surfaceFlags & TIKI_SURF_SKIN3);
    if (shaderNum < 0 || shaderNum >= surface->numskins || shaderNum >= MAX_TIKI_SHADER) {
        shaderNum = 0;
    }

    qhandle_t hShader = surface->hShader[shaderNum] ? (qhandle_t)surface->hShader[shaderNum] : dx12_whiteMaterial;
    if (ent->customSkin > 0) {
        hShader = DX12_SkinShaderForSurface(ent->customSkin, surface->name, hShader);
    }
    return hShader;
}

static qboolean DX12_CanGpuSkinMaterialPass(qhandle_t hShader, qboolean translucentPass);

static qhandle_t DX12_TikiSurfaceShaderAt(const dtikisurface_t *surface, int shaderNum)
{
    if (!surface || surface->numskins <= 0) {
        return dx12_whiteMaterial;
    }
    if (shaderNum < 0 || shaderNum >= surface->numskins || shaderNum >= MAX_TIKI_SHADER) {
        shaderNum = 0;
    }
    return surface->hShader[shaderNum] ? (qhandle_t)surface->hShader[shaderNum] : dx12_whiteMaterial;
}

static void DX12_AddTikiSurfaceShaderPass(qhandle_t hShader, qhandle_t *outShaders, int *outCount)
{
    if (!outShaders || !outCount || *outCount >= DX12_MAX_TIKI_SURFACE_PASSES) {
        return;
    }
    if (!hShader) {
        hShader = dx12_whiteMaterial;
    }
    for (int i = 0; i < *outCount; i++) {
        if (outShaders[i] == hShader) {
            return;
        }
    }
    outShaders[(*outCount)++] = hShader;
}

static int DX12_DynamicSurfaceShaderPasses(const refEntity_t *ent, const dtikisurface_t *surface, int surfaceFlags, qhandle_t *outShaders)
{
    int count = 0;
    if (!outShaders) {
        return 0;
    }
    for (int i = 0; i < DX12_MAX_TIKI_SURFACE_PASSES; i++) {
        outShaders[i] = 0;
    }
    if (!ent || !surface) {
        DX12_AddTikiSurfaceShaderPass(dx12_whiteMaterial, outShaders, &count);
        return count;
    }

    if ((surfaceFlags & TIKI_SURF_CROSSFADE) && surface->numskins > 1) {
        int shaderNum = ent->skinNum + (surfaceFlags & TIKI_SURF_SKIN2);
        if (shaderNum < 0 || shaderNum >= surface->numskins || shaderNum >= MAX_TIKI_SHADER) {
            shaderNum = 0;
        }
        DX12_AddTikiSurfaceShaderPass(DX12_TikiSurfaceShaderAt(surface, shaderNum), outShaders, &count);
        if (shaderNum + 1 < surface->numskins && shaderNum + 1 < MAX_TIKI_SHADER) {
            DX12_AddTikiSurfaceShaderPass(DX12_TikiSurfaceShaderAt(surface, shaderNum + 1), outShaders, &count);
        }
        return count;
    }

    if (ent->customShader && !(ent->renderfx & RF_CUSTOMSHADERPASS)) {
        DX12_AddTikiSurfaceShaderPass(ent->customShader, outShaders, &count);
        return count;
    }

    DX12_AddTikiSurfaceShaderPass(DX12_DynamicSurfaceShader(ent, surface, surfaceFlags), outShaders, &count);
    return count;
}

static qboolean DX12_MaterialPassListHasPass(const qhandle_t *shaders, int shaderCount, qboolean translucentPass)
{
    for (int i = 0; i < shaderCount; i++) {
        if (shaders[i] && DX12_MaterialHasPass(shaders[i], translucentPass)) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DX12_CanGpuSkinMaterialPassList(const qhandle_t *shaders, int shaderCount, qboolean translucentPass)
{
    for (int i = 0; i < shaderCount; i++) {
        if (shaders[i] && DX12_MaterialHasPass(shaders[i], translucentPass) &&
            !DX12_CanGpuSkinMaterialPass(shaders[i], translucentPass)) {
            return qfalse;
        }
    }
    return qtrue;
}

static qboolean DX12_ModelMaterialPassListShouldForceNoCull(const qhandle_t *shaders, int shaderCount)
{
    for (int i = 0; i < shaderCount; i++) {
        if (shaders[i] && DX12_ModelMaterialShouldForceNoCull(shaders[i])) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DX12_DynamicTikiHasDrawablePass(const refEntity_t *ent, dtiki_t *tiki, qboolean translucentPass)
{
    if (!ent || !tiki || !tiki->surfaces || tiki->numMeshes <= 0) {
        return qfalse;
    }

    dtikisurface_t *tikiSurface = tiki->surfaces;
    int surfaceIndex = 0;
    for (int mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t *skel = ri.TIKI_GetSkel ? ri.TIKI_GetSkel(tiki->mesh[mesh]) : NULL;
        if (!skel) {
            continue;
        }

        const skelSurfaceGame_t *surface = skel->pSurfaces;
        for (int surfIndex = 0; surfIndex < skel->numSurfaces && surface && tikiSurface; surfIndex++, surface = surface->pNext, tikiSurface++, surfaceIndex++) {
            const int surfaceFlags = surfaceIndex < MAX_MODEL_SURFACES ? ent->surfaces[surfaceIndex] : 0;
            if ((surfaceFlags & TIKI_SURF_NODRAW) || surface->numVerts <= 0 || surface->numTriangles <= 0) {
                continue;
            }

            qhandle_t shaderPasses[DX12_MAX_TIKI_SURFACE_PASSES] = {};
            const int shaderPassCount = DX12_DynamicSurfaceShaderPasses(ent, tikiSurface, surfaceFlags, shaderPasses);
            if (DX12_MaterialPassListHasPass(shaderPasses, shaderPassCount, translucentPass)) {
                return qtrue;
            }
            if (ent->customShader && (ent->renderfx & RF_CUSTOMSHADERPASS) &&
                DX12_MaterialHasPass(ent->customShader, translucentPass)) {
                return qtrue;
            }
        }
    }

    return qfalse;
}

static qboolean DX12_CanGpuSkinDynamicSurface(qhandle_t hShader)
{
    return (DX12_GpuSkinningEnabled() && DX12_MaterialSupportsGpuSkinning(hShader) && DX12_SkinnedWorldPsoForMaterial(hShader, DX12_MaterialUsesTranslucentPass(hShader))) ? qtrue : qfalse;
}

static qboolean DX12_CanGpuSkinMaterialPass(qhandle_t hShader, qboolean translucentPass)
{
    if (DX12_MaterialUsesTranslucentPass(hShader) == translucentPass && !DX12_CanGpuSkinDynamicSurface(hShader)) {
        return qfalse;
    }

    const int layerCount = DX12_MaterialLayerCount(hShader);
    for (int i = 0; i < layerCount; i++) {
        const qhandle_t layer = DX12_MaterialLayerHandle(hShader, i);
        if (layer && DX12_MaterialUsesTranslucentPass(layer) == translucentPass && !DX12_CanGpuSkinDynamicSurface(layer)) {
            return qfalse;
        }
    }
    return qtrue;
}

static qboolean DX12_EnsureGpuSkinPalette(
    const refEntity_t *ent,
    dtiki_t *tiki,
    const skelBoneCache_t *bones,
    dx12_dynamic_bone_cache_entry_t *boneCache)
{
    if (!ent || !tiki || !bones || !boneCache) {
        return qfalse;
    }
    if (boneCache->skinPaletteGpuAddress) {
        return qtrue;
    }
    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return qfalse;
    }

    UINT paletteOffset = 0;
    byte *paletteMapped = NULL;
    if (!DX12_AllocateFrameUpload((UINT)sizeof(dx12_skin_bone_palette_t), 256u, &paletteOffset, &paletteMapped)) {
        return qfalse;
    }

    dx12_skin_bone_palette_t palette;
    DX12_BuildGpuSkinPalette(ent, tiki, bones, &palette);
    memcpy(paletteMapped, &palette, sizeof(palette));
    boneCache->skinPaletteGpuAddress = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + paletteOffset;
    return qtrue;
}

static qboolean DX12_UploadGpuSkinnedSurface(
    dtiki_t *tiki,
    const skelHeaderGame_t *skel,
    const skelSurfaceGame_t *surface,
    int meshIndex,
    int renderCount,
    const float color[4],
    D3D12_GPU_VIRTUAL_ADDRESS paletteGpuAddress,
    dx12_gpu_skin_surface_upload_t *upload)
{
    if (!tiki || !skel || !surface || !surface->pVerts || !paletteGpuAddress || !upload || renderCount <= 0) {
        return qfalse;
    }
    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return qfalse;
    }

    DX12_BuildDynamicSurfaceIndexScratch(surface, renderCount);
    const std::vector<UINT> &indexes = dx12_dynamicIndexScratch;
    if (indexes.empty()) {
        return qfalse;
    }

    UINT vertexOffset = 0;
    UINT indexOffset = 0;
    byte *vertexMapped = NULL;
    byte *indexMapped = NULL;

    if (!DX12_AllocateFrameUpload((UINT)((size_t)renderCount * sizeof(dx12_skinned_vertex_t)), 16u, &vertexOffset, &vertexMapped)) {
        return qfalse;
    }
    if (!DX12_AllocateFrameUpload((UINT)(indexes.size() * sizeof(UINT)), 4u, &indexOffset, &indexMapped)) {
        return qfalse;
    }

    dx12_skinned_vertex_t *dstVerts = (dx12_skinned_vertex_t *)vertexMapped;
    const skeletorVertex_t *vertex = surface->pVerts;
    for (int i = 0; i < renderCount; i++) {
        DX12_FillGpuSkinnedVertex(&dstVerts[i], tiki, skel, meshIndex, vertex, color);
        vertex = DX12_NextSkeletorVertex(vertex);
        if (!vertex && i + 1 < renderCount) {
            return qfalse;
        }
    }
    memcpy(indexMapped, indexes.data(), indexes.size() * sizeof(UINT));

    upload->vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + vertexOffset;
    upload->vbv.SizeInBytes = (UINT)((size_t)renderCount * sizeof(dx12_skinned_vertex_t));
    upload->vbv.StrideInBytes = sizeof(dx12_skinned_vertex_t);
    upload->ibv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + indexOffset;
    upload->ibv.SizeInBytes = (UINT)(indexes.size() * sizeof(UINT));
    upload->ibv.Format = DXGI_FORMAT_R32_UINT;
    upload->paletteGpuAddress = paletteGpuAddress;
    upload->numIndexes = (int)indexes.size();
    upload->inputIndexes = surface->numTriangles * 3;
    return qtrue;
}

static qboolean DX12_DrawGpuSkinnedSurface(
    const refdef_t *fd,
    qhandle_t hShader,
    const dx12_gpu_skin_surface_upload_t *upload,
    qboolean translucentPass,
    qboolean forceNoCull,
    const dx12_surface_picker_desc_t *pickerBase)
{
    if (!fd || !upload || upload->numIndexes <= 0 || !dx12.commandList) {
        return qfalse;
    }

    const qboolean translucent = DX12_MaterialUsesTranslucentPass(hShader);
    if (translucent != translucentPass) {
        return qfalse;
    }

    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    ID3D12PipelineState *pso = DX12_SkinnedWorldPsoForMaterialEx(hShader, translucent, forceNoCull);
    if (!material || !pso) {
        return qfalse;
    }

    dx12.commandList->SetPipelineState(pso);
    DX12_SetWorldViewConstants(fd);
    DX12_BindLightingResources();
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &upload->vbv);
    dx12.commandList->IASetIndexBuffer(&upload->ibv);
    DX12_BindMaterial(hShader);
    dx12.commandList->SetGraphicsRootConstantBufferView(DX12_SKIN_ROOT_PARAMETER, upload->paletteGpuAddress);

    qboolean pickerHighlight = qfalse;
    if (DX12_SurfacePickerWantsDraws()) {
        dx12_surface_picker_desc_t pickerDesc = pickerBase ? *pickerBase : dx12_surface_picker_desc_t();
        pickerDesc.category = pickerDesc.category ? pickerDesc.category : "dynamic-model";
        pickerDesc.pass = translucentPass ? "translucent" : "opaque";
        pickerDesc.source = "DX12_DrawGpuSkinnedSurface";
        pickerDesc.hShader = hShader;
        pickerDesc.numIndexes = upload->numIndexes;
        pickerDesc.numVerts = upload->inputIndexes;
        pickerDesc.indexed = qtrue;
        pickerDesc.depthTest = qtrue;
        pickerDesc.translucentPass = translucentPass;
        pickerDesc.forceNoCull = forceNoCull;
        pickerDesc.gpuSkinned = qtrue;
        const int pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
        pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
    }

    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qtrue);
    }
    dx12.commandList->DrawIndexedInstanced((UINT)upload->numIndexes, 1, 0, 0, 0);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qfalse);
    }

    dx12_stats.worldInputTris += upload->inputIndexes / 3;
    dx12_stats.worldDrawnTris += upload->numIndexes / 3;
    dx12_stats.dynamicGpuSkinSurfaces++;
    DX12_RecordDrawCall(qtrue, upload->numIndexes);
    return qtrue;
}

static qboolean DX12_DrawGpuSkinnedSurfaceShadow(const dx12_gpu_skin_surface_upload_t *upload)
{
    if (!upload || upload->numIndexes <= 0 || !dx12.commandList || !dx12.skinnedShadowDepthPso) {
        return qfalse;
    }

    dx12.commandList->SetPipelineState(dx12.skinnedShadowDepthPso.Get());
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &upload->vbv);
    dx12.commandList->IASetIndexBuffer(&upload->ibv);
    dx12.commandList->SetGraphicsRootConstantBufferView(DX12_SKIN_ROOT_PARAMETER, upload->paletteGpuAddress);
    dx12.commandList->DrawIndexedInstanced((UINT)upload->numIndexes, 1, 0, 0, 0);
    dx12_stats.dynamicGpuSkinSurfaces++;
    return qtrue;
}

static void DX12_DrawDynamicSurface(
    const refdef_t *fd,
    qhandle_t hShader,
    const std::vector<dx12_vertex_t> &surfaceVerts,
    const skelSurfaceGame_t *surface,
    int renderCount,
    qboolean translucentPass,
    qboolean forceNoCull,
    const dx12_surface_picker_desc_t *pickerBase)
{
    if (!fd || !surface || surfaceVerts.empty() || surface->numTriangles <= 0 || !surface->pTriangles || !dx12.initialized) {
        return;
    }

    const qboolean translucent = DX12_MaterialUsesTranslucentPass(hShader);
    if (translucent != translucentPass) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material) {
        return;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return;
    }

    DX12_BuildDynamicSurfaceIndexScratch(surface, renderCount);
    const std::vector<UINT> &indexes = dx12_dynamicIndexScratch;
    if (indexes.empty()) {
        return;
    }

    const UINT bytesNeeded = (UINT)(indexes.size() * sizeof(dx12_vertex_t));
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        return;
    }

    dx12_vertex_t *dstVerts = (dx12_vertex_t *)(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset);
    int outVerts = 0;

    auto copyVertex = [&](UINT index) {
        if ((size_t)index >= surfaceVerts.size()) {
            return;
        }
        dx12_vertex_t &dst = dstVerts[outVerts++];
        dst = surfaceVerts[(size_t)index];
        dst.a *= material->alphaScale;
        if (dst.worldValid == 0.0f) {
            dst.wx = dst.x;
            dst.wy = dst.y;
            dst.wz = dst.z;
            dst.worldValid = 1.0f;
        }
    };

    for (size_t i = 0; i < indexes.size(); i++) {
        copyVertex(indexes[i]);
    }

    if (outVerts < 3) {
        return;
    }

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = (UINT)sizeof(dx12_vertex_t) * (UINT)outVerts;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);

    dx12.commandList->SetPipelineState(DX12_WorldPsoForMaterialEx(hShader, translucent, forceNoCull));
    DX12_SetWorldViewConstants(fd);
    DX12_BindLightingResources();
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    DX12_BindMaterial(hShader);

    qboolean pickerHighlight = qfalse;
    if (DX12_SurfacePickerWantsDraws()) {
        dx12_surface_picker_desc_t pickerDesc = pickerBase ? *pickerBase : dx12_surface_picker_desc_t();
        pickerDesc.category = pickerDesc.category ? pickerDesc.category : "dynamic-model";
        pickerDesc.pass = translucentPass ? "translucent" : "opaque";
        pickerDesc.source = "DX12_DrawDynamicSurface";
        pickerDesc.hShader = hShader;
        pickerDesc.numVerts = outVerts;
        pickerDesc.depthTest = qtrue;
        pickerDesc.translucentPass = translucentPass;
        pickerDesc.forceNoCull = forceNoCull;
        pickerDesc.gpuSkinned = qfalse;
        const int pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
        pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
    }

    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qtrue);
    }
    dx12.commandList->DrawInstanced((UINT)outVerts, 1, 0, 0);
    if (pickerHighlight) {
        DX12_SurfacePickerSetOverride(qfalse);
    }

    dx12_stats.worldInputTris += surface->numTriangles;
    dx12_stats.worldDrawnTris += outVerts / 3;
    dx12_stats.dynamicCpuSkinSurfaces++;
    DX12_RecordDrawCall(qtrue, outVerts);
    dx12.vertexOffset += vbv.SizeInBytes;
}

static void DX12_DrawDynamicSurfaceShadow(const std::vector<dx12_vertex_t> &surfaceVerts, const skelSurfaceGame_t *surface, int renderCount)
{
    if (!surface || surfaceVerts.empty() || surface->numTriangles <= 0 || !surface->pTriangles || !dx12.frameOpen || !dx12.commandList || !dx12.vertexMapped[dx12.frameIndex]) {
        return;
    }

    DX12_BuildDynamicSurfaceIndexScratch(surface, renderCount);
    const std::vector<UINT> &indexes = dx12_dynamicIndexScratch;
    if (indexes.empty()) {
        return;
    }

    const UINT bytesNeeded = (UINT)(indexes.size() * sizeof(dx12_vertex_t));
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        return;
    }

    dx12_vertex_t *dstVerts = (dx12_vertex_t *)(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset);
    int outVerts = 0;
    for (size_t i = 0; i < indexes.size(); i++) {
        const UINT index = indexes[i];
        if ((size_t)index >= surfaceVerts.size()) {
            continue;
        }
        dstVerts[outVerts++] = surfaceVerts[(size_t)index];
    }

    if (outVerts < 3) {
        return;
    }

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = (UINT)sizeof(dx12_vertex_t) * (UINT)outVerts;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);

    if (dx12.shadowDepthPso) {
        dx12.commandList->SetPipelineState(dx12.shadowDepthPso.Get());
    }
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    dx12.commandList->DrawInstanced((UINT)outVerts, 1, 0, 0);
    dx12.vertexOffset += vbv.SizeInBytes;
}

static qboolean DX12_IsViewModelEntity(const refEntity_t *ent)
{
    return (ent && (ent->renderfx & (RF_FIRST_PERSON | RF_DEPTHHACK))) ? qtrue : qfalse;
}

static qboolean DX12_StringContainsNoCase(const char *text, const char *needle)
{
    if (!text || !needle || !needle[0]) {
        return qfalse;
    }

    const size_t needleLen = strlen(needle);
    for (const char *p = text; *p; p++) {
        if (_strnicmp(p, needle, needleLen) == 0) {
            return qtrue;
        }
    }
    return qfalse;
}

static qboolean DX12_TikiIsCharacter(const dtiki_t *tiki)
{
    if (!tiki) {
        return qfalse;
    }
    if (tiki->a && tiki->a->bIsCharacter) {
        return qtrue;
    }

    const char *names[] = {
        tiki->name,
        tiki->a ? tiki->a->name : NULL
    };
    static const char *characterHints[] = {
        "models/human",
        "human/",
        "player",
        "soldier",
        "german",
        "axis",
        "allied",
        "ranger",
        "wehrmacht",
        "wehrmact",
        "panzer",
        "pilot"
    };

    for (size_t nameIndex = 0; nameIndex < sizeof(names) / sizeof(names[0]); nameIndex++) {
        for (size_t hintIndex = 0; hintIndex < sizeof(characterHints) / sizeof(characterHints[0]); hintIndex++) {
            if (DX12_StringContainsNoCase(names[nameIndex], characterHints[hintIndex])) {
                return qtrue;
            }
        }
    }

    return qfalse;
}

static float DX12_DynamicEntityLodMetric(const refdef_t *fd, const refEntity_t *ent, const dtiki_t *tiki)
{
    if (!fd || !ent) {
        return 1.0f;
    }

    const float entityScale = ent->scale != 0.0f ? ent->scale : 1.0f;
    const float radius = (tiki && tiki->radius > 0.0f) ? tiki->radius : 92.0f;
    return DX12_CalcLodMetric(fd, ent->origin, radius / entityScale);
}

static float DX12_DynamicEntityDistance(const refdef_t *fd, const refEntity_t *ent)
{
    if (!fd || !ent) {
        return 0.0f;
    }

    vec3_t delta;
    VectorSubtract(ent->origin, fd->vieworg, delta);
    return sqrtf(DotProduct(delta, delta));
}

static float DX12_DynamicEntityCullRadius(const refEntity_t *ent, const dtiki_t *tiki)
{
    const float entityScale = ent && ent->scale != 0.0f ? ent->scale : 1.0f;
    const float radius = (tiki && tiki->radius > 0.0f) ? tiki->radius : 96.0f;
    return radius * fabsf(entityScale) + 32.0f;
}

static qboolean DX12_DynamicEntityCulled(const refdef_t *fd, const refEntity_t *ent, const dtiki_t *tiki, qboolean viewModelPass)
{
    DX12_EnsureModelLodCvars();
    if (viewModelPass || !r_dx12DynamicModelCull || !r_dx12DynamicModelCull->integer) {
        return qfalse;
    }

    return DX12_BoundingSphereCulled(fd, ent->origin, DX12_DynamicEntityCullRadius(ent, tiki)) ? qtrue : qfalse;
}

static qboolean DX12_DynamicEntityUsesLod(const refEntity_t *ent, const dtiki_t *tiki, qboolean viewModelPass, qboolean isCharacter)
{
    if (viewModelPass || !DX12_DynamicModelLodEnabled() || (ent && (ent->renderfx & RF_FORCENOLOD))) {
        return qfalse;
    }
    if (isCharacter && !DX12_CharacterModelLodEnabled()) {
        return qfalse;
    }
    return qtrue;
}

static qboolean DX12_FillTikiLightcasterFromShader(qhandle_t hShader, dx12_tiki_lightcaster_cache_t *out)
{
    if (!out || !hShader) {
        return qfalse;
    }

    dx12_material_t *material = DX12_MaterialForHandle(hShader);
    if (!material || !material->name[0]) {
        return qfalse;
    }

    float radius = 0.0f;
    float intensity = 0.0f;
    vec3_t color;
    if (!DX12_TextureLightInfoForName(material->name, &radius, color, &intensity)) {
        return qfalse;
    }

    out->hShader = hShader;
    VectorCopy(color, out->color);
    out->radius = radius;
    out->intensity = intensity;
    out->projection = 0.0f;
    out->bloom = 0.0f;
    DX12_TextureLightStyleForName(material->name, &out->projection, &out->bloom);
    out->hasLight = qtrue;
    return qtrue;
}

static qboolean DX12_FillTikiLightcasterFromShaderPasses(
    const refEntity_t *ent,
    const dtikisurface_t *surface,
    int surfaceFlags,
    dx12_tiki_lightcaster_cache_t *out)
{
    qhandle_t shaderPasses[DX12_MAX_TIKI_SURFACE_PASSES] = {};
    const int shaderPassCount = DX12_DynamicSurfaceShaderPasses(ent, surface, surfaceFlags, shaderPasses);
    for (int i = 0; i < shaderPassCount; i++) {
        if (DX12_FillTikiLightcasterFromShader(shaderPasses[i], out)) {
            return qtrue;
        }
    }
    return qfalse;
}

static const dx12_tiki_lightcaster_cache_t *DX12_LightcasterForTiki(dtiki_t *tiki)
{
    if (!tiki) {
        return NULL;
    }

    for (size_t i = 0; i < dx12_tikiLightcasterCache.size(); i++) {
        if (dx12_tikiLightcasterCache[i].tiki == tiki) {
            return &dx12_tikiLightcasterCache[i];
        }
    }

    if (dx12_tikiLightcasterCache.size() >= 1024u) {
        dx12_tikiLightcasterCache.clear();
    }

    dx12_tiki_lightcaster_cache_t entry = {};
    entry.tiki = tiki;

    if (tiki->surfaces && tiki->num_surfaces > 0) {
        DX12_RegisterTikiShaders(tiki);
        for (int surfaceIndex = 0; surfaceIndex < tiki->num_surfaces && !entry.hasLight; surfaceIndex++) {
            const dtikisurface_t *surface = &tiki->surfaces[surfaceIndex];
            const int skinCount = Q_min(surface->numskins, MAX_TIKI_SHADER);
            for (int skin = 0; skin < skinCount; skin++) {
                if (DX12_FillTikiLightcasterFromShader((qhandle_t)surface->hShader[skin], &entry)) {
                    entry.surfaceIndex = surfaceIndex;
                    break;
                }
            }
        }
    }

    dx12_tikiLightcasterCache.push_back(entry);
    return &dx12_tikiLightcasterCache.back();
}

static void DX12_AddDynamicTikiLightcaster(const refdef_t *fd, const refEntity_t *ent, int *added, int maxLights, float maxDistance)
{
    if (!fd || !ent || !added || *added >= maxLights || maxLights <= 0 || ent->reType != RT_MODEL || (ent->renderfx & (RF_DONTDRAW | RF_FIRST_PERSON | RF_DEPTHHACK | RF_THIRD_PERSON))) {
        return;
    }

    dtiki_t *tiki = ent->tiki;
    if (!tiki) {
        const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
        tiki = model ? model->tiki : NULL;
    }
    if (!tiki || !tiki->surfaces || tiki->numMeshes <= 0 || DX12_DynamicEntityCulled(fd, ent, tiki, qfalse)) {
        return;
    }

    if (maxDistance > 1.0f) {
        const float distance = DX12_DynamicEntityDistance(fd, ent);
        const float cullRadius = DX12_DynamicEntityCullRadius(ent, tiki);
        if (distance - cullRadius > maxDistance) {
            return;
        }
    }

    dx12_tiki_lightcaster_cache_t customInfo = {};
    dx12_tiki_lightcaster_cache_t resolvedInfo = {};
    const dx12_tiki_lightcaster_cache_t *info = NULL;
    if (ent->customShader && !(ent->renderfx & RF_CUSTOMSHADERPASS) && DX12_FillTikiLightcasterFromShader(ent->customShader, &customInfo)) {
        info = &customInfo;
    } else {
        info = DX12_LightcasterForTiki(tiki);
        if (info && info->hasLight && info->surfaceIndex >= 0 && info->surfaceIndex < tiki->num_surfaces) {
            const int surfaceFlags = info->surfaceIndex < MAX_MODEL_SURFACES ? ent->surfaces[info->surfaceIndex] : 0;
            if (surfaceFlags & TIKI_SURF_NODRAW) {
                return;
            }
            if (!DX12_FillTikiLightcasterFromShaderPasses(ent, &tiki->surfaces[info->surfaceIndex], surfaceFlags, &resolvedInfo)) {
                return;
            }
            info = &resolvedInfo;
        }
    }
    if (!info || !info->hasLight) {
        return;
    }

    vec3_t normal;
    if (DX12_EntityAxisValid(ent)) {
        VectorCopy(ent->axis[0], normal);
    } else {
        VectorSet(normal, 0.0f, 0.0f, 1.0f);
    }
    if (VectorNormalize(normal) <= 0.0001f) {
        VectorSet(normal, 0.0f, 0.0f, 1.0f);
    }

    vec3_t origin;
    VectorCopy(ent->origin, origin);
    const float lightRadius = DX12_StaticClampFloat(info->radius, 96.0f, 1200.0f);
    const float offset = DX12_StaticClampFloat(Q_min(lightRadius * 0.045f, 32.0f), 8.0f, 44.0f);
    VectorMA(origin, offset, normal, origin);

    DX12_AddDynamicLightEx(
        origin,
        lightRadius,
        info->color[0] * info->intensity,
        info->color[1] * info->intensity,
        info->color[2] * info->intensity,
        0,
        qfalse,
        normal,
        info->projection,
        info->bloom);
    (*added)++;
}

static void DX12_AddDynamicTikiLightcasterCallback(const refEntity_t *ent, void *userData)
{
    dx12_model_lightcaster_context_t *context = (dx12_model_lightcaster_context_t *)userData;
    if (!context) {
        return;
    }
    if (context->added >= context->maxLights) {
        return;
    }
    DX12_AddDynamicTikiLightcaster(context->fd, ent, &context->added, context->maxLights, context->maxDistance);
}

void DX12_AddModelLightcastersToScene(const refdef_t *fd)
{
    DX12_EnsureModelLodCvars();
    if (!fd || (r_dx12ModelLightcasters && !r_dx12ModelLightcasters->integer)) {
        return;
    }

    dx12_model_lightcaster_context_t context = {};
    context.fd = fd;
    context.maxLights = (int)DX12_ClampedCvarValue(r_dx12ModelLightcasterMax, 8.0f, 0.0f, 16.0f);
    context.maxDistance = DX12_ClampedCvarValue(r_dx12ModelLightcasterDistance, 2400.0f, 256.0f, 8192.0f);
    if (context.maxLights <= 0) {
        return;
    }

    DX12_ForEachSceneEntity(DX12_AddDynamicTikiLightcasterCallback, &context);
}

static int DX12_CharacterLodRenderCount(
    const refdef_t *fd,
    const refEntity_t *ent,
    const skelHeaderGame_t *skel,
    const skelSurfaceGame_t *surface,
    float lodMetric)
{
    if (!surface) {
        return 0;
    }

    DX12_EnsureModelLodCvars();
    const int mode = r_dx12CharacterLodMode ? r_dx12CharacterLodMode->integer : 1;
    if (mode <= 0) {
        return surface->numVerts;
    }

    const float start = DX12_ClampedCvarValue(r_dx12CharacterLodStart, 768.0f, 128.0f, 8192.0f);
    if (DX12_DynamicEntityDistance(fd, ent) < start) {
        return surface->numVerts;
    }

    int renderCount = DX12_LodRenderCountForMetric(skel, surface, lodMetric, ent ? ent->renderfx : 0);
    if (mode == 1) {
        const float minVerts = DX12_ClampedCvarValue(r_dx12CharacterLodMinVerts, 0.70f, 0.35f, 1.0f);
        const int minRenderCount = (int)ceilf((float)surface->numVerts * minVerts);
        if (renderCount < minRenderCount) {
            renderCount = minRenderCount;
        }
    }
    if (renderCount > surface->numVerts) {
        renderCount = surface->numVerts;
    }
    return renderCount;
}

static void DX12_RenderDynamicTikiEntity(const refdef_t *fd, const refEntity_t *ent, qboolean translucentPass, qboolean viewModelPass)
{
    if (!fd || !ent || ent->reType != RT_MODEL || (ent->renderfx & RF_DONTDRAW)) {
        return;
    }
    if (!viewModelPass && (ent->renderfx & RF_THIRD_PERSON)) {
        return;
    }
    if (DX12_IsViewModelEntity(ent) != viewModelPass) {
        return;
    }

    dtiki_t *tiki = ent->tiki;
    if (!tiki) {
        const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
        tiki = model ? model->tiki : NULL;
    }
    if (!tiki || !tiki->surfaces || tiki->numMeshes <= 0) {
        return;
    }
    if (DX12_DynamicEntityCulled(fd, ent, tiki, viewModelPass)) {
        return;
    }

    DX12_RegisterTikiShaders(tiki);
    if (!DX12_DynamicTikiHasDrawablePass(ent, tiki, translucentPass)) {
        return;
    }

    dx12_dynamic_bone_cache_entry_t *boneCache = DX12_GetDynamicEntityBoneCache(ent, tiki);
    if (!boneCache) {
        return;
    }
    const skelBoneCache_t *bones = boneCache->bones;

    float entityColor[4];
    DX12_DynamicEntityBaseColor(ent, entityColor);
    DX12_ApplyDynamicEntityLighting(fd, ent, viewModelPass, entityColor);
    const qboolean isCharacter = DX12_TikiIsCharacter(tiki);
    const qboolean useLod = DX12_DynamicEntityUsesLod(ent, tiki, viewModelPass, isCharacter);
    const qboolean forceEntityNoCull = viewModelPass ? qtrue : qfalse;
    const float lodMetric = DX12_DynamicEntityLodMetric(fd, ent, tiki);
    dtikisurface_t *tikiSurface = tiki->surfaces;
    int surfaceIndex = 0;
    for (int mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t *skel = ri.TIKI_GetSkel ? ri.TIKI_GetSkel(tiki->mesh[mesh]) : NULL;
        if (!skel) {
            continue;
        }

        const skelSurfaceGame_t *surface = skel->pSurfaces;
        for (int surfIndex = 0; surfIndex < skel->numSurfaces && surface && tikiSurface; surfIndex++, surface = surface->pNext, tikiSurface++, surfaceIndex++) {
            const int surfaceFlags = surfaceIndex < MAX_MODEL_SURFACES ? ent->surfaces[surfaceIndex] : 0;
            if (surfaceFlags & TIKI_SURF_NODRAW) {
                continue;
            }
            if (surface->numVerts <= 0 || surface->numTriangles <= 0) {
                continue;
            }

            qhandle_t shaderPasses[DX12_MAX_TIKI_SURFACE_PASSES] = {};
            const int shaderPassCount = DX12_DynamicSurfaceShaderPasses(ent, tikiSurface, surfaceFlags, shaderPasses);
            const qboolean drawModelPass = DX12_MaterialPassListHasPass(shaderPasses, shaderPassCount, translucentPass);
            const qboolean drawCustom =
                (ent->customShader && (ent->renderfx & RF_CUSTOMSHADERPASS) &&
                 DX12_MaterialHasPass(ent->customShader, translucentPass)) ? qtrue : qfalse;
            if (!drawModelPass && !drawCustom) {
                continue;
            }
            const qboolean forceSurfaceNoCull = (forceEntityNoCull ||
                DX12_ModelMaterialPassListShouldForceNoCull(shaderPasses, shaderPassCount) ||
                (drawCustom && DX12_ModelMaterialShouldForceNoCull(ent->customShader))) ? qtrue : qfalse;

            int renderCount = surface->numVerts;
            if (useLod) {
                if (isCharacter) {
                    renderCount = DX12_CharacterLodRenderCount(fd, ent, skel, surface, lodMetric);
                } else {
                    renderCount = DX12_LodRenderCountForMetric(skel, surface, lodMetric, ent->renderfx);
                }
            }
            if (renderCount <= 0) {
                continue;
            }

            dx12_surface_picker_desc_t pickerBase;
            pickerBase.category = viewModelPass ? "viewmodel" : "dynamic-model";
            pickerBase.pass = translucentPass ? "translucent" : "opaque";
            pickerBase.source = "DX12_RenderDynamicTikiEntity";
            pickerBase.modelName = tiki->name ? tiki->name : "";
            pickerBase.surfaceName = (tikiSurface && tikiSurface->name[0]) ? tikiSurface->name : surface->name;
            pickerBase.sourceSurface = surfaceIndex;
            pickerBase.entityNumber = ent->entityNumber;
            pickerBase.skinNum = ent->skinNum;
            pickerBase.depthTest = qtrue;
            pickerBase.translucentPass = translucentPass;
            pickerBase.forceNoCull = forceSurfaceNoCull;
            pickerBase.viewModel = viewModelPass;

            const qboolean canGpuSkinBase = drawModelPass ? DX12_CanGpuSkinMaterialPassList(shaderPasses, shaderPassCount, translucentPass) : qtrue;
            const qboolean canGpuSkinCustom = drawCustom ? DX12_CanGpuSkinMaterialPass(ent->customShader, translucentPass) : qtrue;
            if (canGpuSkinBase && canGpuSkinCustom) {
                dx12_gpu_skin_surface_upload_t upload;
                if (DX12_EnsureGpuSkinPalette(ent, tiki, bones, boneCache) &&
                    DX12_UploadGpuSkinnedSurface(tiki, skel, surface, mesh, renderCount, entityColor, boneCache->skinPaletteGpuAddress, &upload)) {
                    for (int shaderPass = 0; shaderPass < shaderPassCount; shaderPass++) {
                        const qhandle_t hShader = shaderPasses[shaderPass];
                        if (!hShader) {
                            continue;
                        }
                        if (DX12_MaterialUsesTranslucentPass(hShader) == translucentPass) {
                            DX12_DrawGpuSkinnedSurface(fd, hShader, &upload, translucentPass, forceSurfaceNoCull, &pickerBase);
                        }
                        const int layerCount = DX12_MaterialLayerCount(hShader);
                        for (int layer = 0; layer < layerCount; layer++) {
                            const qhandle_t layerShader = DX12_MaterialLayerHandle(hShader, layer);
                            if (layerShader && DX12_MaterialUsesTranslucentPass(layerShader) == translucentPass) {
                                DX12_DrawGpuSkinnedSurface(fd, layerShader, &upload, translucentPass, forceSurfaceNoCull, &pickerBase);
                            }
                        }
                    }
                    if (drawCustom) {
                        if (DX12_MaterialUsesTranslucentPass(ent->customShader) == translucentPass) {
                            DX12_DrawGpuSkinnedSurface(fd, ent->customShader, &upload, translucentPass, forceSurfaceNoCull, &pickerBase);
                        }
                        const int customLayerCount = DX12_MaterialLayerCount(ent->customShader);
                        for (int layer = 0; layer < customLayerCount; layer++) {
                            const qhandle_t layerShader = DX12_MaterialLayerHandle(ent->customShader, layer);
                            if (layerShader && DX12_MaterialUsesTranslucentPass(layerShader) == translucentPass) {
                                DX12_DrawGpuSkinnedSurface(fd, layerShader, &upload, translucentPass, forceSurfaceNoCull, &pickerBase);
                            }
                        }
                    }
                    continue;
                }
            }

            dx12_dynamicSurfaceVertexScratch.clear();
            if (dx12_dynamicSurfaceVertexScratch.capacity() < (size_t)renderCount) {
                dx12_dynamicSurfaceVertexScratch.reserve((size_t)renderCount);
            }
            DX12_DynamicBuildSurfaceVertices(ent, tiki, skel, surface, bones, mesh, renderCount, entityColor, dx12_dynamicSurfaceVertexScratch);
            if (dx12_dynamicSurfaceVertexScratch.empty()) {
                continue;
            }

            for (int shaderPass = 0; shaderPass < shaderPassCount; shaderPass++) {
                const qhandle_t hShader = shaderPasses[shaderPass];
                if (!hShader) {
                    continue;
                }
                if (DX12_MaterialUsesTranslucentPass(hShader) == translucentPass) {
                    DX12_DrawDynamicSurface(fd, hShader, dx12_dynamicSurfaceVertexScratch, surface, renderCount, translucentPass, forceSurfaceNoCull, &pickerBase);
                }
                const int layerCount = DX12_MaterialLayerCount(hShader);
                for (int layer = 0; layer < layerCount; layer++) {
                    const qhandle_t layerShader = DX12_MaterialLayerHandle(hShader, layer);
                    if (layerShader && DX12_MaterialUsesTranslucentPass(layerShader) == translucentPass) {
                        DX12_DrawDynamicSurface(fd, layerShader, dx12_dynamicSurfaceVertexScratch, surface, renderCount, translucentPass, forceSurfaceNoCull, &pickerBase);
                    }
                }
            }

            if (drawCustom) {
                if (DX12_MaterialUsesTranslucentPass(ent->customShader) == translucentPass) {
                    DX12_DrawDynamicSurface(fd, ent->customShader, dx12_dynamicSurfaceVertexScratch, surface, renderCount, translucentPass, forceSurfaceNoCull, &pickerBase);
                }
                const int customLayerCount = DX12_MaterialLayerCount(ent->customShader);
                for (int layer = 0; layer < customLayerCount; layer++) {
                    const qhandle_t layerShader = DX12_MaterialLayerHandle(ent->customShader, layer);
                    if (layerShader && DX12_MaterialUsesTranslucentPass(layerShader) == translucentPass) {
                        DX12_DrawDynamicSurface(fd, layerShader, dx12_dynamicSurfaceVertexScratch, surface, renderCount, translucentPass, forceSurfaceNoCull, &pickerBase);
                    }
                }
            }
        }
    }
}

static void DX12_RenderDynamicTikiEntityCallback(const refEntity_t *ent, void *userData)
{
    dx12_dynamic_model_context_t *context = (dx12_dynamic_model_context_t *)userData;
    if (!context) {
        return;
    }

    DX12_RenderDynamicTikiEntity(context->fd, ent, context->translucentPass, context->viewModelPass);
}

static void DX12_RenderDynamicTikiShadowEntity(const refdef_t *fd, const refEntity_t *ent)
{
    if (!fd || !ent || ent->reType != RT_MODEL || (ent->renderfx & (RF_NOSHADOW | RF_FIRST_PERSON | RF_DEPTHHACK | RF_THIRD_PERSON | RF_SKYENTITY | RF_DONTDRAW | RF_SHADOW_PLANE))) {
        return;
    }

    dtiki_t *tiki = ent->tiki;
    if (!tiki) {
        const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
        tiki = model ? model->tiki : NULL;
    }
    if (!tiki || !tiki->surfaces || tiki->numMeshes <= 0) {
        return;
    }
    if (DX12_ShadowCasterSphereCulled(ent->origin, DX12_DynamicEntityCullRadius(ent, tiki))) {
        return;
    }
    if (DX12_DynamicEntityCulled(fd, ent, tiki, qfalse)) {
        return;
    }

    DX12_RegisterTikiShaders(tiki);
    dx12_dynamic_bone_cache_entry_t *boneCache = DX12_GetDynamicEntityBoneCache(ent, tiki);
    if (!boneCache) {
        return;
    }
    const skelBoneCache_t *bones = boneCache->bones;

    const qboolean isCharacter = DX12_TikiIsCharacter(tiki);
    const qboolean useLod = DX12_DynamicEntityUsesLod(ent, tiki, qfalse, isCharacter);
    const float lodMetric = DX12_DynamicEntityLodMetric(fd, ent, tiki);
    dtikisurface_t *tikiSurface = tiki->surfaces;
    int surfaceIndex = 0;
    for (int mesh = 0; mesh < tiki->numMeshes; mesh++) {
        skelHeaderGame_t *skel = ri.TIKI_GetSkel ? ri.TIKI_GetSkel(tiki->mesh[mesh]) : NULL;
        if (!skel) {
            continue;
        }

        const skelSurfaceGame_t *surface = skel->pSurfaces;
        for (int surfIndex = 0; surfIndex < skel->numSurfaces && surface && tikiSurface; surfIndex++, surface = surface->pNext, tikiSurface++, surfaceIndex++) {
            const int surfaceFlags = surfaceIndex < MAX_MODEL_SURFACES ? ent->surfaces[surfaceIndex] : 0;
            if ((surfaceFlags & TIKI_SURF_NODRAW) || surface->numVerts <= 0 || surface->numTriangles <= 0) {
                continue;
            }

            qhandle_t shaderPasses[DX12_MAX_TIKI_SURFACE_PASSES] = {};
            const int shaderPassCount = DX12_DynamicSurfaceShaderPasses(ent, tikiSurface, surfaceFlags, shaderPasses);
            qboolean baseCasts = qfalse;
            for (int shaderPass = 0; shaderPass < shaderPassCount; shaderPass++) {
                if (shaderPasses[shaderPass] && DX12_ModelMaterialCastsShadow(shaderPasses[shaderPass])) {
                    baseCasts = qtrue;
                    break;
                }
            }
            const qboolean customCasts =
                (ent->customShader && (ent->renderfx & RF_CUSTOMSHADERPASS) && DX12_ModelMaterialCastsShadow(ent->customShader)) ? qtrue : qfalse;
            if (!baseCasts && !customCasts) {
                continue;
            }

            int renderCount = surface->numVerts;
            if (useLod) {
                if (isCharacter) {
                    renderCount = DX12_CharacterLodRenderCount(fd, ent, skel, surface, lodMetric);
                } else {
                    renderCount = DX12_LodRenderCountForMetric(skel, surface, lodMetric, ent->renderfx);
                }
            }
            if (renderCount <= 0) {
                continue;
            }

            const float shadowColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            if (DX12_GpuSkinningEnabled() && dx12.skinnedShadowDepthPso) {
                if (DX12_EnsureGpuSkinPalette(ent, tiki, bones, boneCache)) {
                    dx12_gpu_skin_surface_upload_t *cachedUpload =
                        DX12_FindDynamicShadowSurfaceUpload(ent, surface, mesh, renderCount, boneCache->skinPaletteGpuAddress);
                    if (cachedUpload && DX12_DrawGpuSkinnedSurfaceShadow(cachedUpload)) {
                        continue;
                    }

                    dx12_gpu_skin_surface_upload_t upload = {};
                    if (DX12_UploadGpuSkinnedSurface(tiki, skel, surface, mesh, renderCount, shadowColor, boneCache->skinPaletteGpuAddress, &upload)) {
                        DX12_StoreDynamicShadowSurfaceUpload(ent, surface, mesh, renderCount, boneCache->skinPaletteGpuAddress, &upload);
                        if (DX12_DrawGpuSkinnedSurfaceShadow(&upload)) {
                            continue;
                        }
                    }
                }
            }

            dx12_dynamicSurfaceVertexScratch.clear();
            if (dx12_dynamicSurfaceVertexScratch.capacity() < (size_t)renderCount) {
                dx12_dynamicSurfaceVertexScratch.reserve((size_t)renderCount);
            }
            DX12_DynamicBuildSurfaceVertices(ent, tiki, skel, surface, bones, mesh, renderCount, shadowColor, dx12_dynamicSurfaceVertexScratch);
            DX12_DrawDynamicSurfaceShadow(dx12_dynamicSurfaceVertexScratch, surface, renderCount);
        }
    }
}

static void DX12_RenderDynamicTikiShadowCallback(const refEntity_t *ent, void *userData)
{
    const refdef_t *fd = (const refdef_t *)userData;
    DX12_RenderDynamicTikiShadowEntity(fd, ent);
}

static void DX12_RenderBrushModelEntityCallback(const refEntity_t *ent, void *userData)
{
    dx12_dynamic_model_context_t *context = (dx12_dynamic_model_context_t *)userData;
    if (!context) {
        return;
    }
    if (context->viewModelPass) {
        return;
    }

    DX12_RenderBrushModelEntity(context->fd, ent, context->translucentPass);
}

void DX12_RenderModelShadowCasters(const refdef_t *fd)
{
    if (!fd || !dx12.frameOpen || !dx12.commandList) {
        return;
    }

    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

    if (dx12_staticGpuReady && !dx12_staticBatches.empty()) {
        dx12.commandList->IASetVertexBuffers(0, 1, &dx12_staticVbv);
        dx12.commandList->IASetIndexBuffer(&dx12_staticIbv);
        for (size_t i = 0; i < dx12_staticBatches.size(); i++) {
            DX12_DrawStaticModelShadowBatch(fd, &dx12_staticBatches[i]);
        }
    }

    DX12_EnsureDynamicBoneCacheFrame();
    DX12_ForEachSceneEntity(DX12_RenderDynamicTikiShadowCallback, (void *)fd);
}

void DX12_RenderModelEntities(const refdef_t *fd)
{
    if (!fd) {
        return;
    }

    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen) {
        return;
    }

    DX12_SetWorldViewConstants(fd);
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    DX12_BindLightingResources();
    DX12_EnsureDynamicBoneCacheFrame();

    if (dx12_staticGpuReady && !dx12_staticBatches.empty()) {
        dx12.commandList->IASetVertexBuffers(0, 1, &dx12_staticVbv);
        dx12.commandList->IASetIndexBuffer(&dx12_staticIbv);

        for (size_t i = 0; i < dx12_staticBatches.size(); i++) {
            if (DX12_MaterialHasPass(dx12_staticBatches[i].hShader, qfalse)) {
                DX12_DrawStaticModelBatch(fd, &dx12_staticBatches[i], qfalse);
            }
        }
    }

    dx12_dynamic_model_context_t dynamicContext = {};
    dynamicContext.fd = fd;
    dynamicContext.translucentPass = qfalse;
    dynamicContext.viewModelPass = qfalse;

    DX12_ForEachSceneEntity(DX12_RenderBrushModelEntityCallback, &dynamicContext);
    DX12_ForEachSceneEntity(DX12_RenderDynamicTikiEntityCallback, &dynamicContext);

    if (dx12_staticGpuReady && !dx12_staticBatches.empty()) {
        dx12.commandList->IASetVertexBuffers(0, 1, &dx12_staticVbv);
        dx12.commandList->IASetIndexBuffer(&dx12_staticIbv);

        for (size_t i = 0; i < dx12_staticBatches.size(); i++) {
            if (DX12_MaterialHasPass(dx12_staticBatches[i].hShader, qtrue)) {
                DX12_DrawStaticModelBatch(fd, &dx12_staticBatches[i], qtrue);
            }
        }
    }

    dynamicContext.translucentPass = qtrue;
    DX12_ForEachSceneEntity(DX12_RenderBrushModelEntityCallback, &dynamicContext);
    DX12_ForEachSceneEntity(DX12_RenderDynamicTikiEntityCallback, &dynamicContext);

    DX12_SetWorldDepthRange(0.7f, 1.0f);
    dynamicContext.viewModelPass = qtrue;
    dynamicContext.translucentPass = qfalse;
    DX12_ForEachSceneEntity(DX12_RenderDynamicTikiEntityCallback, &dynamicContext);
    dynamicContext.translucentPass = qtrue;
    DX12_ForEachSceneEntity(DX12_RenderDynamicTikiEntityCallback, &dynamicContext);
    DX12_SetWorldDepthRange(0.0f, 1.0f);
}
