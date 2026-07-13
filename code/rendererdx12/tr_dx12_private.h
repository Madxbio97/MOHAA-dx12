#pragma once

#include "tr_dx12_utils.h"
#include "tr_dx12_light_query_cache.h"

#include "../qcommon/qfiles.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using Microsoft::WRL::ComPtr;

extern "C" {
void R_LoadBMP(const char *name, byte **pic, int *width, int *height);
void R_LoadJPG(const char *name, byte **pic, int *width, int *height);
void R_LoadPCX(const char *name, byte **pic, int *width, int *height);
void R_LoadPNG(const char *name, byte **pic, int *width, int *height);
void R_LoadTGA(const char *name, byte **pic, int *width, int *height);
}

static const UINT DX12_FRAME_COUNT = 2;
static const UINT DX12_MAX_MATERIALS = 16384;
static const UINT DX12_MAX_QUADS = 262144;
static const UINT DX12_MAX_SHADER_ALIASES = 32768;
static const UINT DX12_MAX_ASSET_PATH = 256;
static const UINT DX12_MAX_MATERIAL_LAYERS = 8;
static const UINT DX12_ROOT_CONSTANT_DWORDS = 56;
static const UINT DX12_MAX_SKIN_BONES = 100;
static const UINT DX12_SKIN_ROOT_PARAMETER = 4;
static const float DX12_DEPTH_NEAR = 1.0f;
static const float DX12_DEPTH_FAR_DEFAULT = 16384.0f;

enum dx12_blend_mode_t {
    DX12_BLEND_OPAQUE = 0,
    DX12_BLEND_ALPHA,
    DX12_BLEND_INVERSE_ALPHA,
    DX12_BLEND_ADDITIVE,
    DX12_BLEND_FILTER,
    DX12_BLEND_PREMULTIPLIED_ALPHA,
    DX12_BLEND_ONE_SRC_ALPHA,
    DX12_BLEND_ZERO_ONE,
    DX12_BLEND_ZERO_INV_SRC_COLOR,
    DX12_BLEND_ONE_INV_SRC_COLOR,
    DX12_BLEND_DST_COLOR_ONE,
    DX12_BLEND_DST_ALPHA_ZERO
};

enum dx12_sprite_type_t {
    DX12_SPRITE_PARALLEL = 0,
    DX12_SPRITE_PARALLEL_ORIENTED,
    DX12_SPRITE_ORIENTED,
    DX12_SPRITE_PARALLEL_UPRIGHT
};

struct dx12_vertex_t {
    float x, y, z, w;
    float u, v;
    float r, g, b, a;
    float wx, wy, wz, worldValid;
    float nx, ny, nz, normalValid;
};

struct dx12_skinned_vertex_t {
    float ox0, oy0, oz0, weight0;
    float ox1, oy1, oz1, weight1;
    float ox2, oy2, oz2, weight2;
    float ox3, oy3, oz3, weight3;
    float u, v;
    float r, g, b, a;
    float nx, ny, nz, normalValid;
    UINT bone0, bone1, bone2, bone3;
};

struct dx12_skin_bone_palette_t {
    float rows[DX12_MAX_SKIN_BONES][3][4];
};

struct dx12_material_t {
    bool used = false;
    bool hasSrv = false;
    char name[DX12_MAX_ASSET_PATH] = "";
    int width = 1;
    int height = 1;
    float alphaScale = 1.0f;
    bool usesGlobalColor = false;
    bool alphaTest = false;
    bool translucent = false;
    dx12_blend_mode_t blendMode = DX12_BLEND_OPAQUE;
    bool depthWrite = false;
    bool depthEqual = false;
    bool depthBias = false;
    bool twoSided = false;
    bool unlit = false;
    bool hasCutoutAlpha = false;
    bool hasBlendedAlpha = false;
    bool waterReflection = false;
    int tcGen = 0;
    float tcScaleS = 1.0f;
    float tcScaleT = 1.0f;
    float tcScrollS = 0.0f;
    float tcScrollT = 0.0f;
    float tcRotate = 0.0f;
    float tcOffsetS = 0.0f;
    float tcOffsetT = 0.0f;
    float tcTurbBase = 0.0f;
    float tcTurbAmp = 0.0f;
    float tcTurbPhase = 0.0f;
    float tcTurbFreq = 0.0f;
    float tcStretchBase = 1.0f;
    float tcStretchAmp = 0.0f;
    float tcStretchPhase = 0.0f;
    float tcStretchFreq = 0.0f;
    float colorScale[3] = { 1.0f, 1.0f, 1.0f };
    float rgbWaveBase = 1.0f;
    float rgbWaveAmp = 0.0f;
    float rgbWavePhase = 0.0f;
    float rgbWaveFreq = 0.0f;
    float alphaTestThreshold = 0.5f;
    int alphaGenMode = 0;
    float alphaGenParams[3] = {};
    int spriteType = DX12_SPRITE_PARALLEL;
    float spriteScale = 1.0f;
    int layerCount = 0;
    qhandle_t layerHandles[DX12_MAX_MATERIAL_LAYERS] = {};
    UINT srvIndex = 0;
    D3D12_GPU_DESCRIPTOR_HANDLE gpuHandle = {};
    ComPtr<ID3D12Resource> texture;
};

struct dx12_shader_alias_layer_t {
    bool whiteImage = false;
    char imageName[DX12_MAX_ASSET_PATH] = "";
    float alphaScale = 1.0f;
    bool alphaTest = false;
    bool translucent = false;
    dx12_blend_mode_t blendMode = DX12_BLEND_OPAQUE;
    bool depthWrite = false;
    bool depthEqual = false;
    bool depthBias = false;
    bool twoSided = false;
    bool forceOpaque = false;
    bool waterReflection = false;
    int tcGen = 0;
    float tcScaleS = 1.0f;
    float tcScaleT = 1.0f;
    float tcScrollS = 0.0f;
    float tcScrollT = 0.0f;
    float tcRotate = 0.0f;
    float tcOffsetS = 0.0f;
    float tcOffsetT = 0.0f;
    float tcTurbBase = 0.0f;
    float tcTurbAmp = 0.0f;
    float tcTurbPhase = 0.0f;
    float tcTurbFreq = 0.0f;
    float tcStretchBase = 1.0f;
    float tcStretchAmp = 0.0f;
    float tcStretchPhase = 0.0f;
    float tcStretchFreq = 0.0f;
    float colorScale[3] = { 1.0f, 1.0f, 1.0f };
    bool usesGlobalColor = false;
    float rgbWaveBase = 1.0f;
    float rgbWaveAmp = 0.0f;
    float rgbWavePhase = 0.0f;
    float rgbWaveFreq = 0.0f;
    float alphaTestThreshold = 0.5f;
    int alphaGenMode = 0;
    float alphaGenParams[3] = {};
    int spriteType = DX12_SPRITE_PARALLEL;
    float spriteScale = 1.0f;
};

struct dx12_shader_alias_t {
    bool used = false;
    bool whiteImage = false;
    char name[DX12_MAX_ASSET_PATH] = "";
    char imageName[DX12_MAX_ASSET_PATH] = "";
    char skyEnvBase[DX12_MAX_ASSET_PATH] = "";
    float alphaScale = 1.0f;
    bool alphaTest = false;
    bool translucent = false;
    dx12_blend_mode_t blendMode = DX12_BLEND_OPAQUE;
    bool depthWrite = false;
    bool depthEqual = false;
    bool depthBias = false;
    bool twoSided = false;
    bool forceOpaque = false;
    bool waterReflection = false;
    int tcGen = 0;
    float tcScaleS = 1.0f;
    float tcScaleT = 1.0f;
    float tcScrollS = 0.0f;
    float tcScrollT = 0.0f;
    float tcRotate = 0.0f;
    float tcOffsetS = 0.0f;
    float tcOffsetT = 0.0f;
    float tcTurbBase = 0.0f;
    float tcTurbAmp = 0.0f;
    float tcTurbPhase = 0.0f;
    float tcTurbFreq = 0.0f;
    float tcStretchBase = 1.0f;
    float tcStretchAmp = 0.0f;
    float tcStretchPhase = 0.0f;
    float tcStretchFreq = 0.0f;
    float colorScale[3] = { 1.0f, 1.0f, 1.0f };
    bool usesGlobalColor = false;
    float rgbWaveBase = 1.0f;
    float rgbWaveAmp = 0.0f;
    float rgbWavePhase = 0.0f;
    float rgbWaveFreq = 0.0f;
    float alphaTestThreshold = 0.5f;
    int alphaGenMode = 0;
    float alphaGenParams[3] = {};
    int spriteType = DX12_SPRITE_PARALLEL;
    float spriteScale = 1.0f;
    int layerCount = 0;
    dx12_shader_alias_layer_t layers[DX12_MAX_MATERIAL_LAYERS] = {};
};

struct dx12_surface_picker_desc_t {
    const char *category = NULL;
    const char *pass = NULL;
    const char *source = NULL;
    const char *modelName = NULL;
    const char *surfaceName = NULL;
    qhandle_t hShader = 0;
    int firstIndex = -1;
    int numIndexes = 0;
    int numVerts = 0;
    int sourceSurface = -1;
    int sourceTerrainPatch = -1;
    int sourceModel = -1;
    int entityNumber = ENTITYNUM_NONE;
    int skinNum = 0;
    qboolean indexed = qfalse;
    qboolean depthTest = qfalse;
    qboolean translucentPass = qfalse;
    qboolean forceNoCull = qfalse;
    qboolean gpuSkinned = qfalse;
    qboolean viewModel = qfalse;
};

struct dx12_frame_stats_t {
    bool overlayVisible = false;
    bool overlayKeyDown = false;
    Uint32 frameStartTicks = 0;
    Uint32 fpsLastTicks = 0;
    int fpsFrames = 0;
    float fps = 0.0f;
    float frameMs = 0.0f;
    float presentMs = 0.0f;
    float gpuWaitMs = 0.0f;
    UINT64 frameNumber = 0;
    int drawCalls2D = 0;
    int drawCallsWorld = 0;
    int verts2D = 0;
    int vertsWorld = 0;
    int sceneEntities = 0;
    int scenePolys = 0;
    int sceneSprites = 0;
    int worldLoadedSurfaces = 0;
    int worldLoadedVerts = 0;
    int worldLoadedIndexes = 0;
    int worldLoadedOpaqueSurfaces = 0;
    int worldLoadedAlphaTestSurfaces = 0;
    int worldLoadedTranslucentSurfaces = 0;
    int worldLoadedGpuBatches = 0;
    int worldGpuBatchesTested = 0;
    int worldGpuBatchesDrawn = 0;
    int worldGpuBatchesCulled = 0;
    int worldSurfaceRangesTested = 0;
    int worldSurfaceRangesDrawn = 0;
    int worldSurfaceRangesCulled = 0;
    int worldPvsCluster = -1;
    int worldPvsSurfaces = 0;
    int worldPvsStaticModels = 0;
    int worldVisitedSurfaces = 0;
    int worldInputTris = 0;
    int worldDrawnTris = 0;
    int worldClippedTris = 0;
    int dynamicGpuSkinSurfaces = 0;
    int dynamicCpuSkinSurfaces = 0;
    int dynamicBoneCacheHits = 0;
    int dynamicBoneCacheMisses = 0;
    int dynamicLights = 0;
    int shadowMaps = 0;
    int shadowPasses = 0;
    int lightQueries = 0;
    int lightQueryCacheHits = 0;
    int lightTraceTests = 0;
};

struct dx12_state_t {
    SDL_Window *window = nullptr;
    HWND hwnd = nullptr;
    UINT width = 0;
    UINT height = 0;
    bool initialized = false;
    bool frameOpen = false;

    ComPtr<IDXGIFactory6> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain3> swapChain;
    ComPtr<ID3D12DescriptorHeap> rtvHeap;
    ComPtr<ID3D12DescriptorHeap> srvHeap;
    ComPtr<ID3D12DescriptorHeap> dsvHeap;
    ComPtr<ID3D12Resource> renderTargets[DX12_FRAME_COUNT];
    ComPtr<ID3D12Resource> depthStencil;
    ComPtr<ID3D12Resource> vertexUpload[DX12_FRAME_COUNT];
    ComPtr<ID3D12CommandAllocator> allocators[DX12_FRAME_COUNT];
    ComPtr<ID3D12GraphicsCommandList> commandList;
    ComPtr<ID3D12RootSignature> rootSignature;
    ComPtr<ID3D12PipelineState> quadPso;
    ComPtr<ID3D12PipelineState> skyPso;
    ComPtr<ID3D12PipelineState> worldPso;
    ComPtr<ID3D12PipelineState> worldEqualPso;
    ComPtr<ID3D12PipelineState> worldAlphaPso;
    ComPtr<ID3D12PipelineState> worldAlphaEqualPso;
    ComPtr<ID3D12PipelineState> worldOpaqueDecalPso;
    ComPtr<ID3D12PipelineState> worldAlphaDecalPso;
    ComPtr<ID3D12PipelineState> worldBlendPso;
    ComPtr<ID3D12PipelineState> worldBlendEqualPso;
    ComPtr<ID3D12PipelineState> worldBlendDepthWritePso;
    ComPtr<ID3D12PipelineState> worldBlendDepthWriteEqualPso;
    ComPtr<ID3D12PipelineState> worldInverseBlendPso;
    ComPtr<ID3D12PipelineState> worldInverseBlendEqualPso;
    ComPtr<ID3D12PipelineState> worldDecalPso;
    ComPtr<ID3D12PipelineState> worldAddPso;
    ComPtr<ID3D12PipelineState> worldAddEqualPso;
    ComPtr<ID3D12PipelineState> worldAddDecalPso;
    ComPtr<ID3D12PipelineState> worldFilterPso;
    ComPtr<ID3D12PipelineState> worldFilterEqualPso;
    ComPtr<ID3D12PipelineState> worldFilterDecalPso;
    ComPtr<ID3D12PipelineState> worldPremultipliedPso;
    ComPtr<ID3D12PipelineState> worldPremultipliedEqualPso;
    ComPtr<ID3D12PipelineState> worldOneSrcAlphaPso;
    ComPtr<ID3D12PipelineState> worldOneSrcAlphaEqualPso;
    ComPtr<ID3D12PipelineState> worldZeroOnePso;
    ComPtr<ID3D12PipelineState> worldZeroOneEqualPso;
    ComPtr<ID3D12PipelineState> worldZeroInvSrcColorPso;
    ComPtr<ID3D12PipelineState> worldZeroInvSrcColorEqualPso;
    ComPtr<ID3D12PipelineState> worldOneInvSrcColorPso;
    ComPtr<ID3D12PipelineState> worldOneInvSrcColorEqualPso;
    ComPtr<ID3D12PipelineState> worldDstColorOnePso;
    ComPtr<ID3D12PipelineState> worldDstColorOneEqualPso;
    ComPtr<ID3D12PipelineState> worldDstAlphaZeroPso;
    ComPtr<ID3D12PipelineState> worldDstAlphaZeroEqualPso;
    ComPtr<ID3D12PipelineState> worldNoCullPso;
    ComPtr<ID3D12PipelineState> worldEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldAlphaNoCullPso;
    ComPtr<ID3D12PipelineState> worldAlphaEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldOpaqueDecalNoCullPso;
    ComPtr<ID3D12PipelineState> worldAlphaDecalNoCullPso;
    ComPtr<ID3D12PipelineState> worldBlendNoCullPso;
    ComPtr<ID3D12PipelineState> worldBlendEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldBlendDepthWriteNoCullPso;
    ComPtr<ID3D12PipelineState> worldBlendDepthWriteEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldInverseBlendNoCullPso;
    ComPtr<ID3D12PipelineState> worldInverseBlendEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldDecalNoCullPso;
    ComPtr<ID3D12PipelineState> worldAddNoCullPso;
    ComPtr<ID3D12PipelineState> worldAddEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldAddDecalNoCullPso;
    ComPtr<ID3D12PipelineState> worldFilterNoCullPso;
    ComPtr<ID3D12PipelineState> worldFilterEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldFilterDecalNoCullPso;
    ComPtr<ID3D12PipelineState> worldPremultipliedNoCullPso;
    ComPtr<ID3D12PipelineState> worldPremultipliedEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldOneSrcAlphaNoCullPso;
    ComPtr<ID3D12PipelineState> worldOneSrcAlphaEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldZeroOneNoCullPso;
    ComPtr<ID3D12PipelineState> worldZeroOneEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldZeroInvSrcColorNoCullPso;
    ComPtr<ID3D12PipelineState> worldZeroInvSrcColorEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldOneInvSrcColorNoCullPso;
    ComPtr<ID3D12PipelineState> worldOneInvSrcColorEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldDstColorOneNoCullPso;
    ComPtr<ID3D12PipelineState> worldDstColorOneEqualNoCullPso;
    ComPtr<ID3D12PipelineState> worldDstAlphaZeroNoCullPso;
    ComPtr<ID3D12PipelineState> worldDstAlphaZeroEqualNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldPso;
    ComPtr<ID3D12PipelineState> skinnedWorldEqualPso;
    ComPtr<ID3D12PipelineState> skinnedWorldAlphaPso;
    ComPtr<ID3D12PipelineState> skinnedWorldAlphaEqualPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendEqualPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendDepthWritePso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendDepthWriteEqualPso;
    ComPtr<ID3D12PipelineState> skinnedWorldNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldEqualNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldAlphaNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldAlphaEqualNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendEqualNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendDepthWriteNoCullPso;
    ComPtr<ID3D12PipelineState> skinnedWorldBlendDepthWriteEqualNoCullPso;
    ComPtr<ID3D12PipelineState> shadowDepthPso;
    ComPtr<ID3D12PipelineState> skinnedShadowDepthPso;
    ComPtr<ID3D12Fence> fence;
    HANDLE fenceEvent = NULL;
    UINT rtvDescriptorSize = 0;
    UINT srvDescriptorSize = 0;
    UINT dsvDescriptorSize = 0;
    UINT srvUsed = 0;
    UINT frameIndex = 0;
    UINT64 fenceValues[DX12_FRAME_COUNT] = {};
    byte *vertexMapped[DX12_FRAME_COUNT] = {};
    UINT vertexOffset = 0;
    int viewX = 0;
    int viewY = 0;
    int viewW = 0;
    int viewH = 0;
    float orthoLeft = 0.0f;
    float orthoRight = 0.0f;
    float orthoBottom = 0.0f;
    float orthoTop = 0.0f;
    bool scissorEnabled = false;
    D3D12_RECT scissorRect = {};
    float worldDepthMin = 0.0f;
    float worldDepthMax = 1.0f;
    int raytracingTier = 0;

    float clearColor[4] = { 0.025f, 0.035f, 0.055f, 1.0f };
    char adapterName[128] = "unknown";
    char info[2048] = "";
};

extern dx12_state_t dx12;
extern dx12_material_t dx12_materials[DX12_MAX_MATERIALS];
extern dx12_shader_alias_t dx12_shaderAliases[DX12_MAX_SHADER_ALIASES];
extern dx12_frame_stats_t dx12_stats;
extern UINT dx12_numMaterials;
extern UINT dx12_numShaderAliases;
extern bool dx12_shaderAliasesLoaded;
extern qhandle_t dx12_whiteMaterial;
extern qhandle_t dx12_rawMaterial;

qboolean DX12_Check(HRESULT hr, const char *what);
D3D12_HEAP_PROPERTIES DX12_HeapProperties(D3D12_HEAP_TYPE type);
D3D12_RESOURCE_DESC DX12_BufferDesc(UINT64 size);
void DX12_SignalAndWait();

qboolean DX12_CreateTexture(dx12_material_t *material, const byte *rgba, int width, int height);
dx12_material_t *DX12_MaterialForHandle(qhandle_t handle);
qhandle_t DX12_RegisterShaderWithFallbackImage(const char *name, const char *fallbackImage);
void DX12_BindMaterial(qhandle_t hShader);
qboolean DX12_CreateWhiteMaterial();
void DX12_ResetMaterials();
void DX12_ResetShaderAliases();
void DX12_BeginFrameStats();
void DX12_EndFrameStats();
void DX12_RecordDrawCall(qboolean world, int numVerts);
void DX12_RecordWorldLoaded(int surfaces, int verts, int indexes);
void DX12_RecordWorldMaterialCounts(int opaqueSurfaces, int alphaTestSurfaces, int translucentSurfaces);
void DX12_RecordWorldGpuBatches(int batches);
void DX12_RecordSceneCounts(int entities, int polys, int sprites);
void DX12_ClearSceneDepth();
void DX12_DrawDiagnosticsOverlay();
void DX12_InitRenderModules();
void DX12_ShutdownRenderModules();
void DX12_BeginRenderModulesFrame();
void DX12_EndRenderModulesFrame();
const char *DX12_GetPipelineShaderSource();
void DX12_InitLightingModule();
void DX12_ShutdownLightingModule();
void DX12_BeginLightingFrame();
void DX12_InitSurfacePickerModule();
void DX12_ShutdownSurfacePickerModule();
void DX12_BeginSurfacePickerFrame();
qboolean DX12_SurfacePickerWantsDraws();
void DX12_SurfacePickerSetOverride(qboolean enabled);
int DX12_SurfacePickerRegisterDraw(const dx12_surface_picker_desc_t *desc);
qboolean DX12_SurfacePickerShouldHighlight(int drawId);
void DX12_ClearDynamicLights();
void DX12_AddDynamicLight(const vec3_t org, float intensity, float r, float g, float b, int type, qboolean additive);
void DX12_AddDynamicLightEx(const vec3_t org, float intensity, float r, float g, float b, int type, qboolean additive, const vec3_t normal, float projection, float bloom);
void DX12_ClearStaticTextureLights();
void DX12_AddStaticTextureLight(const vec3_t org, const vec3_t normal, float radius, float r, float g, float b, float intensity);
void DX12_AddStaticTextureLightEx(const vec3_t org, const vec3_t normal, float radius, float r, float g, float b, float intensity, float projection, float bloom);
qboolean DX12_TextureLightInfoForName(const char *name, float *radius, vec3_t color, float *intensity);
void DX12_TextureLightStyleForName(const char *name, float *projection, float *bloom);
void DX12_SetLightingSkyShader(const char *shaderName, const char *envBase);
void DX12_BindLightingResources();
void DX12_RenderLightBlooms(const refdef_t *fd);
int DX12_CurrentDynamicLightCount();
int DX12_CurrentStaticTextureLightCount();
qboolean DX12_SelectDynamicShadowLight(const refdef_t *fd, vec3_t origin, float *radius, float color[3], int *lightIndex);
void DX12_SetLightingShadowProjection(qboolean enabled, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float invDepth, float strength, float bias);
void DX12_ClearLightingShadowCascades();
void DX12_SetLightingShadowCascade(int cascade, qboolean enabled, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float invDepth, float viewDepthFar, float texel, float strength, float bias);
void DX12_SetLightingDynamicShadowProjection(qboolean enabled, int sourceIndex, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float invDepth, float radius, float strength, float bias);
void DX12_InitShadowModule();
void DX12_ShutdownShadowModule();
void DX12_BeginShadowFrame();
void DX12_SetShadowCasterCull(qboolean enabled, const vec3_t origin, const vec3_t forward, const vec3_t right, const vec3_t up, float halfSpan, float depthSpan);
qboolean DX12_ShadowCasterSphereCulled(const vec3_t center, float radius);
D3D12_GPU_DESCRIPTOR_HANDLE DX12_ShadowSrvHandle();
qboolean DX12_ShadowResourcesReady();
qboolean DX12_MaterialUsesAlphaTestPass(qhandle_t hShader);
qboolean DX12_MaterialUsesTranslucentPass(qhandle_t hShader);
dx12_blend_mode_t DX12_MaterialBlendMode(qhandle_t hShader);
qboolean DX12_MaterialHasPass(qhandle_t hShader, qboolean translucentPass);
int DX12_MaterialLayerCount(qhandle_t hShader);
qhandle_t DX12_MaterialLayerHandle(qhandle_t hShader, int layerIndex);
ID3D12PipelineState *DX12_WorldPsoForMaterial(qhandle_t hShader, qboolean translucent);
ID3D12PipelineState *DX12_WorldPsoForMaterialEx(qhandle_t hShader, qboolean translucent, qboolean forceNoCull);
qboolean DX12_MaterialSupportsGpuSkinning(qhandle_t hShader);
ID3D12PipelineState *DX12_SkinnedWorldPsoForMaterial(qhandle_t hShader, qboolean translucent);
ID3D12PipelineState *DX12_SkinnedWorldPsoForMaterialEx(qhandle_t hShader, qboolean translucent, qboolean forceNoCull);
void DX12_AddModelLightcastersToScene(const refdef_t *fd);
void DX12_RenderModelEntities(const refdef_t *fd);
void DX12_RenderEffectEntities(const refdef_t *fd);
void DX12_ApplyLighting(const refdef_t *fd);
void DX12_GetActiveSunDirection(vec3_t direction);
void DX12_RenderSkyAndFog(const refdef_t *fd);
qboolean DX12_SetSkyShader(const char *shaderName);
void DX12_RenderShadows(const refdef_t *fd);
void DX12_LoadWorldStaticModels(const void *fileBuffer, long fileLength, dheader_t *header);
void DX12_ResetWorldStaticModels();
void DX12_DrawWorldTriangleListEx(qhandle_t hShader, const dx12_vertex_t *verts, int numVerts, qboolean translucent, qboolean forceNoCull);
void DX12_DrawSkyTriangleList(qhandle_t hShader, const dx12_vertex_t *verts, int numVerts);
void DX12_DrawWorldSpaceTriangleList(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *verts, int numVerts, qboolean translucent);
void DX12_DrawWorldSpaceTriangleListEx(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *verts, int numVerts, qboolean translucent, qboolean forceNoCull);
const char *DX12_SkyEnvBaseForShader(const char *shaderName);
qboolean DX12_ProjectPointToScreen(const refdef_t *fd, const vec3_t point, float *screenX, float *screenY, float *depth);
qboolean DX12_ProjectPointToClip(const refdef_t *fd, const vec3_t point, float *clipX, float *clipY, float *clipZ, float *clipW, float *depth);
float DX12_DepthFromViewDepth(const refdef_t *fd, float depth);
float DX12_FarDepthForView(const refdef_t *fd);
qboolean DX12_BoundingSphereCulled(const refdef_t *fd, const vec3_t center, float radius);
void DX12_SetScreenConstants();
void DX12_SetProjectedWorldConstants();
void DX12_SetWorldViewConstants(const refdef_t *fd);
void DX12_SetWorldDepthRange(float depthMin, float depthMax);
void DX12_FillProjectedPolyVert(dx12_vertex_t *out, const polyVert_t *in, float x, float y, float z, float w);
void DX12_ResetWorld();
void DX12_RenderWorld(const refdef_t *fd);
void DX12_RenderWorldShadowCasters(const refdef_t *fd);
void DX12_RenderBrushModelShadowCasters();
void DX12_RenderBrushModelEntity(const refdef_t *fd, const refEntity_t *ent, qboolean translucentPass);
qboolean DX12_WorldBrushModelBounds(int modelIndex, vec3_t mins, vec3_t maxs);
float DX12_WorldBrushModelRadius(int modelIndex);
qboolean DX12_WorldStaticModelVisible(int sourceStaticModel);
qboolean DX12_WorldPointVisibleFromView(const refdef_t *fd, const vec3_t point);
void DX12_ResetLightGrid();
void DX12_LoadWorldLightGrid(const void *fileBuffer, long fileLength, dheader_t *header, const dmodel_t *models, int numModels, int bspVersion);
qboolean DX12_LightGridValue(const vec3_t point, vec3_t light);
int DX12_LightForPoint(vec3_t point, vec3_t ambientLight, vec3_t directedLight, vec3_t lightDir);
void DX12_RenderModelShadowCasters(const refdef_t *fd);

typedef void (*dx12_scene_entity_callback_t)(const refEntity_t *ent, void *userData);
void DX12_ForEachSceneEntity(dx12_scene_entity_callback_t callback, void *userData);
void DX12_RegisterTikiShaders(dtiki_t *tiki);

struct dx12_model_t {
    bool used = false;
    bool isSprite = false;
    bool isInlineBrush = false;
    char name[DX12_MAX_ASSET_PATH] = "";
    dtiki_t *tiki = NULL;
    int inlineBrushIndex = -1;
    qhandle_t spriteShader = 0;
    int width = 0;
    int height = 0;
    float spriteScale = 1.0f;
    int spriteType = DX12_SPRITE_PARALLEL;
};

const dx12_model_t *DX12_ModelForHandle(qhandle_t handle);
