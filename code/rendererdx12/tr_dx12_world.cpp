#include "tr_dx12_private.h"

#include "../qcommon/qfiles.h"
#include "../qcommon/surfaceflags.h"

#include <algorithm>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <vector>

static const int DX12_WORLD_BATCH_VERTS = 255;
static const int DX12_WORLD_MAX_CLIP_VERTS = 32;
static const float DX12_WORLD_NEAR_DEPTH = 1.01f;
static const int DX12_MAX_PATCH_SIZE = 32;
static const int DX12_MAX_GRID_SIZE = 65;

struct dx12_world_vertex_t {
    vec3_t xyz = {};
    float st[2] = {};
    float lm[2] = {};
    vec3_t normal = {};
    qboolean normalValid = qfalse;
    byte color[4] = { 255, 255, 255, 255 };
    int lightmapStamp = 0;
};

struct dx12_world_surface_t {
    qhandle_t hShader = 0;
    int firstIndex = 0;
    int numIndexes = 0;
    int gpuFirstIndex = -1;
    int gpuNumIndexes = 0;
    int sourceSurface = -1;
    int sourceTerrainPatch = -1;
    qboolean drawInWorld = qtrue;
    qboolean translucent = qfalse;
    qboolean forceNoCull = qfalse;
    int surfaceFlags = 0;
    int contentFlags = 0;
    qboolean facePlaneValid = qfalse;
    vec3_t facePlaneNormal = {};
    float facePlaneDist = 0.0f;
    vec3_t mins = {};
    vec3_t maxs = {};
    vec3_t center = {};
    float radius = 0.0f;
};

struct dx12_world_clip_vertex_t {
    dx12_world_vertex_t v = {};
    float depth = 0.0f;
};

struct dx12_world_surface_budget_t {
    int numIndexes = 0;
    int extraVerts = 0;
};

struct dx12_patch_grid_t {
    int width = 0;
    int height = 0;
    std::vector<dx12_world_vertex_t> verts;
};

struct dx12_world_bmodel_t {
    vec3_t mins = {};
    vec3_t maxs = {};
    int firstSurface = 0;
    int numSurfaces = 0;
};

struct dx12_world_bsp_plane_t {
    vec3_t normal = {};
    float dist = 0.0f;
};

struct dx12_world_bsp_node_t {
    int planeNum = -1;
    int children[2] = {};
};

struct dx12_world_bsp_leaf_t {
    int cluster = -1;
    int area = -1;
    int firstLeafSurface = 0;
    int numLeafSurfaces = 0;
    int firstTerraPatch = 0;
    int numTerraPatches = 0;
    int firstStaticModel = 0;
    int numStaticModels = 0;
};

struct dx12_world_gpu_batch_t {
    qhandle_t hShader = 0;
    qboolean translucent = qfalse;
    qboolean forceNoCull = qfalse;
    int firstIndex = 0;
    int numIndexes = 0;
    int firstSurface = 0;
    int numSurfaces = 0;
    vec3_t mins = {};
    vec3_t maxs = {};
    vec3_t center = {};
    float radius = 0.0f;
};

static char dx12_worldName[DX12_MAX_ASSET_PATH] = "";
static dx12_world_vertex_t *dx12_worldVerts = NULL;
static int *dx12_worldIndexes = NULL;
static dx12_world_surface_t *dx12_worldSurfaces = NULL;
static int *dx12_worldSurfaceLookup = NULL;
static dx12_world_bmodel_t *dx12_worldBModels = NULL;
static int dx12_numWorldVerts = 0;
static int dx12_numWorldIndexes = 0;
static int dx12_numWorldSurfaces = 0;
static int dx12_numSourceWorldSurfaces = 0;
static int dx12_numWorldBModels = 0;
static ComPtr<ID3D12Resource> dx12_worldVertexBuffer;
static ComPtr<ID3D12Resource> dx12_worldIndexBuffer;
static D3D12_VERTEX_BUFFER_VIEW dx12_worldVbv = {};
static D3D12_INDEX_BUFFER_VIEW dx12_worldIbv = {};
static qboolean dx12_worldGpuReady = qfalse;
static cvar_t *r_dx12GpuWorld = NULL;
static cvar_t *r_dx12Subdivisions = NULL;
static cvar_t *r_dx12WorldBatchMaxIndexes = NULL;
static cvar_t *r_dx12WorldBatchMaxRadius = NULL;
static cvar_t *r_dx12UsePvs = NULL;
static cvar_t *r_dx12NoVis = NULL;
static cvar_t *r_dx12DrawTerrain = NULL;
static cvar_t *r_dx12WorldFacePlaneCull = NULL;
static std::vector<dx12_world_gpu_batch_t> dx12_worldGpuBatches;
static std::vector<dx12_world_bsp_plane_t> dx12_worldPlanes;
static std::vector<dx12_world_bsp_node_t> dx12_worldNodes;
static std::vector<dx12_world_bsp_leaf_t> dx12_worldLeafs;
static std::vector<int> dx12_worldLeafSurfaces;
static std::vector<int> dx12_worldTerrainIndexes;
static std::vector<int> dx12_worldTerrainSurfaceLookup;
static std::vector<int> dx12_worldStaticModelIndexes;
static std::vector<byte> dx12_worldVisData;
static std::vector<byte> dx12_worldNoVisData;
static std::vector<byte> dx12_worldVisibleSurfaces;
static std::vector<byte> dx12_worldVisibleStaticModels;
static std::vector<byte> dx12_worldLightmaps;
static dx12_vertex_t dx12_worldFallbackBatch[DX12_WORLD_BATCH_VERTS];
static dx12_vertex_t dx12_brushModelBatch[DX12_WORLD_BATCH_VERTS];
static dx12_world_clip_vertex_t dx12_worldClipScratch[5];
static dx12_vertex_t dx12_worldProjectedScratch[DX12_WORLD_MAX_CLIP_VERTS];
static dx12_vertex_t dx12_worldClippedProjectedScratch[DX12_WORLD_MAX_CLIP_VERTS];
static dx12_vertex_t dx12_worldClipTempA[DX12_WORLD_MAX_CLIP_VERTS];
static dx12_vertex_t dx12_worldClipTempB[DX12_WORLD_MAX_CLIP_VERTS];
static int dx12_worldNumClusters = 0;
static int dx12_worldClusterBytes = 0;
static int dx12_numWorldLightmaps = 0;
static int dx12_worldLightmapStamp = 1;
static UINT64 dx12_worldVisibilityFrame = 0;
static qboolean dx12_worldVisibilityActive = qfalse;
static int dx12_worldLightingShift = -1;
static int dx12_worldMapVersion = 0;

static void DX12_CopyWorldVertex(dx12_world_vertex_t *out, const drawVert_t *in);
static float DX12_WorldClampFloat(float value, float low, float high);

static qboolean DX12_ValidateLump(const lump_t *lump, long fileLength, int elementSize, const char *name)
{
    if (!lump || fileLength <= 0 || elementSize <= 0) {
        return qfalse;
    }
    if (lump->fileofs < 0 || lump->filelen < 0 || lump->fileofs > fileLength || lump->filelen > fileLength - lump->fileofs) {
        ri.Printf(PRINT_WARNING, "DX12: bad BSP lump bounds for %s\n", name ? name : "<unknown>");
        return qfalse;
    }
    if (lump->filelen % elementSize != 0) {
        ri.Printf(PRINT_WARNING, "DX12: bad BSP lump size for %s\n", name ? name : "<unknown>");
        return qfalse;
    }
    return qtrue;
}

static qboolean DX12_SurfaceTypeSupported(int surfaceType)
{
    return (surfaceType == MST_PLANAR || surfaceType == MST_TRIANGLE_SOUP || surfaceType == MST_PATCH) ? qtrue : qfalse;
}

static qboolean DX12_SurfaceIsSkipped(const dshader_t *shaders, int numShaders, int shaderNum)
{
    if (!shaders || shaderNum < 0 || shaderNum >= numShaders) {
        return qfalse;
    }
    return (LittleLong(shaders[shaderNum].surfaceFlags) & (SURF_NODRAW | SURF_SKY)) ? qtrue : qfalse;
}

static qboolean DX12_AddWouldOverflowInt(int a, int b)
{
    return (a > INT_MAX - b) ? qtrue : qfalse;
}

static qboolean DX12_MulWouldOverflowInt(int a, int b)
{
    if (a < 0 || b < 0) {
        return qtrue;
    }
    if (a == 0 || b == 0) {
        return qfalse;
    }
    return (a > INT_MAX / b) ? qtrue : qfalse;
}

static qboolean DX12_SourceTriangleNormal(const drawVert_t *drawVerts, int numDrawVerts, int firstVert, int numVerts, int i0, int i1, int i2, vec3_t normal)
{
    if (!drawVerts || i0 < 0 || i1 < 0 || i2 < 0 || i0 >= numVerts || i1 >= numVerts || i2 >= numVerts || i0 == i1 || i1 == i2 || i0 == i2) {
        return qfalse;
    }
    const int aIndex = firstVert + i0;
    const int bIndex = firstVert + i1;
    const int cIndex = firstVert + i2;
    if (aIndex < 0 || bIndex < 0 || cIndex < 0 || aIndex >= numDrawVerts || bIndex >= numDrawVerts || cIndex >= numDrawVerts) {
        return qfalse;
    }

    vec3_t a;
    vec3_t b;
    vec3_t cross;
    for (int i = 0; i < 3; i++) {
        a[i] = LittleFloat(drawVerts[bIndex].xyz[i]) - LittleFloat(drawVerts[aIndex].xyz[i]);
        b[i] = LittleFloat(drawVerts[cIndex].xyz[i]) - LittleFloat(drawVerts[aIndex].xyz[i]);
    }
    CrossProduct(a, b, cross);
    const float lengthSquared = VectorLengthSquared(cross);
    if (lengthSquared <= 0.01f) {
        return qfalse;
    }

    const float invLength = 1.0f / sqrtf(lengthSquared);
    normal[0] = cross[0] * invLength;
    normal[1] = cross[1] * invLength;
    normal[2] = cross[2] * invLength;
    return qtrue;
}

static qboolean DX12_SourceTriangleValid(const drawVert_t *drawVerts, int numDrawVerts, int firstVert, int numVerts, int i0, int i1, int i2)
{
    vec3_t normal;
    return DX12_SourceTriangleNormal(drawVerts, numDrawVerts, firstVert, numVerts, i0, i1, i2, normal);
}

static qboolean DX12_SurfaceNeedsBspNoCull(const dsurface_t *surface)
{
    if (!surface) {
        return qfalse;
    }

    const int surfaceType = LittleLong(surface->surfaceType);
    return (surfaceType == MST_PLANAR || surfaceType == MST_TRIANGLE_SOUP) ? qtrue : qfalse;
}

static qboolean DX12_WorldFacePlaneCullEnabled()
{
    if (!r_dx12WorldFacePlaneCull) {
        r_dx12WorldFacePlaneCull = ri.Cvar_Get("r_dx12WorldFacePlaneCull", "1", CVAR_ARCHIVE);
    }
    return (!r_dx12WorldFacePlaneCull || r_dx12WorldFacePlaneCull->integer) ? qtrue : qfalse;
}

static void DX12_SetSurfaceFacePlane(dx12_world_surface_t *out, const dsurface_t *surface, int firstVert)
{
    if (!out || !surface || firstVert < 0 || firstVert >= dx12_numWorldVerts || LittleLong(surface->surfaceType) != MST_PLANAR) {
        return;
    }

    vec3_t normal;
    for (int axis = 0; axis < 3; axis++) {
        normal[axis] = LittleFloat(surface->lightmapVecs[2][axis]);
    }

    const float lenSq = DotProduct(normal, normal);
    if (lenSq < 0.0001f) {
        return;
    }

    const float invLen = 1.0f / sqrtf(lenSq);
    VectorScale(normal, invLen, out->facePlaneNormal);
    out->facePlaneDist = DotProduct(dx12_worldVerts[firstVert].xyz, out->facePlaneNormal);
    out->facePlaneValid = qtrue;
}

static float DX12_SubdivisionValue()
{
    if (!r_dx12Subdivisions) {
        r_dx12Subdivisions = ri.Cvar_Get("r_subdivisions", "4", CVAR_ARCHIVE);
    }
    if (!r_dx12Subdivisions || r_dx12Subdivisions->value <= 0.0f) {
        return 4.0f;
    }
    if (r_dx12Subdivisions->value < 1.0f) {
        return 1.0f;
    }
    if (r_dx12Subdivisions->value > 32.0f) {
        return 32.0f;
    }
    return r_dx12Subdivisions->value;
}

static int DX12_WorldBatchMaxIndexes()
{
    if (!r_dx12WorldBatchMaxIndexes) {
        r_dx12WorldBatchMaxIndexes = ri.Cvar_Get("r_dx12WorldBatchMaxIndexes", "12288", CVAR_ARCHIVE);
    }
    if (!r_dx12WorldBatchMaxIndexes || r_dx12WorldBatchMaxIndexes->integer <= 0) {
        return 0;
    }
    if (r_dx12WorldBatchMaxIndexes->integer < 768) {
        return 768;
    }
    if (r_dx12WorldBatchMaxIndexes->integer > 262144) {
        return 262144;
    }
    return r_dx12WorldBatchMaxIndexes->integer;
}

static float DX12_WorldBatchMaxRadius()
{
    if (!r_dx12WorldBatchMaxRadius) {
        r_dx12WorldBatchMaxRadius = ri.Cvar_Get("r_dx12WorldBatchMaxRadius", "2048", CVAR_ARCHIVE);
    }
    if (!r_dx12WorldBatchMaxRadius || r_dx12WorldBatchMaxRadius->value <= 0.0f) {
        return 0.0f;
    }
    if (r_dx12WorldBatchMaxRadius->value < 512.0f) {
        return 512.0f;
    }
    if (r_dx12WorldBatchMaxRadius->value > 32768.0f) {
        return 32768.0f;
    }
    return r_dx12WorldBatchMaxRadius->value;
}

static qboolean DX12_WorldPvsEnabled()
{
    if (!r_dx12UsePvs) {
        r_dx12UsePvs = ri.Cvar_Get("r_dx12UsePvs", "1", CVAR_ARCHIVE);
    }
    if (!r_dx12NoVis) {
        r_dx12NoVis = ri.Cvar_Get("r_novis", "0", CVAR_CHEAT);
    }
    if (r_dx12UsePvs && !r_dx12UsePvs->integer) {
        return qfalse;
    }
    if (r_dx12NoVis && r_dx12NoVis->integer) {
        return qfalse;
    }
    return qtrue;
}

static qboolean DX12_ShouldRenderTerrain(const refdef_t *fd)
{
    if (!fd || !fd->renderTerrain) {
        return qfalse;
    }
    if (!r_dx12DrawTerrain) {
        r_dx12DrawTerrain = ri.Cvar_Get("r_drawterrain", "1", CVAR_CHEAT);
    }
    return (!r_dx12DrawTerrain || r_dx12DrawTerrain->integer) ? qtrue : qfalse;
}

static void DX12_LerpWorldVertex(const dx12_world_vertex_t *a, const dx12_world_vertex_t *b, dx12_world_vertex_t *out)
{
    for (int i = 0; i < 3; i++) {
        out->xyz[i] = 0.5f * (a->xyz[i] + b->xyz[i]);
    }
    out->st[0] = 0.5f * (a->st[0] + b->st[0]);
    out->st[1] = 0.5f * (a->st[1] + b->st[1]);
    out->lm[0] = 0.5f * (a->lm[0] + b->lm[0]);
    out->lm[1] = 0.5f * (a->lm[1] + b->lm[1]);
    out->normalValid = (a->normalValid && b->normalValid) ? qtrue : qfalse;
    if (out->normalValid) {
        for (int i = 0; i < 3; i++) {
            out->normal[i] = 0.5f * (a->normal[i] + b->normal[i]);
        }
        if (VectorNormalize(out->normal) <= 0.0001f) {
            out->normalValid = qfalse;
        }
    }
    for (int i = 0; i < 4; i++) {
        out->color[i] = (byte)(((int)a->color[i] + (int)b->color[i]) >> 1);
    }
    out->lightmapStamp = 0;
}

static void DX12_TransposePatchGrid(int width, int height, dx12_world_vertex_t ctrl[DX12_MAX_GRID_SIZE][DX12_MAX_GRID_SIZE])
{
    dx12_world_vertex_t temp;
    if (width > height) {
        for (int i = 0; i < height; i++) {
            for (int j = i + 1; j < width; j++) {
                if (j < height) {
                    temp = ctrl[j][i];
                    ctrl[j][i] = ctrl[i][j];
                    ctrl[i][j] = temp;
                } else {
                    ctrl[j][i] = ctrl[i][j];
                }
            }
        }
    } else {
        for (int i = 0; i < width; i++) {
            for (int j = i + 1; j < height; j++) {
                if (j < width) {
                    temp = ctrl[i][j];
                    ctrl[i][j] = ctrl[j][i];
                    ctrl[j][i] = temp;
                } else {
                    ctrl[i][j] = ctrl[j][i];
                }
            }
        }
    }
}

static void DX12_InvertPatchGrid(int width, int height, dx12_world_vertex_t ctrl[DX12_MAX_GRID_SIZE][DX12_MAX_GRID_SIZE])
{
    for (int i = 0; i < height; i++) {
        for (int j = 0; j < width / 2; j++) {
            dx12_world_vertex_t temp = ctrl[i][j];
            ctrl[i][j] = ctrl[i][width - 1 - j];
            ctrl[i][width - 1 - j] = temp;
        }
    }
}

static void DX12_InvertPatchErrorTable(float errorTable[2][DX12_MAX_GRID_SIZE], int width, int height)
{
    float copy[2][DX12_MAX_GRID_SIZE];
    memcpy(copy, errorTable, sizeof(copy));
    for (int i = 0; i < width; i++) {
        errorTable[1][i] = copy[0][i];
    }
    for (int i = 0; i < height; i++) {
        errorTable[0][i] = copy[1][height - 1 - i];
    }
}

static void DX12_PutPatchPointsOnCurve(dx12_world_vertex_t ctrl[DX12_MAX_GRID_SIZE][DX12_MAX_GRID_SIZE], int width, int height)
{
    dx12_world_vertex_t prev;
    dx12_world_vertex_t next;
    for (int i = 0; i < width; i++) {
        for (int j = 1; j < height; j += 2) {
            DX12_LerpWorldVertex(&ctrl[j][i], &ctrl[j + 1][i], &prev);
            DX12_LerpWorldVertex(&ctrl[j][i], &ctrl[j - 1][i], &next);
            DX12_LerpWorldVertex(&prev, &next, &ctrl[j][i]);
        }
    }
    for (int j = 0; j < height; j++) {
        for (int i = 1; i < width; i += 2) {
            DX12_LerpWorldVertex(&ctrl[j][i], &ctrl[j][i + 1], &prev);
            DX12_LerpWorldVertex(&ctrl[j][i], &ctrl[j][i - 1], &next);
            DX12_LerpWorldVertex(&prev, &next, &ctrl[j][i]);
        }
    }
}

static qboolean DX12_BuildPatchGrid(const dsurface_t *surface, const drawVert_t *drawVerts, int numDrawVerts, dx12_patch_grid_t *grid)
{
    static dx12_world_vertex_t ctrl[DX12_MAX_GRID_SIZE][DX12_MAX_GRID_SIZE];
    float errorTable[2][DX12_MAX_GRID_SIZE];

    if (!surface || !drawVerts || !grid) {
        return qfalse;
    }

    const int firstVert = LittleLong(surface->firstVert);
    int width = LittleLong(surface->patchWidth);
    int height = LittleLong(surface->patchHeight);

    if (width < 3 || height < 3 || width > DX12_MAX_PATCH_SIZE || height > DX12_MAX_PATCH_SIZE) {
        return qfalse;
    }
    if ((width & 1) == 0 || (height & 1) == 0 || firstVert < 0 || firstVert > numDrawVerts || width * height > numDrawVerts - firstVert) {
        return qfalse;
    }

    for (int i = 0; i < width; i++) {
        for (int j = 0; j < height; j++) {
            DX12_CopyWorldVertex(&ctrl[j][i], &drawVerts[firstVert + j * width + i]);
        }
    }

    float subdivide = LittleFloat(surface->subdivisions);
    const float baseSubdivide = DX12_SubdivisionValue();
    if (subdivide > 0.0f) {
        subdivide *= baseSubdivide / 10.0f;
    } else {
        subdivide = baseSubdivide;
    }
    if (subdivide < 0.5f) {
        subdivide = 0.5f;
    }

    for (int dir = 0; dir < 2; dir++) {
        for (int j = 0; j < DX12_MAX_GRID_SIZE; j++) {
            errorTable[dir][j] = 0.0f;
        }

        for (int j = 0; j + 2 < width; j += 2) {
            float maxLen = 0.0f;
            for (int i = 0; i < height; i++) {
                vec3_t midxyz;
                vec3_t midxyz2;
                vec3_t dirVector;
                vec3_t projected;
                for (int l = 0; l < 3; l++) {
                    midxyz[l] = (ctrl[i][j].xyz[l] + ctrl[i][j + 1].xyz[l] * 2.0f + ctrl[i][j + 2].xyz[l]) * 0.25f;
                }

                VectorSubtract(midxyz, ctrl[i][j].xyz, midxyz);
                VectorSubtract(ctrl[i][j + 2].xyz, ctrl[i][j].xyz, dirVector);
                if (VectorNormalize(dirVector) <= 0.0001f) {
                    continue;
                }
                const float d = DotProduct(midxyz, dirVector);
                VectorScale(dirVector, d, projected);
                VectorSubtract(midxyz, projected, midxyz2);
                const float len = VectorLengthSquared(midxyz2);
                if (len > maxLen) {
                    maxLen = len;
                }
            }

            maxLen = sqrtf(maxLen);
            if (maxLen < 0.1f) {
                errorTable[dir][j + 1] = 999.0f;
                continue;
            }
            if (width + 2 > DX12_MAX_GRID_SIZE) {
                errorTable[dir][j + 1] = 1.0f / maxLen;
                continue;
            }
            if (maxLen <= subdivide) {
                errorTable[dir][j + 1] = 1.0f / maxLen;
                continue;
            }

            errorTable[dir][j + 2] = 1.0f / maxLen;
            width += 2;
            for (int i = 0; i < height; i++) {
                dx12_world_vertex_t prev;
                dx12_world_vertex_t next;
                dx12_world_vertex_t mid;
                DX12_LerpWorldVertex(&ctrl[i][j], &ctrl[i][j + 1], &prev);
                DX12_LerpWorldVertex(&ctrl[i][j + 1], &ctrl[i][j + 2], &next);
                DX12_LerpWorldVertex(&prev, &next, &mid);
                for (int k = width - 1; k > j + 3; k--) {
                    ctrl[i][k] = ctrl[i][k - 2];
                }
                ctrl[i][j + 1] = prev;
                ctrl[i][j + 2] = mid;
                ctrl[i][j + 3] = next;
            }
            j -= 2;
        }

        DX12_TransposePatchGrid(width, height, ctrl);
        const int tmp = width;
        width = height;
        height = tmp;
    }

    DX12_PutPatchPointsOnCurve(ctrl, width, height);

    for (int i = 1; i < width - 1; i++) {
        if (errorTable[0][i] != 999.0f) {
            continue;
        }
        for (int j = i + 1; j < width; j++) {
            for (int k = 0; k < height; k++) {
                ctrl[k][j - 1] = ctrl[k][j];
            }
            errorTable[0][j - 1] = errorTable[0][j];
        }
        width--;
    }

    for (int i = 1; i < height - 1; i++) {
        if (errorTable[1][i] != 999.0f) {
            continue;
        }
        for (int j = i + 1; j < height; j++) {
            for (int k = 0; k < width; k++) {
                ctrl[j - 1][k] = ctrl[j][k];
            }
            errorTable[1][j - 1] = errorTable[1][j];
        }
        height--;
    }

    if (height > width) {
        DX12_TransposePatchGrid(width, height, ctrl);
        DX12_InvertPatchErrorTable(errorTable, width, height);
        const int tmp = width;
        width = height;
        height = tmp;
        DX12_InvertPatchGrid(width, height, ctrl);
    }

    if (width < 2 || height < 2 || width > DX12_MAX_GRID_SIZE || height > DX12_MAX_GRID_SIZE) {
        return qfalse;
    }

    grid->width = width;
    grid->height = height;
    grid->verts.resize((size_t)width * (size_t)height);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            grid->verts[(size_t)y * (size_t)width + (size_t)x] = ctrl[y][x];
        }
    }
    return qtrue;
}

static qboolean DX12_SurfaceBudget(const dsurface_t *surface, const dshader_t *shaders, int numShaders, const drawVert_t *drawVerts, const int *drawIndexes, int numDrawVerts, int numDrawIndexes, dx12_world_surface_budget_t *budget)
{
    const int surfaceType = LittleLong(surface->surfaceType);
    const int shaderNum = LittleLong(surface->shaderNum);
    const int firstVert = LittleLong(surface->firstVert);
    const int numVerts = LittleLong(surface->numVerts);
    const int firstIndex = LittleLong(surface->firstIndex);

    if (budget) {
        *budget = dx12_world_surface_budget_t();
    }

    if (!DX12_SurfaceTypeSupported(surfaceType) || DX12_SurfaceIsSkipped(shaders, numShaders, shaderNum)) {
        return qfalse;
    }
    if (firstVert < 0 || numVerts < 3 || firstVert > numDrawVerts || numVerts > numDrawVerts - firstVert) {
        return qfalse;
    }

    if (surfaceType == MST_PATCH) {
        dx12_patch_grid_t grid;
        if (!DX12_BuildPatchGrid(surface, drawVerts, numDrawVerts, &grid)) {
            return qfalse;
        }

        if (budget) {
            budget->extraVerts = (int)grid.verts.size();
            budget->numIndexes = (grid.width - 1) * (grid.height - 1) * 6;
        }
        return qtrue;
    }

    int numIndexes = LittleLong(surface->numIndexes);
    if (firstIndex < 0 || numIndexes < 3 || firstIndex > numDrawIndexes || numIndexes > numDrawIndexes - firstIndex) {
        return qfalse;
    }

    numIndexes -= numIndexes % 3;
    int validIndexes = 0;
    for (int i = 0; i + 2 < numIndexes; i += 3) {
        const int i0 = LittleLong(drawIndexes[firstIndex + i + 0]);
        const int i1 = LittleLong(drawIndexes[firstIndex + i + 1]);
        const int i2 = LittleLong(drawIndexes[firstIndex + i + 2]);
        if (DX12_SourceTriangleValid(drawVerts, numDrawVerts, firstVert, numVerts, i0, i1, i2)) {
            validIndexes += 3;
        }
    }

    if (budget) {
        budget->numIndexes = validIndexes;
    }
    return validIndexes > 0 ? qtrue : qfalse;
}

static qhandle_t DX12_ShaderForSurface(const dshader_t *shaders, int numShaders, int shaderNum)
{
    if (shaders && shaderNum >= 0 && shaderNum < numShaders && (shaders[shaderNum].shader[0] || shaders[shaderNum].fenceMaskImage[0])) {
        return DX12_RegisterShaderWithFallbackImage(shaders[shaderNum].shader, shaders[shaderNum].fenceMaskImage);
    }
    return dx12_whiteMaterial;
}

static int DX12_LightingShift()
{
    if (dx12_worldLightingShift >= 0) {
        return dx12_worldLightingShift;
    }

    cvar_t *mapOverbright = ri.Cvar_Get("r_mapOverBrightBits", "0", CVAR_ARCHIVE);
    cvar_t *overbright = ri.Cvar_Get("r_overBrightBits", "0", CVAR_ARCHIVE);
    int shift = (mapOverbright ? mapOverbright->integer : 0) - (overbright ? overbright->integer : 0);
    if (shift < 0) {
        shift = 0;
    }
    if (shift > 2) {
        shift = 2;
    }
    dx12_worldLightingShift = shift;
    return dx12_worldLightingShift;
}

static void DX12_ColorShiftLightingBytes(const byte in[3], byte out[3])
{
    const int shift = DX12_LightingShift();
    int r = (int)in[0] << shift;
    int g = (int)in[1] << shift;
    int b = (int)in[2] << shift;

    if ((r | g | b) > 255) {
        int maxValue = r > g ? r : g;
        maxValue = maxValue > b ? maxValue : b;
        if (maxValue > 0) {
            r = r * 255 / maxValue;
            g = g * 255 / maxValue;
            b = b * 255 / maxValue;
        }
    }

    out[0] = (byte)DX12_WorldClampFloat((float)r, 0.0f, 255.0f);
    out[1] = (byte)DX12_WorldClampFloat((float)g, 0.0f, 255.0f);
    out[2] = (byte)DX12_WorldClampFloat((float)b, 0.0f, 255.0f);
}

static qboolean DX12_SampleWorldLightmap(int lightmapNum, float s, float t, byte out[3])
{
    if (!out || lightmapNum < 0 || lightmapNum >= dx12_numWorldLightmaps || dx12_worldLightmaps.empty()) {
        return qfalse;
    }

    const int lightmapPixels = LIGHTMAP_SIZE * LIGHTMAP_SIZE;
    const size_t base = (size_t)lightmapNum * (size_t)lightmapPixels * 3u;
    if (base + (size_t)lightmapPixels * 3u > dx12_worldLightmaps.size()) {
        return qfalse;
    }

    const float fx = DX12_WorldClampFloat(s, 0.0f, 1.0f) * (float)(LIGHTMAP_SIZE - 1);
    const float fy = DX12_WorldClampFloat(t, 0.0f, 1.0f) * (float)(LIGHTMAP_SIZE - 1);
    const int x0 = (int)floorf(fx);
    const int y0 = (int)floorf(fy);
    const int x1 = x0 < LIGHTMAP_SIZE - 1 ? x0 + 1 : x0;
    const int y1 = y0 < LIGHTMAP_SIZE - 1 ? y0 + 1 : y0;
    const float tx = fx - (float)x0;
    const float ty = fy - (float)y0;

    byte shifted[4][3];
    const int coords[4][2] = {
        { x0, y0 },
        { x1, y0 },
        { x0, y1 },
        { x1, y1 }
    };
    for (int i = 0; i < 4; i++) {
        const size_t offset = base + ((size_t)coords[i][1] * LIGHTMAP_SIZE + (size_t)coords[i][0]) * 3u;
        DX12_ColorShiftLightingBytes(&dx12_worldLightmaps[offset], shifted[i]);
    }

    for (int c = 0; c < 3; c++) {
        const float top = (float)shifted[0][c] + ((float)shifted[1][c] - (float)shifted[0][c]) * tx;
        const float bottom = (float)shifted[2][c] + ((float)shifted[3][c] - (float)shifted[2][c]) * tx;
        out[c] = (byte)DX12_WorldClampFloat(top + (bottom - top) * ty, 0.0f, 255.0f);
    }
    return qtrue;
}

static void DX12_CopyWorldVertex(dx12_world_vertex_t *out, const drawVert_t *in)
{
    for (int i = 0; i < 3; i++) {
        out->xyz[i] = LittleFloat(in->xyz[i]);
    }
    out->st[0] = LittleFloat(in->st[0]);
    out->st[1] = LittleFloat(in->st[1]);
    out->lm[0] = LittleFloat(in->lightmap[0]);
    out->lm[1] = LittleFloat(in->lightmap[1]);
    out->normal[0] = LittleFloat(in->normal[0]);
    out->normal[1] = LittleFloat(in->normal[1]);
    out->normal[2] = LittleFloat(in->normal[2]);
    out->normalValid = VectorNormalize(out->normal) > 0.0001f ? qtrue : qfalse;
    out->color[0] = in->color[0];
    out->color[1] = in->color[1];
    out->color[2] = in->color[2];
    out->color[3] = in->color[3] ? in->color[3] : 255;
    out->lightmapStamp = 0;
}

static qboolean DX12_GeneratePatchSurface(const dsurface_t *surface, const drawVert_t *drawVerts, int numDrawVerts, int firstOutputVert, int firstOutputIndex, int expectedVerts, int expectedIndexes)
{
    dx12_patch_grid_t grid;
    if (!DX12_BuildPatchGrid(surface, drawVerts, numDrawVerts, &grid) || (int)grid.verts.size() != expectedVerts) {
        return qfalse;
    }

    for (int i = 0; i < expectedVerts; i++) {
        dx12_worldVerts[firstOutputVert + i] = grid.verts[(size_t)i];
    }

    int index = firstOutputIndex;
    for (int y = 0; y + 1 < grid.height; y++) {
        for (int x = 0; x + 1 < grid.width; x++) {
            const int v1 = firstOutputVert + y * grid.width + x + 1;
            const int v2 = v1 - 1;
            const int v3 = v2 + grid.width;
            const int v4 = v3 + 1;
            if (index + 6 > firstOutputIndex + expectedIndexes) {
                return qfalse;
            }
            dx12_worldIndexes[index++] = v2;
            dx12_worldIndexes[index++] = v3;
            dx12_worldIndexes[index++] = v1;
            dx12_worldIndexes[index++] = v1;
            dx12_worldIndexes[index++] = v3;
            dx12_worldIndexes[index++] = v4;
        }
    }

    return index == firstOutputIndex + expectedIndexes ? qtrue : qfalse;
}

static void DX12_ModulateWorldVertexLight(dx12_world_vertex_t *vertex, const byte light[3])
{
    if (!vertex || !light) {
        return;
    }
    for (int c = 0; c < 3; c++) {
        vertex->color[c] = (byte)DX12_WorldClampFloat(((float)vertex->color[c] * (float)light[c]) / 255.0f, 0.0f, 255.0f);
    }
}

static void DX12_ApplySurfaceLightmap(dx12_world_surface_t *surface, int lightmapNum)
{
    if (!surface || surface->numIndexes <= 0 || lightmapNum < 0 || !dx12_worldIndexes || !dx12_worldVerts) {
        return;
    }

    const int stamp = ++dx12_worldLightmapStamp;
    if (dx12_worldLightmapStamp <= 0) {
        dx12_worldLightmapStamp = 1;
    }
    for (int i = 0; i < surface->numIndexes; i++) {
        const int index = dx12_worldIndexes[surface->firstIndex + i];
        if (index < 0 || index >= dx12_numWorldVerts) {
            continue;
        }

        byte light[3];
        dx12_world_vertex_t *vertex = &dx12_worldVerts[index];
        if (vertex->lightmapStamp == stamp) {
            continue;
        }
        if (DX12_SampleWorldLightmap(lightmapNum, vertex->lm[0], vertex->lm[1], light)) {
            DX12_ModulateWorldVertexLight(vertex, light);
            vertex->lightmapStamp = stamp;
        }
    }
}

static int DX12_TerrainShaderNum(const cTerraPatch_t *patch)
{
    return (int)(unsigned short)LittleShort((short)patch->iShader);
}

static qboolean DX12_TerrainPatchUsable(const cTerraPatch_t *patch, const dshader_t *shaders, int numShaders)
{
    if (!patch) {
        return qfalse;
    }
    return DX12_SurfaceIsSkipped(shaders, numShaders, DX12_TerrainShaderNum(patch)) ? qfalse : qtrue;
}

static float DX12_Bilerp(float a, float b, float c, float d, float u, float v)
{
    const float iu = 1.0f - u;
    const float iv = 1.0f - v;
    return a * iu * iv + b * iu * v + c * u * iv + d * u * v;
}

struct dx12_terrain_grid_point_t {
    int x = 0;
    int y = 0;
};

static int DX12_TerrainUnpackedVarnodeFlags(const cTerraPatch_t *patch, int tree, int node)
{
    if (!patch || tree < 0 || tree >= 2 || node < 0 || node >= MAX_TERRAIN_VARNODES) {
        return 0;
    }

    const unsigned short raw = (unsigned short)LittleShort((short)patch->varTree[tree][node].flags);
    return (raw >> 12) & 0x0f;
}

static int DX12_TerrainGridVertex(int firstOutputVert, dx12_terrain_grid_point_t point)
{
    if (point.x < 0 || point.x > 8 || point.y < 0 || point.y > 8) {
        return -1;
    }
    return firstOutputVert + point.y * 9 + point.x;
}

static void DX12_EmitTerrainTriangle(
    int firstOutputVert,
    int *index,
    dx12_terrain_grid_point_t p0,
    dx12_terrain_grid_point_t p1,
    dx12_terrain_grid_point_t p2)
{
    if (!index) {
        return;
    }

    const int v0 = DX12_TerrainGridVertex(firstOutputVert, p0);
    const int v1 = DX12_TerrainGridVertex(firstOutputVert, p1);
    const int v2 = DX12_TerrainGridVertex(firstOutputVert, p2);
    if (v0 < 0 || v1 < 0 || v2 < 0 || v0 == v1 || v1 == v2 || v0 == v2) {
        return;
    }

    dx12_worldIndexes[(*index)++] = v0;
    dx12_worldIndexes[(*index)++] = v1;
    dx12_worldIndexes[(*index)++] = v2;
}

static void DX12_GenerateTerrainTriTree(
    const cTerraPatch_t *patch,
    int tree,
    int node,
    int lod,
    dx12_terrain_grid_point_t p0,
    dx12_terrain_grid_point_t p1,
    dx12_terrain_grid_point_t p2,
    int firstOutputVert,
    int *index)
{
    if (lod >= 6 || node >= MAX_TERRAIN_VARNODES) {
        DX12_EmitTerrainTriangle(firstOutputVert, index, p0, p1, p2);
        return;
    }

    const int flags = DX12_TerrainUnpackedVarnodeFlags(patch, tree, node);
    const dx12_terrain_grid_point_t mid = {
        (p0.x + p1.x) >> 1,
        (p0.y + p1.y) >> 1
    };

    if (!(flags & 2)) {
        DX12_GenerateTerrainTriTree(patch, tree, node * 2 + 1, lod + 1, p1, p2, mid, firstOutputVert, index);
    }
    if (!(flags & 1)) {
        DX12_GenerateTerrainTriTree(patch, tree, node * 2 + 2, lod + 1, p2, p0, mid, firstOutputVert, index);
    }
}

static int DX12_GenerateTerrainPatch(const cTerraPatch_t *patch, int firstOutputVert, int firstOutputIndex)
{
    const float x0 = (float)((int)((signed char)patch->x) << 6);
    const float y0 = (float)((int)((signed char)patch->y) << 6);
    const float z0 = (float)LittleShort(patch->iBaseHeight);
    float texCoord[2][2][2];

    for (int x = 0; x < 2; x++) {
        for (int y = 0; y < 2; y++) {
            texCoord[x][y][0] = LittleFloat(patch->texCoord[x][y][0]);
            texCoord[x][y][1] = LittleFloat(patch->texCoord[x][y][1]);
        }
    }

    for (int y = 0; y < 9; y++) {
        const float v = (float)y / 8.0f;
        for (int x = 0; x < 9; x++) {
            const float u = (float)x / 8.0f;
            dx12_world_vertex_t *out = &dx12_worldVerts[firstOutputVert + y * 9 + x];
            out->xyz[0] = x0 + (float)x * 64.0f;
            out->xyz[1] = y0 + (float)y * 64.0f;
            out->xyz[2] = z0 + (float)patch->heightmap[y * 9 + x] * 2.0f;
            out->st[0] = DX12_Bilerp(texCoord[0][0][0], texCoord[0][1][0], texCoord[1][0][0], texCoord[1][1][0], u, v);
            out->st[1] = DX12_Bilerp(texCoord[0][0][1], texCoord[0][1][1], texCoord[1][0][1], texCoord[1][1][1], u, v);
            out->lm[0] = ((float)patch->s + 0.5f + (float)x * (float)patch->lmapScale) / (float)LIGHTMAP_SIZE;
            out->lm[1] = ((float)patch->t + 0.5f + (float)y * (float)patch->lmapScale) / (float)LIGHTMAP_SIZE;
            out->normalValid = qfalse;
            out->color[0] = 255;
            out->color[1] = 255;
            out->color[2] = 255;
            out->color[3] = 255;
            out->lightmapStamp = 0;
        }
    }

    int index = firstOutputIndex;
    const qboolean flip = (patch->flags & TERPATCH_FLIP) ? qtrue : qfalse;
    const qboolean neighbor = (patch->flags & TERPATCH_NEIGHBOR) ? qtrue : qfalse;
    dx12_terrain_grid_point_t t0[3];
    dx12_terrain_grid_point_t t1[3];

    if (!neighbor) {
        if (flip) {
            t0[0] = { 0, 0 };
            t0[1] = { 8, 8 };
            t1[0] = { 8, 8 };
            t1[1] = { 0, 0 };
        } else {
            t0[0] = { 8, 8 };
            t0[1] = { 0, 0 };
            t1[0] = { 0, 0 };
            t1[1] = { 8, 8 };
        }
        t0[2] = { 0, 8 };
        t1[2] = { 8, 0 };
    } else {
        if (flip) {
            t0[0] = { 0, 8 };
            t0[1] = { 8, 0 };
            t1[0] = { 8, 0 };
            t1[1] = { 0, 8 };
        } else {
            t0[0] = { 8, 0 };
            t0[1] = { 0, 8 };
            t1[0] = { 0, 8 };
            t1[1] = { 8, 0 };
        }
        t0[2] = { 8, 8 };
        t1[2] = { 0, 0 };
    }

    DX12_GenerateTerrainTriTree(patch, 0, 0, 0, t0[0], t0[1], t0[2], firstOutputVert, &index);
    DX12_GenerateTerrainTriTree(patch, 1, 0, 0, t1[0], t1[1], t1[2], firstOutputVert, &index);
    return index - firstOutputIndex;
}

static void DX12_ApplyTerrainLightmap(dx12_world_surface_t *surface, const cTerraPatch_t *patch)
{
    if (!surface || !patch || patch->lmapScale <= 0) {
        return;
    }
    DX12_ApplySurfaceLightmap(surface, (int)(unsigned short)LittleShort((short)patch->iLightMap));
}

static void DX12_ResetWorldVisibilityData()
{
    dx12_worldPlanes.clear();
    dx12_worldNodes.clear();
    dx12_worldLeafs.clear();
    dx12_worldLeafSurfaces.clear();
    dx12_worldTerrainIndexes.clear();
    dx12_worldStaticModelIndexes.clear();
    dx12_worldVisData.clear();
    dx12_worldNoVisData.clear();
    dx12_worldVisibleSurfaces.clear();
    dx12_worldVisibleStaticModels.clear();
    dx12_worldNumClusters = 0;
    dx12_worldClusterBytes = 0;
    dx12_worldVisibilityFrame = 0;
    dx12_worldVisibilityActive = qfalse;
    dx12_stats.worldPvsCluster = -1;
    dx12_stats.worldPvsSurfaces = 0;
    dx12_stats.worldPvsStaticModels = 0;
}

static qboolean DX12_LoadWorldPlanes(const void *fileBuffer, long fileLength, const lump_t *planeLump)
{
    if (!DX12_ValidateLump(planeLump, fileLength, sizeof(dplane_t), "planes")) {
        return qfalse;
    }

    const dplane_t *planes = (const dplane_t *)((const byte *)fileBuffer + planeLump->fileofs);
    const int numPlanes = planeLump->filelen / (int)sizeof(dplane_t);
    dx12_worldPlanes.resize((size_t)numPlanes);
    for (int i = 0; i < numPlanes; i++) {
        for (int axis = 0; axis < 3; axis++) {
            dx12_worldPlanes[(size_t)i].normal[axis] = LittleFloat(planes[i].normal[axis]);
        }
        dx12_worldPlanes[(size_t)i].dist = LittleFloat(planes[i].dist);
    }
    return qtrue;
}

static qboolean DX12_LoadWorldNodes(const void *fileBuffer, long fileLength, const lump_t *nodeLump)
{
    if (!DX12_ValidateLump(nodeLump, fileLength, sizeof(dnode_t), "nodes")) {
        return qfalse;
    }

    const dnode_t *nodes = (const dnode_t *)((const byte *)fileBuffer + nodeLump->fileofs);
    const int numNodes = nodeLump->filelen / (int)sizeof(dnode_t);
    dx12_worldNodes.resize((size_t)numNodes);
    for (int i = 0; i < numNodes; i++) {
        dx12_worldNodes[(size_t)i].planeNum = LittleLong(nodes[i].planeNum);
        dx12_worldNodes[(size_t)i].children[0] = LittleLong(nodes[i].children[0]);
        dx12_worldNodes[(size_t)i].children[1] = LittleLong(nodes[i].children[1]);
    }
    return qtrue;
}

static qboolean DX12_LoadWorldLeafSurfaces(const void *fileBuffer, long fileLength, const lump_t *leafSurfaceLump)
{
    if (!DX12_ValidateLump(leafSurfaceLump, fileLength, sizeof(int), "leafsurfaces")) {
        return qfalse;
    }

    const int *leafSurfaces = (const int *)((const byte *)fileBuffer + leafSurfaceLump->fileofs);
    const int numLeafSurfaces = leafSurfaceLump->filelen / (int)sizeof(int);
    dx12_worldLeafSurfaces.resize((size_t)numLeafSurfaces);
    for (int i = 0; i < numLeafSurfaces; i++) {
        dx12_worldLeafSurfaces[(size_t)i] = LittleLong(leafSurfaces[i]);
    }
    return qtrue;
}

static void DX12_StoreWorldLeaf(int index, int cluster, int area, int firstLeafSurface, int numLeafSurfaces, int firstTerraPatch, int numTerraPatches, int firstStaticModel, int numStaticModels)
{
    dx12_world_bsp_leaf_t &leaf = dx12_worldLeafs[(size_t)index];
    leaf.cluster = cluster;
    leaf.area = area;
    leaf.firstLeafSurface = firstLeafSurface;
    leaf.numLeafSurfaces = numLeafSurfaces;
    leaf.firstTerraPatch = firstTerraPatch;
    leaf.numTerraPatches = numTerraPatches;
    leaf.firstStaticModel = firstStaticModel;
    leaf.numStaticModels = numStaticModels;
    if (cluster >= dx12_worldNumClusters) {
        dx12_worldNumClusters = cluster + 1;
    }
}

static qboolean DX12_LoadWorldLeafs(const void *fileBuffer, long fileLength, const lump_t *leafLump, int bspVersion)
{
    if (bspVersion > BSP_BETA_VERSION) {
        if (!DX12_ValidateLump(leafLump, fileLength, sizeof(dleaf_t), "leafs")) {
            return qfalse;
        }

        const dleaf_t *leafs = (const dleaf_t *)((const byte *)fileBuffer + leafLump->fileofs);
        const int numLeafs = leafLump->filelen / (int)sizeof(dleaf_t);
        dx12_worldLeafs.resize((size_t)numLeafs);
        for (int i = 0; i < numLeafs; i++) {
            DX12_StoreWorldLeaf(
                i,
                LittleLong(leafs[i].cluster),
                LittleLong(leafs[i].area),
                LittleLong(leafs[i].firstLeafSurface),
                LittleLong(leafs[i].numLeafSurfaces),
                LittleLong(leafs[i].firstTerraPatch),
                LittleLong(leafs[i].numTerraPatches),
                LittleLong(leafs[i].firstStaticModel),
                LittleLong(leafs[i].numStaticModels));
        }
    } else {
        if (!DX12_ValidateLump(leafLump, fileLength, sizeof(dleaf_t_ver17), "leafs17")) {
            return qfalse;
        }

        const dleaf_t_ver17 *leafs = (const dleaf_t_ver17 *)((const byte *)fileBuffer + leafLump->fileofs);
        const int numLeafs = leafLump->filelen / (int)sizeof(dleaf_t_ver17);
        dx12_worldLeafs.resize((size_t)numLeafs);
        for (int i = 0; i < numLeafs; i++) {
            DX12_StoreWorldLeaf(
                i,
                LittleLong(leafs[i].cluster),
                LittleLong(leafs[i].area),
                LittleLong(leafs[i].firstLeafSurface),
                LittleLong(leafs[i].numLeafSurfaces),
                LittleLong(leafs[i].firstTerraPatch),
                LittleLong(leafs[i].numTerraPatches),
                0,
                0);
        }
    }

    return !dx12_worldLeafs.empty() ? qtrue : qfalse;
}

static void DX12_LoadWorldShortIndexLump(const void *fileBuffer, long fileLength, const lump_t *lump, const char *name, std::vector<int> &out)
{
    out.clear();
    if (!lump || lump->filelen <= 0) {
        return;
    }
    if (!DX12_ValidateLump(lump, fileLength, sizeof(short), name)) {
        return;
    }

    const short *src = (const short *)((const byte *)fileBuffer + lump->fileofs);
    const int count = lump->filelen / (int)sizeof(short);
    out.resize((size_t)count);
    for (int i = 0; i < count; i++) {
        out[(size_t)i] = LittleShort(src[i]);
    }
}

static void DX12_LoadWorldLightmaps(const void *fileBuffer, long fileLength, const lump_t *lightmapLump)
{
    dx12_worldLightmaps.clear();
    dx12_numWorldLightmaps = 0;
    dx12_worldLightingShift = -1;
    dx12_worldLightmapStamp = 1;

    if (!fileBuffer || !lightmapLump || lightmapLump->filelen <= 0) {
        return;
    }
    if (!DX12_ValidateLump(lightmapLump, fileLength, 1, "lightmaps")) {
        return;
    }

    const int lightmapBytes = LIGHTMAP_SIZE * LIGHTMAP_SIZE * 3;
    if (lightmapLump->filelen < lightmapBytes || (lightmapLump->filelen % lightmapBytes) != 0) {
        ri.Printf(PRINT_WARNING, "DX12: bad BSP lightmap lump size\n");
        return;
    }

    dx12_numWorldLightmaps = lightmapLump->filelen / lightmapBytes;
    const byte *src = (const byte *)fileBuffer + lightmapLump->fileofs;
    dx12_worldLightmaps.assign(src, src + lightmapLump->filelen);
}

static void DX12_LoadWorldVisibilityBytes(const void *fileBuffer, long fileLength, const lump_t *visibilityLump)
{
    dx12_worldVisData.clear();
    if (!visibilityLump || visibilityLump->filelen <= 0 || !DX12_ValidateLump(visibilityLump, fileLength, sizeof(byte), "visibility")) {
        dx12_worldClusterBytes = (dx12_worldNumClusters + 7) >> 3;
        dx12_worldNoVisData.assign((size_t)(dx12_worldClusterBytes > 0 ? dx12_worldClusterBytes : 1), 0xff);
        return;
    }

    if (visibilityLump->filelen < 8) {
        ri.Printf(PRINT_WARNING, "DX12: BSP visibility lump is too small, disabling PVS\n");
        dx12_worldClusterBytes = (dx12_worldNumClusters + 7) >> 3;
        dx12_worldNoVisData.assign((size_t)(dx12_worldClusterBytes > 0 ? dx12_worldClusterBytes : 1), 0xff);
        return;
    }

    const byte *buf = (const byte *)fileBuffer + visibilityLump->fileofs;
    const int visClusters = LittleLong(((const int *)buf)[0]);
    const int clusterBytes = LittleLong(((const int *)buf)[1]);
    if (visClusters <= 0 || clusterBytes <= 0 || (size_t)(visibilityLump->filelen - 8) < (size_t)visClusters * (size_t)clusterBytes) {
        ri.Printf(PRINT_WARNING, "DX12: bad BSP visibility header, disabling PVS\n");
        dx12_worldClusterBytes = (dx12_worldNumClusters + 7) >> 3;
        dx12_worldNoVisData.assign((size_t)(dx12_worldClusterBytes > 0 ? dx12_worldClusterBytes : 1), 0xff);
        return;
    }

    dx12_worldNumClusters = visClusters;
    dx12_worldClusterBytes = clusterBytes;
    dx12_worldNoVisData.assign((size_t)clusterBytes, 0xff);
    dx12_worldVisData.resize((size_t)visClusters * (size_t)clusterBytes);
    memcpy(dx12_worldVisData.data(), buf + 8, dx12_worldVisData.size());
}

static void DX12_LoadWorldVisibility(const void *fileBuffer, long fileLength, dheader_t *header, int bspVersion)
{
    DX12_ResetWorldVisibilityData();
    if (!fileBuffer || fileLength <= 0 || !header) {
        return;
    }

    const lump_t *planeLump = Q_GetLumpByVersion(header, LUMP_PLANES);
    const lump_t *nodeLump = Q_GetLumpByVersion(header, LUMP_NODES);
    const lump_t *leafLump = Q_GetLumpByVersion(header, LUMP_LEAFS);
    const lump_t *leafSurfaceLump = Q_GetLumpByVersion(header, LUMP_LEAFSURFACES);
    const lump_t *visibilityLump = Q_GetLumpByVersion(header, LUMP_VISIBILITY);
    const lump_t *terrainIndexLump = Q_GetLumpByVersion(header, LUMP_TERRAININDEXES);
    const lump_t *staticModelIndexLump = Q_GetLumpByVersion(header, LUMP_STATICMODELINDEXES);
    const lump_t *staticModelDefLump = Q_GetLumpByVersion(header, LUMP_STATICMODELDEF);

    if (!DX12_LoadWorldPlanes(fileBuffer, fileLength, planeLump) ||
        !DX12_LoadWorldNodes(fileBuffer, fileLength, nodeLump) ||
        !DX12_LoadWorldLeafSurfaces(fileBuffer, fileLength, leafSurfaceLump) ||
        !DX12_LoadWorldLeafs(fileBuffer, fileLength, leafLump, bspVersion)) {
        DX12_ResetWorldVisibilityData();
        return;
    }

    DX12_LoadWorldShortIndexLump(fileBuffer, fileLength, terrainIndexLump, "terrainindexes", dx12_worldTerrainIndexes);
    if (bspVersion > BSP_BETA_VERSION) {
        DX12_LoadWorldShortIndexLump(fileBuffer, fileLength, staticModelIndexLump, "staticmodelindexes", dx12_worldStaticModelIndexes);
        if (staticModelDefLump && staticModelDefLump->filelen > 0 && DX12_ValidateLump(staticModelDefLump, fileLength, sizeof(cStaticModel_t), "static model defs")) {
            dx12_worldVisibleStaticModels.assign((size_t)(staticModelDefLump->filelen / (int)sizeof(cStaticModel_t)), 1);
        }
    }
    DX12_LoadWorldVisibilityBytes(fileBuffer, fileLength, visibilityLump);
    dx12_worldVisibleSurfaces.assign((size_t)dx12_numWorldSurfaces, 1);

    ri.Printf(PRINT_ALL, "DX12: loaded BSP visibility (%d clusters, %d leaves, %d leafsurfs)\n",
        dx12_worldNumClusters, (int)dx12_worldLeafs.size(), (int)dx12_worldLeafSurfaces.size());
}

static int DX12_WorldPointLeafnum(const vec3_t point)
{
    if (dx12_worldNodes.empty() || dx12_worldPlanes.empty()) {
        return -1;
    }

    int nodeIndex = 0;
    while (nodeIndex >= 0) {
        if ((size_t)nodeIndex >= dx12_worldNodes.size()) {
            return -1;
        }

        const dx12_world_bsp_node_t *node = &dx12_worldNodes[(size_t)nodeIndex];
        if (node->planeNum < 0 || (size_t)node->planeNum >= dx12_worldPlanes.size()) {
            return -1;
        }

        const dx12_world_bsp_plane_t *plane = &dx12_worldPlanes[(size_t)node->planeNum];
        const float distance = DotProduct(point, plane->normal) - plane->dist;
        nodeIndex = node->children[distance > 0.0f ? 0 : 1];
    }

    const int leafIndex = -1 - nodeIndex;
    if (leafIndex < 0 || (size_t)leafIndex >= dx12_worldLeafs.size()) {
        return -1;
    }
    return leafIndex;
}

static const byte *DX12_WorldClusterPvs(int cluster)
{
    if (cluster < 0 || cluster >= dx12_worldNumClusters || dx12_worldClusterBytes <= 0 || dx12_worldVisData.empty()) {
        return dx12_worldNoVisData.empty() ? NULL : dx12_worldNoVisData.data();
    }

    const size_t offset = (size_t)cluster * (size_t)dx12_worldClusterBytes;
    if (offset + (size_t)dx12_worldClusterBytes > dx12_worldVisData.size()) {
        return dx12_worldNoVisData.empty() ? NULL : dx12_worldNoVisData.data();
    }
    return dx12_worldVisData.data() + offset;
}

static qboolean DX12_WorldAreaMasked(const refdef_t *fd, int area)
{
    if (!fd || area < 0 || area >= MAX_MAP_AREA_BYTES * 8) {
        return qfalse;
    }
    return (fd->areamask[area >> 3] & (1 << (area & 7))) ? qtrue : qfalse;
}

qboolean DX12_WorldPointVisibleFromView(const refdef_t *fd, const vec3_t point)
{
    if (!fd || !point || !DX12_WorldPvsEnabled() || dx12_worldLeafs.empty() || dx12_worldNodes.empty() || dx12_worldClusterBytes <= 0) {
        return qtrue;
    }

    const int viewLeafIndex = DX12_WorldPointLeafnum(fd->vieworg);
    const int pointLeafIndex = DX12_WorldPointLeafnum(point);
    if (viewLeafIndex < 0 || pointLeafIndex < 0 || (size_t)viewLeafIndex >= dx12_worldLeafs.size() || (size_t)pointLeafIndex >= dx12_worldLeafs.size()) {
        return qtrue;
    }

    const dx12_world_bsp_leaf_t *viewLeaf = &dx12_worldLeafs[(size_t)viewLeafIndex];
    const dx12_world_bsp_leaf_t *pointLeaf = &dx12_worldLeafs[(size_t)pointLeafIndex];
    if (DX12_WorldAreaMasked(fd, pointLeaf->area)) {
        return qfalse;
    }
    if (viewLeaf->cluster < 0 || pointLeaf->cluster < 0 || pointLeaf->cluster >= dx12_worldNumClusters) {
        return qtrue;
    }

    const byte *vis = DX12_WorldClusterPvs(viewLeaf->cluster);
    if (!vis) {
        return qtrue;
    }

    return (vis[pointLeaf->cluster >> 3] & (1 << (pointLeaf->cluster & 7))) ? qtrue : qfalse;
}

static void DX12_WorldSetAllVisible(const refdef_t *fd, int cluster)
{
    (void)fd;
    dx12_worldVisibleSurfaces.assign((size_t)dx12_numWorldSurfaces, 1);
    if (!dx12_worldVisibleStaticModels.empty()) {
        std::fill(dx12_worldVisibleStaticModels.begin(), dx12_worldVisibleStaticModels.end(), (byte)1);
    }
    dx12_worldVisibilityFrame = dx12_stats.frameNumber;
    dx12_worldVisibilityActive = qfalse;
    dx12_stats.worldPvsCluster = cluster;
    dx12_stats.worldPvsSurfaces = dx12_numWorldSurfaces;
    dx12_stats.worldPvsStaticModels = (int)dx12_worldVisibleStaticModels.size();
}

static void DX12_MarkWorldSurfaceVisible(int sourceSurface, int *visibleSurfaces)
{
    if (!dx12_worldSurfaceLookup || sourceSurface < 0 || sourceSurface >= dx12_numSourceWorldSurfaces) {
        return;
    }

    const int surfaceIndex = dx12_worldSurfaceLookup[sourceSurface];
    if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces || (size_t)surfaceIndex >= dx12_worldVisibleSurfaces.size()) {
        return;
    }

    if (!dx12_worldVisibleSurfaces[(size_t)surfaceIndex]) {
        dx12_worldVisibleSurfaces[(size_t)surfaceIndex] = 1;
        if (visibleSurfaces) {
            (*visibleSurfaces)++;
        }
    }
}

static void DX12_MarkWorldTerrainVisible(int sourceTerrainPatch, int *visibleSurfaces)
{
    if (sourceTerrainPatch < 0 || (size_t)sourceTerrainPatch >= dx12_worldTerrainSurfaceLookup.size()) {
        return;
    }

    const int surfaceIndex = dx12_worldTerrainSurfaceLookup[(size_t)sourceTerrainPatch];
    if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces || (size_t)surfaceIndex >= dx12_worldVisibleSurfaces.size()) {
        return;
    }

    if (!dx12_worldVisibleSurfaces[(size_t)surfaceIndex]) {
        dx12_worldVisibleSurfaces[(size_t)surfaceIndex] = 1;
        if (visibleSurfaces) {
            (*visibleSurfaces)++;
        }
    }
}

static void DX12_MarkWorldStaticModelVisible(int sourceStaticModel, int *visibleStaticModels)
{
    if (sourceStaticModel < 0 || (size_t)sourceStaticModel >= dx12_worldVisibleStaticModels.size()) {
        return;
    }

    if (!dx12_worldVisibleStaticModels[(size_t)sourceStaticModel]) {
        dx12_worldVisibleStaticModels[(size_t)sourceStaticModel] = 1;
        if (visibleStaticModels) {
            (*visibleStaticModels)++;
        }
    }
}

static void DX12_MarkLeafVisible(const refdef_t *fd, const dx12_world_bsp_leaf_t *leaf, int *visibleSurfaces, int *visibleStaticModels)
{
    if (!leaf) {
        return;
    }

    for (int i = 0; i < leaf->numLeafSurfaces; i++) {
        const int index = leaf->firstLeafSurface + i;
        if (index < 0 || (size_t)index >= dx12_worldLeafSurfaces.size()) {
            continue;
        }
        DX12_MarkWorldSurfaceVisible(dx12_worldLeafSurfaces[(size_t)index], visibleSurfaces);
    }

    if (DX12_ShouldRenderTerrain(fd)) {
        for (int i = 0; i < leaf->numTerraPatches; i++) {
            const int index = leaf->firstTerraPatch + i;
            if (index < 0 || (size_t)index >= dx12_worldTerrainIndexes.size()) {
                continue;
            }
            DX12_MarkWorldTerrainVisible(dx12_worldTerrainIndexes[(size_t)index], visibleSurfaces);
        }
    }

    for (int i = 0; i < leaf->numStaticModels; i++) {
        const int index = leaf->firstStaticModel + i;
        if (index < 0 || (size_t)index >= dx12_worldStaticModelIndexes.size()) {
            continue;
        }
        DX12_MarkWorldStaticModelVisible(dx12_worldStaticModelIndexes[(size_t)index], visibleStaticModels);
    }
}

static void DX12_UpdateWorldVisibility(const refdef_t *fd)
{
    if (dx12_worldVisibilityFrame == dx12_stats.frameNumber) {
        return;
    }

    if (!fd || !DX12_WorldPvsEnabled() || dx12_worldLeafs.empty() || dx12_worldNodes.empty() || dx12_worldClusterBytes <= 0) {
        DX12_WorldSetAllVisible(fd, -1);
        return;
    }

    const int viewLeafIndex = DX12_WorldPointLeafnum(fd->vieworg);
    if (viewLeafIndex < 0 || (size_t)viewLeafIndex >= dx12_worldLeafs.size()) {
        DX12_WorldSetAllVisible(fd, -1);
        return;
    }

    const dx12_world_bsp_leaf_t *viewLeaf = &dx12_worldLeafs[(size_t)viewLeafIndex];
    const int viewCluster = viewLeaf->cluster;
    const byte *vis = DX12_WorldClusterPvs(viewCluster);
    if (!vis || viewCluster < 0) {
        DX12_WorldSetAllVisible(fd, viewCluster);
        return;
    }

    dx12_worldVisibleSurfaces.assign((size_t)dx12_numWorldSurfaces, 0);
    if (!dx12_worldVisibleStaticModels.empty()) {
        std::fill(dx12_worldVisibleStaticModels.begin(), dx12_worldVisibleStaticModels.end(), (byte)0);
    }

    int visibleSurfaces = 0;
    int visibleStaticModels = 0;
    for (size_t i = 0; i < dx12_worldLeafs.size(); i++) {
        const dx12_world_bsp_leaf_t *leaf = &dx12_worldLeafs[i];
        const int cluster = leaf->cluster;
        if (cluster < 0 || cluster >= dx12_worldNumClusters) {
            continue;
        }
        if (!(vis[cluster >> 3] & (1 << (cluster & 7)))) {
            continue;
        }
        if (DX12_WorldAreaMasked(fd, leaf->area)) {
            continue;
        }
        DX12_MarkLeafVisible(fd, leaf, &visibleSurfaces, &visibleStaticModels);
    }

    if (DX12_ShouldRenderTerrain(fd) && dx12_worldTerrainIndexes.empty()) {
        for (size_t i = 0; i < dx12_worldTerrainSurfaceLookup.size(); i++) {
            DX12_MarkWorldTerrainVisible((int)i, &visibleSurfaces);
        }
    }
    if (dx12_worldStaticModelIndexes.empty() && !dx12_worldVisibleStaticModels.empty()) {
        std::fill(dx12_worldVisibleStaticModels.begin(), dx12_worldVisibleStaticModels.end(), (byte)1);
        visibleStaticModels = (int)dx12_worldVisibleStaticModels.size();
    }

    dx12_worldVisibilityFrame = dx12_stats.frameNumber;
    dx12_worldVisibilityActive = qtrue;
    dx12_stats.worldPvsCluster = viewCluster;
    dx12_stats.worldPvsSurfaces = visibleSurfaces;
    dx12_stats.worldPvsStaticModels = visibleStaticModels;
}

static qboolean DX12_WorldSurfaceVisible(int surfaceIndex)
{
    if (!dx12_worldVisibilityActive || dx12_worldVisibilityFrame != dx12_stats.frameNumber) {
        return qtrue;
    }
    if (surfaceIndex < 0 || (size_t)surfaceIndex >= dx12_worldVisibleSurfaces.size()) {
        return qtrue;
    }
    return dx12_worldVisibleSurfaces[(size_t)surfaceIndex] ? qtrue : qfalse;
}

static qboolean DX12_WorldSurfaceDrawableForView(const refdef_t *fd, const dx12_world_surface_t *surface)
{
    if (!surface) {
        return qfalse;
    }
    if (surface->sourceTerrainPatch >= 0 && !DX12_ShouldRenderTerrain(fd)) {
        return qfalse;
    }
    if (fd && surface->facePlaneValid && DX12_WorldFacePlaneCullEnabled()) {
        dx12_material_t *material = DX12_MaterialForHandle(surface->hShader);
        if (!material || !material->twoSided) {
            const float d = DotProduct(fd->vieworg, surface->facePlaneNormal);
            if (d < surface->facePlaneDist - 8.0f) {
                return qfalse;
            }
        }
    }
    return qtrue;
}

static qboolean DX12_WorldGpuBatchVisible(const refdef_t *fd, const dx12_world_gpu_batch_t *batch)
{
    if (!batch || !dx12_worldVisibilityActive || dx12_worldVisibilityFrame != dx12_stats.frameNumber) {
        return qtrue;
    }

    for (int i = 0; i < batch->numSurfaces; i++) {
        const int surfaceIndex = batch->firstSurface + i;
        if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces) {
            continue;
        }
        if (DX12_WorldSurfaceDrawableForView(fd, &dx12_worldSurfaces[surfaceIndex]) && DX12_WorldSurfaceVisible(surfaceIndex)) {
            return qtrue;
        }
    }
    return qfalse;
}

static void DX12_DrawWorldGpuIndexRange(int firstIndex, int numIndexes)
{
    if (firstIndex < 0 || numIndexes < 3) {
        return;
    }

    dx12.commandList->DrawIndexedInstanced((UINT)numIndexes, 1, (UINT)firstIndex, 0, 0);
    dx12_stats.worldDrawnTris += numIndexes / 3;
    DX12_RecordDrawCall(qtrue, numIndexes);
}

static int DX12_DrawWorldGpuVisibleRanges(const refdef_t *fd, const dx12_world_gpu_batch_t *batch, qhandle_t hShader, qboolean translucentPass)
{
    if (!batch || !dx12_worldSurfaces) {
        return 0;
    }

    int drawnIndexes = 0;
    int runFirstIndex = -1;
    int runIndexes = 0;

    for (int i = 0; i < batch->numSurfaces; i++) {
        const int surfaceIndex = batch->firstSurface + i;
        if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces) {
            continue;
        }

        const dx12_world_surface_t *surface = &dx12_worldSurfaces[surfaceIndex];
        if (!DX12_WorldSurfaceDrawableForView(fd, surface) || surface->gpuFirstIndex < 0 || surface->gpuNumIndexes < 3) {
            continue;
        }

        dx12_stats.worldSurfaceRangesTested++;
        if (!DX12_WorldSurfaceVisible(surfaceIndex) || DX12_BoundingSphereCulled(fd, surface->center, surface->radius)) {
            dx12_stats.worldSurfaceRangesCulled++;
            if (runIndexes > 0) {
                DX12_DrawWorldGpuIndexRange(runFirstIndex, runIndexes);
                drawnIndexes += runIndexes;
                runFirstIndex = -1;
                runIndexes = 0;
            }
            continue;
        }

        dx12_stats.worldSurfaceRangesDrawn++;
        qboolean pickerHighlight = qfalse;
        if (DX12_SurfacePickerWantsDraws()) {
            dx12_surface_picker_desc_t pickerDesc;
            pickerDesc.category = "world";
            pickerDesc.pass = translucentPass ? "translucent" : "opaque";
            pickerDesc.source = "DX12_DrawWorldGpuSurfaceRange";
            pickerDesc.modelName = dx12_worldName;
            pickerDesc.hShader = hShader;
            pickerDesc.firstIndex = surface->gpuFirstIndex;
            pickerDesc.numIndexes = surface->gpuNumIndexes;
            pickerDesc.sourceSurface = surface->sourceSurface;
            pickerDesc.sourceTerrainPatch = surface->sourceTerrainPatch;
            pickerDesc.indexed = qtrue;
            pickerDesc.depthTest = qtrue;
            pickerDesc.translucentPass = translucentPass;
            pickerDesc.forceNoCull = batch->forceNoCull;
            const int pickerDraw = DX12_SurfacePickerRegisterDraw(&pickerDesc);
            pickerHighlight = DX12_SurfacePickerShouldHighlight(pickerDraw);
        }
        if (pickerHighlight) {
            if (runIndexes > 0) {
                DX12_DrawWorldGpuIndexRange(runFirstIndex, runIndexes);
                drawnIndexes += runIndexes;
                runFirstIndex = -1;
                runIndexes = 0;
            }
            DX12_SurfacePickerSetOverride(qtrue);
            DX12_DrawWorldGpuIndexRange(surface->gpuFirstIndex, surface->gpuNumIndexes);
            DX12_SurfacePickerSetOverride(qfalse);
            drawnIndexes += surface->gpuNumIndexes;
            continue;
        }

        if (runIndexes > 0 && runFirstIndex + runIndexes == surface->gpuFirstIndex) {
            runIndexes += surface->gpuNumIndexes;
        } else {
            if (runIndexes > 0) {
                DX12_DrawWorldGpuIndexRange(runFirstIndex, runIndexes);
                drawnIndexes += runIndexes;
            }
            runFirstIndex = surface->gpuFirstIndex;
            runIndexes = surface->gpuNumIndexes;
        }
    }

    if (runIndexes > 0) {
        DX12_DrawWorldGpuIndexRange(runFirstIndex, runIndexes);
        drawnIndexes += runIndexes;
    }

    return drawnIndexes;
}

qboolean DX12_WorldStaticModelVisible(int sourceStaticModel)
{
    if (!dx12_worldVisibilityActive || dx12_worldVisibilityFrame != dx12_stats.frameNumber) {
        return qtrue;
    }
    if (sourceStaticModel < 0 || (size_t)sourceStaticModel >= dx12_worldVisibleStaticModels.size()) {
        return qtrue;
    }
    return dx12_worldVisibleStaticModels[(size_t)sourceStaticModel] ? qtrue : qfalse;
}

void DX12_ResetWorld()
{
    if (dx12_worldVerts) {
        ri.Free(dx12_worldVerts);
    }
    if (dx12_worldIndexes) {
        ri.Free(dx12_worldIndexes);
    }
    if (dx12_worldSurfaces) {
        ri.Free(dx12_worldSurfaces);
    }
    if (dx12_worldSurfaceLookup) {
        ri.Free(dx12_worldSurfaceLookup);
    }
    if (dx12_worldBModels) {
        ri.Free(dx12_worldBModels);
    }

    dx12_worldVerts = NULL;
    dx12_worldIndexes = NULL;
    dx12_worldSurfaces = NULL;
    dx12_worldSurfaceLookup = NULL;
    dx12_worldBModels = NULL;
    dx12_numWorldVerts = 0;
    dx12_numWorldIndexes = 0;
    dx12_numWorldSurfaces = 0;
    dx12_numSourceWorldSurfaces = 0;
    dx12_numWorldBModels = 0;
    dx12_worldVertexBuffer.Reset();
    dx12_worldIndexBuffer.Reset();
    dx12_worldVbv = D3D12_VERTEX_BUFFER_VIEW();
    dx12_worldIbv = D3D12_INDEX_BUFFER_VIEW();
    dx12_worldGpuReady = qfalse;
    dx12_worldMapVersion = 0;
    dx12_worldGpuBatches.clear();
    dx12_worldLightmaps.clear();
    dx12_numWorldLightmaps = 0;
    dx12_worldLightingShift = -1;
    DX12_ResetLightGrid();
    DX12_ResetWorldVisibilityData();
    DX12_ResetWorldStaticModels();
    DX12_ClearStaticTextureLights();
    DX12_SetSkyShader(NULL);
    dx12_worldName[0] = '\0';
    DX12_RecordWorldLoaded(0, 0, 0);
    DX12_RecordWorldMaterialCounts(0, 0, 0);
    DX12_RecordWorldGpuBatches(0);
}

int DX12_WorldMapVersion()
{
    return dx12_worldMapVersion;
}

qboolean DX12_WorldBrushModelBounds(int modelIndex, vec3_t mins, vec3_t maxs)
{
    if (!mins || !maxs || modelIndex < 0 || modelIndex >= dx12_numWorldBModels || !dx12_worldBModels) {
        return qfalse;
    }

    VectorCopy(dx12_worldBModels[modelIndex].mins, mins);
    VectorCopy(dx12_worldBModels[modelIndex].maxs, maxs);
    return qtrue;
}

float DX12_WorldBrushModelRadius(int modelIndex)
{
    if (modelIndex < 0 || modelIndex >= dx12_numWorldBModels || !dx12_worldBModels) {
        return 0.0f;
    }

    const dx12_world_bmodel_t *model = &dx12_worldBModels[modelIndex];
    float radiusSquared = 0.0f;
    for (int i = 0; i < 3; i++) {
        const float a = fabsf(model->mins[i]);
        const float b = fabsf(model->maxs[i]);
        const float m = a > b ? a : b;
        radiusSquared += m * m;
    }
    return sqrtf(radiusSquared);
}

static void DX12_ClearBounds(vec3_t mins, vec3_t maxs)
{
    mins[0] = mins[1] = mins[2] = FLT_MAX;
    maxs[0] = maxs[1] = maxs[2] = -FLT_MAX;
}

static void DX12_AddWorldVertexToBounds(int index, vec3_t mins, vec3_t maxs)
{
    if (index < 0 || index >= dx12_numWorldVerts || !dx12_worldVerts) {
        return;
    }

    const dx12_world_vertex_t *v = &dx12_worldVerts[index];
    for (int axis = 0; axis < 3; axis++) {
        if (v->xyz[axis] < mins[axis]) {
            mins[axis] = v->xyz[axis];
        }
        if (v->xyz[axis] > maxs[axis]) {
            maxs[axis] = v->xyz[axis];
        }
    }
}

static void DX12_AddBoundsToBounds(const vec3_t srcMins, const vec3_t srcMaxs, vec3_t dstMins, vec3_t dstMaxs)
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

static void DX12_FinalizeBounds(const vec3_t mins, const vec3_t maxs, vec3_t center, float *radius)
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

static float DX12_BoundsRadius(const vec3_t mins, const vec3_t maxs)
{
    vec3_t center;
    float radius = 0.0f;
    DX12_FinalizeBounds(mins, maxs, center, &radius);
    return radius;
}

static float DX12_WorldClampFloat(float value, float low, float high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static void DX12_FinalizeBatchBounds(dx12_world_gpu_batch_t *batch)
{
    if (!batch) {
        return;
    }

    DX12_FinalizeBounds(batch->mins, batch->maxs, batch->center, &batch->radius);
}

static void DX12_FinalizeSurfaceBounds(dx12_world_surface_t *surface)
{
    if (!surface || surface->numIndexes < 3 || !dx12_worldIndexes || !dx12_worldVerts) {
        return;
    }

    DX12_ClearBounds(surface->mins, surface->maxs);
    for (int i = 0; i < surface->numIndexes; i++) {
        DX12_AddWorldVertexToBounds(dx12_worldIndexes[surface->firstIndex + i], surface->mins, surface->maxs);
    }
    DX12_FinalizeBounds(surface->mins, surface->maxs, surface->center, &surface->radius);
}

static qboolean DX12_WorldNormalizeVec3(vec3_t v, const vec3_t fallback)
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

static const int DX12_MARK_MAX_VERTS = 64;

static qboolean DX12_BoundsIntersect(const vec3_t aMins, const vec3_t aMaxs, const vec3_t bMins, const vec3_t bMaxs)
{
    if (!aMins || !aMaxs || !bMins || !bMaxs) {
        return qfalse;
    }

    for (int i = 0; i < 3; i++) {
        if (aMins[i] > bMaxs[i] || aMaxs[i] < bMins[i]) {
            return qfalse;
        }
    }
    return qtrue;
}

static void DX12_ChopMarkPolyBehindPlane(
    int numInPoints,
    const vec3_t inPoints[DX12_MARK_MAX_VERTS],
    int *numOutPoints,
    vec3_t outPoints[DX12_MARK_MAX_VERTS],
    const vec3_t normal,
    float dist,
    float epsilon)
{
    float dists[DX12_MARK_MAX_VERTS + 4];
    int sides[DX12_MARK_MAX_VERTS + 4];
    int counts[3] = {};

    if (!numOutPoints || !normal || numInPoints <= 0 || numInPoints >= DX12_MARK_MAX_VERTS - 2) {
        if (numOutPoints) {
            *numOutPoints = 0;
        }
        return;
    }

    for (int i = 0; i < numInPoints; i++) {
        const float dot = DotProduct(inPoints[i], normal) - dist;
        dists[i] = dot;
        if (dot > epsilon) {
            sides[i] = 0;
        } else if (dot < -epsilon) {
            sides[i] = 1;
        } else {
            sides[i] = 2;
        }
        counts[sides[i]]++;
    }
    sides[numInPoints] = sides[0];
    dists[numInPoints] = dists[0];

    *numOutPoints = 0;
    if (!counts[0]) {
        return;
    }
    if (!counts[1]) {
        *numOutPoints = numInPoints;
        memcpy(outPoints, inPoints, sizeof(vec3_t) * (size_t)numInPoints);
        return;
    }

    for (int i = 0; i < numInPoints; i++) {
        const float *p1 = inPoints[i];
        float *clip = outPoints[*numOutPoints];

        if (sides[i] == 2) {
            VectorCopy(p1, clip);
            (*numOutPoints)++;
            continue;
        }

        if (sides[i] == 0) {
            VectorCopy(p1, clip);
            (*numOutPoints)++;
            clip = outPoints[*numOutPoints];
        }

        if (sides[i + 1] == 2 || sides[i + 1] == sides[i]) {
            continue;
        }

        const float *p2 = inPoints[(i + 1) % numInPoints];
        const float denom = dists[i] - dists[i + 1];
        const float dot = denom != 0.0f ? dists[i] / denom : 0.0f;
        for (int j = 0; j < 3; j++) {
            clip[j] = p1[j] + dot * (p2[j] - p1[j]);
        }
        (*numOutPoints)++;
    }
}

static void DX12_AddMarkFragment(
    int numClipPoints,
    vec3_t clipPoints[2][DX12_MARK_MAX_VERTS],
    int numPlanes,
    const vec3_t *normals,
    const float *dists,
    int maxPoints,
    vec3_t pointBuffer,
    int maxFragments,
    markFragment_t *fragmentBuffer,
    int *returnedPoints,
    int *returnedFragments,
    int fragmentIndex)
{
    if (!pointBuffer || !fragmentBuffer || !returnedPoints || !returnedFragments ||
        numClipPoints < 3 || maxPoints <= 0 || maxFragments <= 0 || *returnedFragments >= maxFragments) {
        return;
    }

    int pingPong = 0;
    for (int i = 0; i < numPlanes; i++) {
        DX12_ChopMarkPolyBehindPlane(numClipPoints, clipPoints[pingPong], &numClipPoints, clipPoints[!pingPong], normals[i], dists[i], 0.5f);
        pingPong ^= 1;
        if (numClipPoints == 0) {
            return;
        }
    }

    if (numClipPoints + *returnedPoints > maxPoints || *returnedFragments >= maxFragments) {
        return;
    }

    vec3_t *outPoints = (vec3_t *)pointBuffer;
    markFragment_t *mf = &fragmentBuffer[*returnedFragments];
    mf->firstPoint = *returnedPoints;
    mf->numPoints = numClipPoints;
    mf->iIndex = fragmentIndex;
    memcpy(&outPoints[*returnedPoints], clipPoints[pingPong], sizeof(vec3_t) * (size_t)numClipPoints);

    *returnedPoints += numClipPoints;
    (*returnedFragments)++;
}

static qboolean DX12_SurfaceAcceptsMarks(const dx12_world_surface_t *surface, qboolean inlineModel)
{
    if (!surface || surface->numIndexes < 3) {
        return qfalse;
    }
    if (!inlineModel && !surface->drawInWorld) {
        return qfalse;
    }
    if ((surface->surfaceFlags & (SURF_NOIMPACT | SURF_NOMARKS | SURF_SKY)) ||
        (surface->contentFlags & CONTENTS_FOG)) {
        return qfalse;
    }
    return qtrue;
}

static void DX12_ProjectMarkOnSurface(
    const dx12_world_surface_t *surface,
    const vec3_t markMins,
    const vec3_t markMaxs,
    const vec3_t projectionDir,
    int numPlanes,
    const vec3_t *normals,
    const float *dists,
    int maxPoints,
    vec3_t pointBuffer,
    int maxFragments,
    markFragment_t *fragmentBuffer,
    int *returnedPoints,
    int *returnedFragments,
    qboolean inlineModel)
{
    vec3_t clipPoints[2][DX12_MARK_MAX_VERTS];

    if (!DX12_SurfaceAcceptsMarks(surface, inlineModel) || !DX12_BoundsIntersect(markMins, markMaxs, surface->mins, surface->maxs)) {
        return;
    }

    const int fragmentIndex = surface->sourceTerrainPatch >= 0 ? surface->sourceTerrainPatch + 1 : 0;
    for (int i = 0; i + 2 < surface->numIndexes && *returnedFragments < maxFragments; i += 3) {
        const int i0 = dx12_worldIndexes[surface->firstIndex + i + 0];
        const int i1 = dx12_worldIndexes[surface->firstIndex + i + 1];
        const int i2 = dx12_worldIndexes[surface->firstIndex + i + 2];
        if (i0 < 0 || i0 >= dx12_numWorldVerts || i1 < 0 || i1 >= dx12_numWorldVerts || i2 < 0 || i2 >= dx12_numWorldVerts) {
            continue;
        }

        vec3_t a;
        vec3_t b;
        vec3_t normal;
        VectorSubtract(dx12_worldVerts[i0].xyz, dx12_worldVerts[i1].xyz, a);
        VectorSubtract(dx12_worldVerts[i2].xyz, dx12_worldVerts[i1].xyz, b);
        CrossProduct(a, b, normal);
        if (!DX12_WorldNormalizeVec3(normal, NULL)) {
            continue;
        }
        if (DotProduct(normal, projectionDir) > -0.08f) {
            continue;
        }

        VectorCopy(dx12_worldVerts[i0].xyz, clipPoints[0][0]);
        VectorCopy(dx12_worldVerts[i1].xyz, clipPoints[0][1]);
        VectorCopy(dx12_worldVerts[i2].xyz, clipPoints[0][2]);
        DX12_AddMarkFragment(3, clipPoints, numPlanes, normals, dists, maxPoints, pointBuffer, maxFragments,
            fragmentBuffer, returnedPoints, returnedFragments, fragmentIndex);
    }
}

static int DX12_MarkFragmentsInternal(
    int numPoints,
    const vec3_t *points,
    const vec3_t projection,
    int maxPoints,
    vec3_t pointBuffer,
    int maxFragments,
    markFragment_t *fragmentBuffer,
    float radiusSquared,
    int firstSourceSurface,
    int numSourceSurfaces,
    qboolean inlineModel)
{
    vec3_t mins;
    vec3_t maxs;
    vec3_t projectionDir;
    vec3_t normals[DX12_MARK_MAX_VERTS + 2];
    float dists[DX12_MARK_MAX_VERTS + 2];
    int returnedPoints = 0;
    int returnedFragments = 0;

    (void)radiusSquared;

    if (!points || !projection || !pointBuffer || !fragmentBuffer || maxPoints <= 0 || maxFragments <= 0 ||
        !dx12_worldVerts || !dx12_worldIndexes || !dx12_worldSurfaces || dx12_numWorldSurfaces <= 0 ||
        numPoints < 3) {
        return 0;
    }
    if (numPoints > DX12_MARK_MAX_VERTS) {
        numPoints = DX12_MARK_MAX_VERTS;
    }

    VectorCopy(projection, projectionDir);
    if (!DX12_WorldNormalizeVec3(projectionDir, NULL)) {
        return 0;
    }

    DX12_ClearBounds(mins, maxs);
    for (int i = 0; i < numPoints; i++) {
        vec3_t temp;
        AddPointToBounds(points[i], mins, maxs);
        VectorAdd(points[i], projection, temp);
        AddPointToBounds(temp, mins, maxs);
        VectorMA(points[i], -20.0f, projectionDir, temp);
        AddPointToBounds(temp, mins, maxs);
    }

    vec3_t boundsSize;
    vec3_t projectedSize;
    VectorSubtract(maxs, mins, boundsSize);
    const float projDir = -DotProduct(boundsSize, projectionDir);
    VectorMA(boundsSize, projDir, projectionDir, projectedSize);
    float radius = sqrtf(DotProduct(projectedSize, projectedSize));
    const float frontPush = radius < 32.0f ? radius : 32.0f;
    const float backPush = radius;

    for (int i = 0; i < numPoints; i++) {
        vec3_t v1;
        vec3_t v2;
        VectorSubtract(points[(i + 1) % numPoints], points[i], v1);
        VectorAdd(points[i], projection, v2);
        VectorSubtract(points[i], v2, v2);
        CrossProduct(v1, v2, normals[i]);
        if (!DX12_WorldNormalizeVec3(normals[i], NULL)) {
            return 0;
        }
        dists[i] = DotProduct(normals[i], points[i]);
    }

    VectorCopy(projectionDir, normals[numPoints]);
    dists[numPoints] = DotProduct(normals[numPoints], points[0]) - frontPush;
    VectorCopy(projectionDir, normals[numPoints + 1]);
    VectorInverse(normals[numPoints + 1]);
    dists[numPoints + 1] = DotProduct(normals[numPoints + 1], points[0]) - backPush;

    if (inlineModel) {
        const int lastSourceSurface = firstSourceSurface + numSourceSurfaces;
        for (int source = firstSourceSurface; source < lastSourceSurface && returnedFragments < maxFragments; source++) {
            if (source < 0 || source >= dx12_numSourceWorldSurfaces || !dx12_worldSurfaceLookup) {
                continue;
            }
            const int surfaceIndex = dx12_worldSurfaceLookup[source];
            if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces) {
                continue;
            }
            dx12_world_surface_t *surface = &dx12_worldSurfaces[surfaceIndex];
            if (!DX12_SurfaceAcceptsMarks(surface, qtrue) || !DX12_BoundsIntersect(mins, maxs, surface->mins, surface->maxs)) {
                continue;
            }
            DX12_ProjectMarkOnSurface(surface, mins, maxs, projectionDir, numPoints + 2, normals, dists,
                maxPoints, pointBuffer, maxFragments, fragmentBuffer, &returnedPoints, &returnedFragments, qtrue);
        }
    } else {
        for (int i = 0; i < dx12_numWorldSurfaces && returnedFragments < maxFragments; i++) {
            DX12_ProjectMarkOnSurface(&dx12_worldSurfaces[i], mins, maxs, projectionDir, numPoints + 2, normals, dists,
                maxPoints, pointBuffer, maxFragments, fragmentBuffer, &returnedPoints, &returnedFragments, qfalse);
        }
    }

    return returnedFragments;
}

int DX12_MarkFragments(int numPoints, const vec3_t *points, const vec3_t projection,
    int maxPoints, vec3_t pointBuffer, int maxFragments, markFragment_t *fragmentBuffer, float radiusSquared)
{
    return DX12_MarkFragmentsInternal(numPoints, points, projection, maxPoints, pointBuffer, maxFragments, fragmentBuffer,
        radiusSquared, 0, 0, qfalse);
}

int DX12_MarkFragmentsForInlineModel(clipHandle_t bmodel, const vec3_t angles, const vec3_t origin, int numPoints,
    const vec3_t *points, const vec3_t projection, int maxPoints, vec3_t pointBuffer,
    int maxFragments, markFragment_t *fragmentBuffer, float radiusSquared)
{
    vec3_t localPoints[DX12_MARK_MAX_VERTS];
    vec3_t localProjection;

    if (bmodel < 0 || bmodel >= dx12_numWorldBModels || !dx12_worldBModels || !points || !projection || !origin) {
        return 0;
    }
    if (numPoints > DX12_MARK_MAX_VERTS) {
        numPoints = DX12_MARK_MAX_VERTS;
    }
    if (numPoints < 3) {
        return 0;
    }

    if (angles && (angles[0] != 0.0f || angles[1] != 0.0f || angles[2] != 0.0f)) {
        vec3_t axis[3];
        AngleVectorsLeft(angles, axis[0], axis[1], axis[2]);
        for (int i = 0; i < numPoints; i++) {
            vec3_t tmp;
            VectorSubtract(points[i], origin, tmp);
            MatrixTransformVectorRight(axis, tmp, localPoints[i]);
        }
        MatrixTransformVectorRight(axis, projection, localProjection);
    } else {
        for (int i = 0; i < numPoints; i++) {
            VectorSubtract(points[i], origin, localPoints[i]);
        }
        VectorCopy(projection, localProjection);
    }

    const dx12_world_bmodel_t *model = &dx12_worldBModels[bmodel];
    return DX12_MarkFragmentsInternal(numPoints, localPoints, localProjection, maxPoints, pointBuffer, maxFragments,
        fragmentBuffer, radiusSquared, model->firstSurface, model->numSurfaces, qtrue);
}

static qboolean DX12_SurfaceAverageLightingNormal(const dx12_world_surface_t *surface, vec3_t normal)
{
    if (!surface || !normal || surface->numIndexes < 3 || !dx12_worldIndexes || !dx12_worldVerts) {
        return qfalse;
    }

    VectorClear(normal);
    int samples = 0;
    for (int i = 0; i < surface->numIndexes; i++) {
        const int index = dx12_worldIndexes[surface->firstIndex + i];
        if (index < 0 || index >= dx12_numWorldVerts || !dx12_worldVerts[index].normalValid) {
            continue;
        }
        VectorAdd(normal, dx12_worldVerts[index].normal, normal);
        samples++;
    }

    const vec3_t up = { 0.0f, 0.0f, 1.0f };
    if (samples > 0 && DX12_WorldNormalizeVec3(normal, up)) {
        return qtrue;
    }

    VectorClear(normal);
    for (int i = 0; i + 2 < surface->numIndexes; i += 3) {
        const int i0 = dx12_worldIndexes[surface->firstIndex + i + 0];
        const int i1 = dx12_worldIndexes[surface->firstIndex + i + 1];
        const int i2 = dx12_worldIndexes[surface->firstIndex + i + 2];
        if (i0 < 0 || i0 >= dx12_numWorldVerts || i1 < 0 || i1 >= dx12_numWorldVerts || i2 < 0 || i2 >= dx12_numWorldVerts) {
            continue;
        }

        vec3_t a;
        vec3_t b;
        vec3_t cross;
        VectorSubtract(dx12_worldVerts[i1].xyz, dx12_worldVerts[i0].xyz, a);
        VectorSubtract(dx12_worldVerts[i2].xyz, dx12_worldVerts[i0].xyz, b);
        CrossProduct(a, b, cross);
        if (DotProduct(cross, cross) <= 0.01f) {
            continue;
        }
        VectorAdd(normal, cross, normal);
    }

    return DX12_WorldNormalizeVec3(normal, up);
}

static void DX12_MaybeAddWorldTextureLight(const dx12_world_surface_t *surface)
{
    if (!surface || !surface->drawInWorld || surface->numIndexes < 3 || surface->radius <= 1.0f) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(surface->hShader);
    if (!material || !material->name[0]) {
        return;
    }

    float baseRadius = 0.0f;
    float intensity = 0.0f;
    vec3_t color;
    if (!DX12_TextureLightInfoForName(material->name, &baseRadius, color, &intensity)) {
        return;
    }
    if (surface->radius > 1400.0f && baseRadius < 700.0f) {
        return;
    }

    vec3_t normal;
    if (!DX12_SurfaceAverageLightingNormal(surface, normal)) {
        VectorSet(normal, 0.0f, 0.0f, 1.0f);
    }

    const float lightRadius = DX12_WorldClampFloat(baseRadius + DX12_WorldClampFloat(surface->radius * 0.35f, 0.0f, 320.0f), 96.0f, 1400.0f);
    const float offset = DX12_WorldClampFloat(lightRadius * 0.055f, 8.0f, 44.0f);
    vec3_t origin;
    VectorMA(surface->center, offset, normal, origin);
    float projection = 0.0f;
    float bloom = 0.0f;
    DX12_TextureLightStyleForName(material->name, &projection, &bloom);
    DX12_AddStaticTextureLightEx(origin, normal, lightRadius, color[0], color[1], color[2], intensity, projection, bloom);
}

static int DX12_AppendWorldGpuSurfaceIndexes(std::vector<UINT> &gpuIndexes, dx12_world_surface_t *surface)
{
    if (!surface || surface->numIndexes < 3 || !dx12_worldIndexes) {
        return 0;
    }

    const int firstGpuIndex = (int)gpuIndexes.size();
    surface->gpuFirstIndex = firstGpuIndex;
    surface->gpuNumIndexes = 0;
    for (int k = 0; k + 2 < surface->numIndexes; k += 3) {
        const int i0 = dx12_worldIndexes[surface->firstIndex + k + 0];
        const int i1 = dx12_worldIndexes[surface->firstIndex + k + 1];
        const int i2 = dx12_worldIndexes[surface->firstIndex + k + 2];
        if (i0 < 0 || i0 >= dx12_numWorldVerts || i1 < 0 || i1 >= dx12_numWorldVerts || i2 < 0 || i2 >= dx12_numWorldVerts) {
            continue;
        }
        gpuIndexes.push_back((UINT)i0);
        gpuIndexes.push_back((UINT)i1);
        gpuIndexes.push_back((UINT)i2);
    }
    surface->gpuNumIndexes = (int)gpuIndexes.size() - firstGpuIndex;
    return surface->gpuNumIndexes;
}

static qboolean DX12_WorldGpuBatchShouldSplit(const dx12_world_gpu_batch_t *batch, const dx12_world_surface_t *surface, int maxIndexes, float maxRadius)
{
    if (!batch || !surface || batch->numIndexes <= 0) {
        return qfalse;
    }

    if (maxIndexes > 0 && batch->numIndexes + surface->numIndexes > maxIndexes) {
        return qtrue;
    }

    if (maxRadius > 0.0f) {
        vec3_t mins;
        vec3_t maxs;
        VectorCopy(batch->mins, mins);
        VectorCopy(batch->maxs, maxs);
        DX12_AddBoundsToBounds(surface->mins, surface->maxs, mins, maxs);
        if (DX12_BoundsRadius(mins, maxs) > maxRadius) {
            return qtrue;
        }
    }

    return qfalse;
}

static qboolean DX12_CreateWorldGpuBuffers()
{
    if (!dx12.device || !dx12.queue || dx12_numWorldVerts <= 0 || dx12_numWorldIndexes <= 0) {
        return qfalse;
    }

    const int maxBatchIndexes = DX12_WorldBatchMaxIndexes();
    const float maxBatchRadius = DX12_WorldBatchMaxRadius();
    std::vector<UINT> gpuIndexes;
    gpuIndexes.reserve((size_t)dx12_numWorldIndexes);
    dx12_worldGpuBatches.clear();

    // Keep BSP surface order inside each pass. Some maps rely on that order for
    // near-coplanar patch/decal layers; only adjacent equal-material surfaces are batched.
    for (int pass = 0; pass < 2; pass++) {
        const qboolean translucentPass = pass ? qtrue : qfalse;
        for (int i = 0; i < dx12_numWorldSurfaces;) {
            dx12_world_surface_t *surface = &dx12_worldSurfaces[i];
            if (!surface->drawInWorld || surface->translucent != translucentPass || surface->numIndexes <= 0) {
                i++;
                continue;
            }

            dx12_world_gpu_batch_t batch;
            batch.hShader = surface->hShader;
            batch.translucent = translucentPass;
            batch.forceNoCull = surface->forceNoCull;
            batch.firstIndex = (int)gpuIndexes.size();
            batch.numIndexes = 0;
            batch.firstSurface = i;
            batch.numSurfaces = 0;
            DX12_ClearBounds(batch.mins, batch.maxs);

            int j = i;
            for (; j < dx12_numWorldSurfaces; j++) {
                dx12_world_surface_t *candidate = &dx12_worldSurfaces[j];
                if (!candidate->drawInWorld || candidate->translucent != translucentPass || candidate->hShader != surface->hShader || candidate->forceNoCull != surface->forceNoCull || candidate->numIndexes <= 0) {
                    break;
                }

                if (DX12_WorldGpuBatchShouldSplit(&batch, candidate, maxBatchIndexes, maxBatchRadius)) {
                    break;
                }

                const int appended = DX12_AppendWorldGpuSurfaceIndexes(gpuIndexes, candidate);
                if (appended > 0) {
                    DX12_AddBoundsToBounds(candidate->mins, candidate->maxs, batch.mins, batch.maxs);
                    batch.numIndexes += appended;
                }
            }

            batch.numSurfaces = j - i;
            if (batch.numIndexes > 0) {
                DX12_FinalizeBatchBounds(&batch);
                dx12_worldGpuBatches.push_back(batch);
            }
            i = (j > i) ? j : i + 1;
        }
    }

    if (gpuIndexes.empty() || dx12_worldGpuBatches.empty()) {
        return qfalse;
    }

    const UINT64 vertexBytes = (UINT64)sizeof(dx12_vertex_t) * (UINT64)dx12_numWorldVerts;
    const UINT64 indexBytes = (UINT64)sizeof(UINT) * (UINT64)gpuIndexes.size();
    if (vertexBytes == 0 || indexBytes == 0 || vertexBytes > UINT_MAX || indexBytes > UINT_MAX) {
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
            IID_PPV_ARGS(&dx12_worldVertexBuffer)), "CreateCommittedResource(world vertex)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &defaultHeap,
            D3D12_HEAP_FLAG_NONE,
            &indexDesc,
            D3D12_RESOURCE_STATE_COPY_DEST,
            NULL,
            IID_PPV_ARGS(&dx12_worldIndexBuffer)), "CreateCommittedResource(world index)")) {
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
            IID_PPV_ARGS(&vertexUpload)), "CreateCommittedResource(world vertex upload)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommittedResource(
            &uploadHeap,
            D3D12_HEAP_FLAG_NONE,
            &indexDesc,
            D3D12_RESOURCE_STATE_GENERIC_READ,
            NULL,
            IID_PPV_ARGS(&indexUpload)), "CreateCommittedResource(world index upload)")) {
        return qfalse;
    }

    D3D12_RANGE readRange = {};
    dx12_vertex_t *mappedVerts = NULL;
    UINT *mappedIndexes = NULL;
    if (!DX12_Check(vertexUpload->Map(0, &readRange, (void **)&mappedVerts), "Map(world vertex upload)")) {
        return qfalse;
    }
    for (int i = 0; i < dx12_numWorldVerts; i++) {
        mappedVerts[i].x = dx12_worldVerts[i].xyz[0];
        mappedVerts[i].y = dx12_worldVerts[i].xyz[1];
        mappedVerts[i].z = dx12_worldVerts[i].xyz[2];
        mappedVerts[i].w = 1.0f;
        mappedVerts[i].u = dx12_worldVerts[i].st[0];
        mappedVerts[i].v = dx12_worldVerts[i].st[1];
        mappedVerts[i].r = (float)dx12_worldVerts[i].color[0] / 255.0f;
        mappedVerts[i].g = (float)dx12_worldVerts[i].color[1] / 255.0f;
        mappedVerts[i].b = (float)dx12_worldVerts[i].color[2] / 255.0f;
        mappedVerts[i].a = (float)dx12_worldVerts[i].color[3] / 255.0f;
        mappedVerts[i].wx = dx12_worldVerts[i].xyz[0];
        mappedVerts[i].wy = dx12_worldVerts[i].xyz[1];
        mappedVerts[i].wz = dx12_worldVerts[i].xyz[2];
        mappedVerts[i].worldValid = 2.0f;
        mappedVerts[i].nx = dx12_worldVerts[i].normal[0];
        mappedVerts[i].ny = dx12_worldVerts[i].normal[1];
        mappedVerts[i].nz = dx12_worldVerts[i].normal[2];
        mappedVerts[i].normalValid = dx12_worldVerts[i].normalValid ? 1.0f : 0.0f;
    }
    vertexUpload->Unmap(0, NULL);

    if (!DX12_Check(indexUpload->Map(0, &readRange, (void **)&mappedIndexes), "Map(world index upload)")) {
        return qfalse;
    }
    memcpy(mappedIndexes, gpuIndexes.data(), sizeof(UINT) * gpuIndexes.size());
    indexUpload->Unmap(0, NULL);

    ComPtr<ID3D12CommandAllocator> uploadAllocator;
    ComPtr<ID3D12GraphicsCommandList> uploadList;
    if (!DX12_Check(dx12.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&uploadAllocator)), "CreateCommandAllocator(world upload)")) {
        return qfalse;
    }
    if (!DX12_Check(dx12.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, uploadAllocator.Get(), NULL, IID_PPV_ARGS(&uploadList)), "CreateCommandList(world upload)")) {
        return qfalse;
    }

    uploadList->CopyBufferRegion(dx12_worldVertexBuffer.Get(), 0, vertexUpload.Get(), 0, vertexBytes);
    uploadList->CopyBufferRegion(dx12_worldIndexBuffer.Get(), 0, indexUpload.Get(), 0, indexBytes);

    D3D12_RESOURCE_BARRIER barriers[2] = {};
    barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[0].Transition.pResource = dx12_worldVertexBuffer.Get();
    barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barriers[1].Transition.pResource = dx12_worldIndexBuffer.Get();
    barriers[1].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barriers[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    barriers[1].Transition.StateAfter = D3D12_RESOURCE_STATE_INDEX_BUFFER;
    uploadList->ResourceBarrier(2, barriers);

    uploadList->Close();
    ID3D12CommandList *lists[] = { uploadList.Get() };
    dx12.queue->ExecuteCommandLists(1, lists);
    DX12_SignalAndWait();

    dx12_worldVbv.BufferLocation = dx12_worldVertexBuffer->GetGPUVirtualAddress();
    dx12_worldVbv.SizeInBytes = (UINT)vertexBytes;
    dx12_worldVbv.StrideInBytes = sizeof(dx12_vertex_t);
    dx12_worldIbv.BufferLocation = dx12_worldIndexBuffer->GetGPUVirtualAddress();
    dx12_worldIbv.SizeInBytes = (UINT)indexBytes;
    dx12_worldIbv.Format = DXGI_FORMAT_R32_UINT;
    dx12_worldGpuReady = qtrue;
    DX12_RecordWorldGpuBatches((int)dx12_worldGpuBatches.size());
    return qtrue;
}

void DX12_LoadWorld(const char *name)
{
    void *fileBuffer = NULL;
    long fileLength;
    dheader_t header;
    lump_t *shaderLump;
    lump_t *modelLump;
    lump_t *surfaceLump;
    lump_t *drawVertLump;
    lump_t *drawIndexLump;
    lump_t *terrainLump;
    lump_t *lightmapLump;
    const dshader_t *shaders;
    const dmodel_t *models;
    const dsurface_t *surfaces;
    const drawVert_t *drawVerts;
    const int *drawIndexes;
    const cTerraPatch_t *terrainPatches = NULL;
    int numShaders;
    int numModels;
    int numSurfaces;
    int numDrawVerts;
    int numDrawIndexes;
    int numTerrainPatches = 0;
    int usableSurfaces = 0;
    int usableIndexes = 0;
    int usableExtraVerts = 0;
    int opaqueSurfaces = 0;
    int alphaTestSurfaces = 0;
    int translucentSurfaces = 0;
    int worldFirstSurface = 0;
    int worldNumSurfaces = 0;

    DX12_ResetWorld();

    if (!name || !name[0]) {
        return;
    }
    DX12_CopyString(dx12_worldName, sizeof(dx12_worldName), name);

    fileLength = ri.FS_ReadFile(name, &fileBuffer);
    if (fileLength <= 0 || !fileBuffer) {
        ri.Printf(PRINT_WARNING, "DX12: world not found: %s\n", name);
        if (fileBuffer) {
            ri.FS_FreeFile(fileBuffer);
        }
        return;
    }
    if (fileLength < (long)sizeof(dheader_t)) {
        ri.Printf(PRINT_WARNING, "DX12: world header is too small: %s\n", name);
        ri.FS_FreeFile(fileBuffer);
        return;
    }

    header = *(const dheader_t *)fileBuffer;
    for (int i = 0; i < (int)(sizeof(dheader_t) / sizeof(int)); i++) {
        ((int *)&header)[i] = LittleLong(((int *)&header)[i]);
    }

    if (header.version < BSP_MIN_VERSION || header.version > BSP_MAX_VERSION) {
        ri.Printf(PRINT_WARNING, "DX12: unsupported BSP version %i in %s\n", header.version, name);
        ri.FS_FreeFile(fileBuffer);
        return;
    }
    dx12_worldMapVersion = header.version;
    if (header.ident != BSP_IDENT) {
        ri.Printf(PRINT_DEVELOPER, "DX12: BSP ident is %i in %s\n", header.ident, name);
    }

    shaderLump = Q_GetLumpByVersion(&header, LUMP_SHADERS);
    modelLump = Q_GetLumpByVersion(&header, LUMP_MODELS);
    surfaceLump = Q_GetLumpByVersion(&header, LUMP_SURFACES);
    drawVertLump = Q_GetLumpByVersion(&header, LUMP_DRAWVERTS);
    drawIndexLump = Q_GetLumpByVersion(&header, LUMP_DRAWINDEXES);
    terrainLump = Q_GetLumpByVersion(&header, LUMP_TERRAIN);
    lightmapLump = Q_GetLumpByVersion(&header, LUMP_LIGHTMAPS);

    if (!DX12_ValidateLump(shaderLump, fileLength, sizeof(dshader_t), "shaders") ||
        !DX12_ValidateLump(modelLump, fileLength, sizeof(dmodel_t), "models") ||
        !DX12_ValidateLump(surfaceLump, fileLength, sizeof(dsurface_t), "surfaces") ||
        !DX12_ValidateLump(drawVertLump, fileLength, sizeof(drawVert_t), "drawverts") ||
        !DX12_ValidateLump(drawIndexLump, fileLength, sizeof(int), "drawindexes") ||
        (terrainLump && !DX12_ValidateLump(terrainLump, fileLength, sizeof(cTerraPatch_t), "terrain"))) {
        ri.FS_FreeFile(fileBuffer);
        return;
    }

    shaders = (const dshader_t *)((const byte *)fileBuffer + shaderLump->fileofs);
    models = (const dmodel_t *)((const byte *)fileBuffer + modelLump->fileofs);
    surfaces = (const dsurface_t *)((const byte *)fileBuffer + surfaceLump->fileofs);
    drawVerts = (const drawVert_t *)((const byte *)fileBuffer + drawVertLump->fileofs);
    drawIndexes = (const int *)((const byte *)fileBuffer + drawIndexLump->fileofs);
    numShaders = shaderLump->filelen / (int)sizeof(dshader_t);
    numModels = modelLump->filelen / (int)sizeof(dmodel_t);
    numSurfaces = surfaceLump->filelen / (int)sizeof(dsurface_t);
    numDrawVerts = drawVertLump->filelen / (int)sizeof(drawVert_t);
    numDrawIndexes = drawIndexLump->filelen / (int)sizeof(int);
    if (numModels > 0) {
        worldFirstSurface = LittleLong(models[0].firstSurface);
        worldNumSurfaces = LittleLong(models[0].numSurfaces);
        if (worldFirstSurface < 0 || worldNumSurfaces < 0 || worldFirstSurface > numSurfaces || worldNumSurfaces > numSurfaces - worldFirstSurface) {
            worldFirstSurface = 0;
            worldNumSurfaces = numSurfaces;
        }
    } else {
        worldFirstSurface = 0;
        worldNumSurfaces = numSurfaces;
    }
    if (terrainLump && terrainLump->filelen > 0) {
        terrainPatches = (const cTerraPatch_t *)((const byte *)fileBuffer + terrainLump->fileofs);
        numTerrainPatches = terrainLump->filelen / (int)sizeof(cTerraPatch_t);
    }
    DX12_LoadWorldLightmaps(fileBuffer, fileLength, lightmapLump);
    DX12_LoadWorldLightGrid(fileBuffer, fileLength, &header, models, numModels, header.version);

    for (int i = 0; i < numShaders; i++) {
        if ((LittleLong(shaders[i].surfaceFlags) & SURF_SKY) && shaders[i].shader[0]) {
            if (DX12_SetSkyShader(shaders[i].shader)) {
                break;
            }
        }
    }

    for (int i = 0; i < numSurfaces; i++) {
        dx12_world_surface_budget_t budget;
        if (!DX12_SurfaceBudget(&surfaces[i], shaders, numShaders, drawVerts, drawIndexes, numDrawVerts, numDrawIndexes, &budget) || budget.numIndexes <= 0) {
            continue;
        }
        if (DX12_AddWouldOverflowInt(usableIndexes, budget.numIndexes) || DX12_AddWouldOverflowInt(usableExtraVerts, budget.extraVerts)) {
            ri.Printf(PRINT_WARNING, "DX12: world index budget overflow in %s\n", name);
            ri.FS_FreeFile(fileBuffer);
            return;
        }
        usableSurfaces++;
        usableIndexes += budget.numIndexes;
        usableExtraVerts += budget.extraVerts;
    }

    for (int i = 0; i < numTerrainPatches; i++) {
        if (!DX12_TerrainPatchUsable(&terrainPatches[i], shaders, numShaders)) {
            continue;
        }
        if (DX12_AddWouldOverflowInt(usableIndexes, 8 * 8 * 6) || DX12_AddWouldOverflowInt(usableExtraVerts, 9 * 9)) {
            ri.Printf(PRINT_WARNING, "DX12: terrain budget overflow in %s\n", name);
            ri.FS_FreeFile(fileBuffer);
            return;
        }
        usableSurfaces++;
        usableIndexes += 8 * 8 * 6;
        usableExtraVerts += 9 * 9;
    }

    if (usableSurfaces <= 0 || numDrawVerts <= 0 || usableIndexes <= 0) {
        ri.Printf(PRINT_WARNING, "DX12: no drawable BSP surfaces in %s\n", name);
        ri.FS_FreeFile(fileBuffer);
        return;
    }

    if (DX12_AddWouldOverflowInt(numDrawVerts, usableExtraVerts)) {
        ri.Printf(PRINT_WARNING, "DX12: world vertex budget overflow in %s\n", name);
        ri.FS_FreeFile(fileBuffer);
        return;
    }

    dx12_worldVerts = (dx12_world_vertex_t *)ri.Malloc(sizeof(dx12_world_vertex_t) * (numDrawVerts + usableExtraVerts));
    dx12_worldIndexes = (int *)ri.Malloc(sizeof(int) * usableIndexes);
    dx12_worldSurfaces = (dx12_world_surface_t *)ri.Malloc(sizeof(dx12_world_surface_t) * usableSurfaces);
    dx12_worldSurfaceLookup = (int *)ri.Malloc(sizeof(int) * numSurfaces);
    if (numModels > 0) {
        dx12_worldBModels = (dx12_world_bmodel_t *)ri.Malloc(sizeof(dx12_world_bmodel_t) * numModels);
    }
    if (!dx12_worldVerts || !dx12_worldIndexes || !dx12_worldSurfaces || !dx12_worldSurfaceLookup || (numModels > 0 && !dx12_worldBModels)) {
        ri.Printf(PRINT_WARNING, "DX12: failed to allocate BSP world buffers for %s\n", name);
        DX12_ResetWorld();
        ri.FS_FreeFile(fileBuffer);
        return;
    }

    dx12_numSourceWorldSurfaces = numSurfaces;
    for (int i = 0; i < numSurfaces; i++) {
        dx12_worldSurfaceLookup[i] = -1;
    }
    dx12_numWorldBModels = numModels;
    for (int i = 0; i < numModels; i++) {
        dx12_world_bmodel_t *out = &dx12_worldBModels[i];
        for (int j = 0; j < 3; j++) {
            out->mins[j] = LittleFloat(models[i].mins[j]);
            out->maxs[j] = LittleFloat(models[i].maxs[j]);
        }
        out->firstSurface = LittleLong(models[i].firstSurface);
        out->numSurfaces = LittleLong(models[i].numSurfaces);
        if (out->firstSurface < 0 || out->numSurfaces < 0 || out->firstSurface > numSurfaces || out->numSurfaces > numSurfaces - out->firstSurface) {
            out->firstSurface = 0;
            out->numSurfaces = 0;
        }
    }

    for (int i = 0; i < numDrawVerts; i++) {
        DX12_CopyWorldVertex(&dx12_worldVerts[i], &drawVerts[i]);
    }

    dx12_numWorldVerts = numDrawVerts;
    dx12_numWorldIndexes = 0;
    dx12_numWorldSurfaces = 0;
    dx12_worldTerrainSurfaceLookup.assign((size_t)numTerrainPatches, -1);

    for (int i = 0; i < numSurfaces; i++) {
        dx12_world_surface_budget_t budget;
        if (!DX12_SurfaceBudget(&surfaces[i], shaders, numShaders, drawVerts, drawIndexes, numDrawVerts, numDrawIndexes, &budget) || budget.numIndexes <= 0) {
            continue;
        }

        const int surfaceType = LittleLong(surfaces[i].surfaceType);
        const int shaderNum = LittleLong(surfaces[i].shaderNum);
        const int firstVert = LittleLong(surfaces[i].firstVert);
        const int firstIndex = LittleLong(surfaces[i].firstIndex);
        dx12_world_surface_t *out = &dx12_worldSurfaces[dx12_numWorldSurfaces++];
        *out = dx12_world_surface_t();

        out->hShader = DX12_ShaderForSurface(shaders, numShaders, shaderNum);
        out->firstIndex = dx12_numWorldIndexes;
        out->numIndexes = budget.numIndexes;
        out->sourceSurface = i;
        out->drawInWorld = (i >= worldFirstSurface && i < worldFirstSurface + worldNumSurfaces) ? qtrue : qfalse;
        out->forceNoCull = DX12_SurfaceNeedsBspNoCull(&surfaces[i]);
        if (shaders && shaderNum >= 0 && shaderNum < numShaders) {
            out->surfaceFlags = LittleLong(shaders[shaderNum].surfaceFlags);
            out->contentFlags = LittleLong(shaders[shaderNum].contentFlags);
        }
        dx12_worldSurfaceLookup[i] = dx12_numWorldSurfaces - 1;
        {
            out->translucent = DX12_MaterialUsesTranslucentPass(out->hShader);
            if (out->translucent) {
                translucentSurfaces++;
            } else if (DX12_MaterialUsesAlphaTestPass(out->hShader)) {
                alphaTestSurfaces++;
            } else {
                opaqueSurfaces++;
            }
        }

        if (surfaceType == MST_PATCH) {
            if (!DX12_GeneratePatchSurface(&surfaces[i], drawVerts, numDrawVerts, dx12_numWorldVerts, dx12_numWorldIndexes, budget.extraVerts, budget.numIndexes)) {
                dx12_numWorldSurfaces--;
                dx12_worldSurfaceLookup[i] = -1;
                continue;
            }
            dx12_numWorldVerts += budget.extraVerts;
            dx12_numWorldIndexes += budget.numIndexes;
            DX12_FinalizeSurfaceBounds(out);
            DX12_ApplySurfaceLightmap(out, LittleLong(surfaces[i].lightmapNum));
            DX12_MaybeAddWorldTextureLight(out);
        } else {
            DX12_SetSurfaceFacePlane(out, &surfaces[i], firstVert);
            const int sourceIndexes = LittleLong(surfaces[i].numIndexes) - (LittleLong(surfaces[i].numIndexes) % 3);
            int written = 0;
            for (int j = 0; j + 2 < sourceIndexes && written < budget.numIndexes; j += 3) {
                const int i0 = LittleLong(drawIndexes[firstIndex + j + 0]);
                const int i1 = LittleLong(drawIndexes[firstIndex + j + 1]);
                const int i2 = LittleLong(drawIndexes[firstIndex + j + 2]);
                if (!DX12_SourceTriangleValid(drawVerts, numDrawVerts, firstVert, LittleLong(surfaces[i].numVerts), i0, i1, i2)) {
                    continue;
                }
                dx12_worldIndexes[dx12_numWorldIndexes++] = firstVert + i0;
                dx12_worldIndexes[dx12_numWorldIndexes++] = firstVert + i1;
                dx12_worldIndexes[dx12_numWorldIndexes++] = firstVert + i2;
                written += 3;
            }
            if (written <= 0) {
                dx12_numWorldSurfaces--;
                dx12_worldSurfaceLookup[i] = -1;
                continue;
            }
            out->numIndexes = written;
            DX12_FinalizeSurfaceBounds(out);
            DX12_ApplySurfaceLightmap(out, LittleLong(surfaces[i].lightmapNum));
            DX12_MaybeAddWorldTextureLight(out);
        }
    }

    for (int i = 0; i < numTerrainPatches; i++) {
        if (!DX12_TerrainPatchUsable(&terrainPatches[i], shaders, numShaders)) {
            continue;
        }

        const int shaderNum = DX12_TerrainShaderNum(&terrainPatches[i]);
        dx12_world_surface_t *out = &dx12_worldSurfaces[dx12_numWorldSurfaces++];
        *out = dx12_world_surface_t();
        const int surfaceIndex = dx12_numWorldSurfaces - 1;
        out->hShader = DX12_ShaderForSurface(shaders, numShaders, shaderNum);
        out->firstIndex = dx12_numWorldIndexes;
        out->numIndexes = 0;
        out->sourceSurface = -1;
        out->sourceTerrainPatch = i;
        out->drawInWorld = qtrue;
        out->forceNoCull = qtrue;
        if (shaders && shaderNum >= 0 && shaderNum < numShaders) {
            out->surfaceFlags = LittleLong(shaders[shaderNum].surfaceFlags);
            out->contentFlags = LittleLong(shaders[shaderNum].contentFlags);
        }
        if ((size_t)i < dx12_worldTerrainSurfaceLookup.size()) {
            dx12_worldTerrainSurfaceLookup[(size_t)i] = surfaceIndex;
        }
        {
            out->translucent = DX12_MaterialUsesTranslucentPass(out->hShader);
            if (out->translucent) {
                translucentSurfaces++;
            } else if (DX12_MaterialUsesAlphaTestPass(out->hShader)) {
                alphaTestSurfaces++;
            } else {
                opaqueSurfaces++;
            }
        }

        const int terrainIndexes = DX12_GenerateTerrainPatch(&terrainPatches[i], dx12_numWorldVerts, dx12_numWorldIndexes);
        if (terrainIndexes <= 0) {
            dx12_numWorldSurfaces--;
            if ((size_t)i < dx12_worldTerrainSurfaceLookup.size()) {
                dx12_worldTerrainSurfaceLookup[(size_t)i] = -1;
            }
            continue;
        }
        out->numIndexes = terrainIndexes;
        dx12_numWorldVerts += 9 * 9;
        dx12_numWorldIndexes += terrainIndexes;
        DX12_FinalizeSurfaceBounds(out);
        DX12_ApplyTerrainLightmap(out, &terrainPatches[i]);
        DX12_MaybeAddWorldTextureLight(out);
    }

    ri.Printf(PRINT_ALL, "DX12: loaded BSP world %s (%d surfaces, %d verts, %d indexes)\n",
        dx12_worldName, dx12_numWorldSurfaces, dx12_numWorldVerts, dx12_numWorldIndexes);
    if (dx12_numWorldLightmaps > 0) {
        ri.Printf(PRINT_ALL, "DX12: loaded BSP lightmaps %d\n", dx12_numWorldLightmaps);
    }
    DX12_RecordWorldLoaded(dx12_numWorldSurfaces, dx12_numWorldVerts, dx12_numWorldIndexes);
    DX12_RecordWorldMaterialCounts(opaqueSurfaces, alphaTestSurfaces, translucentSurfaces);
    DX12_LoadWorldVisibility(fileBuffer, fileLength, &header, header.version);
    if (!DX12_CreateWorldGpuBuffers()) {
        ri.Printf(PRINT_WARNING, "DX12: world GPU buffers failed, using CPU projection fallback\n");
    }
    DX12_LoadWorldStaticModels(fileBuffer, fileLength, &header);
    if (DX12_CurrentStaticTextureLightCount() > 0) {
        ri.Printf(PRINT_ALL, "DX12: static texture lights %d\n", DX12_CurrentStaticTextureLightCount());
    }

    ri.FS_FreeFile(fileBuffer);
}

static void DX12_FlushWorldBatch(qhandle_t hShader, qboolean translucent, qboolean forceNoCull, dx12_vertex_t *verts, int *numVerts)
{
    if (*numVerts > 0) {
        DX12_DrawWorldTriangleListEx(hShader, verts, *numVerts, translucent, forceNoCull);
        *numVerts = 0;
    }
}

static float DX12_WorldViewDepth(const refdef_t *fd, const vec3_t point)
{
    vec3_t local;
    VectorSubtract(point, fd->vieworg, local);
    return DotProduct(local, fd->viewaxis[0]);
}

static void DX12_InterpolateWorldVertex(dx12_world_clip_vertex_t *out, const dx12_world_clip_vertex_t *a, const dx12_world_clip_vertex_t *b, float t)
{
    out->depth = a->depth + (b->depth - a->depth) * t;
    for (int i = 0; i < 3; i++) {
        out->v.xyz[i] = a->v.xyz[i] + (b->v.xyz[i] - a->v.xyz[i]) * t;
    }
    out->v.st[0] = a->v.st[0] + (b->v.st[0] - a->v.st[0]) * t;
    out->v.st[1] = a->v.st[1] + (b->v.st[1] - a->v.st[1]) * t;
    for (int i = 0; i < 4; i++) {
        const float color = (float)a->v.color[i] + ((float)b->v.color[i] - (float)a->v.color[i]) * t;
        out->v.color[i] = (byte)(color < 0.0f ? 0.0f : (color > 255.0f ? 255.0f : color));
    }
}

static int DX12_ClipWorldTriangleToNear(const refdef_t *fd, const dx12_world_vertex_t *a, const dx12_world_vertex_t *b, const dx12_world_vertex_t *c, dx12_world_clip_vertex_t *out)
{
    dx12_world_clip_vertex_t in[3] = {};
    dx12_world_clip_vertex_t tmp[5] = {};
    int inCount = 3;
    int outCount = 0;

    in[0].v = *a;
    in[1].v = *b;
    in[2].v = *c;
    for (int i = 0; i < 3; i++) {
        in[i].depth = DX12_WorldViewDepth(fd, in[i].v.xyz);
    }

    dx12_world_clip_vertex_t prev = in[inCount - 1];
    qboolean prevInside = prev.depth >= DX12_WORLD_NEAR_DEPTH;
    for (int i = 0; i < inCount; i++) {
        const dx12_world_clip_vertex_t cur = in[i];
        const qboolean curInside = cur.depth >= DX12_WORLD_NEAR_DEPTH;

        if (curInside != prevInside) {
            const float denom = cur.depth - prev.depth;
            const float t = denom != 0.0f ? (DX12_WORLD_NEAR_DEPTH - prev.depth) / denom : 0.0f;
            DX12_InterpolateWorldVertex(&tmp[outCount++], &prev, &cur, t);
        }
        if (curInside) {
            tmp[outCount++] = cur;
        }

        prev = cur;
        prevInside = curInside;
    }

    for (int i = 0; i < outCount; i++) {
        out[i] = tmp[i];
    }
    return outCount;
}

static qboolean DX12_ProjectWorldVertex(const refdef_t *fd, const dx12_world_vertex_t *in, dx12_vertex_t *out)
{
    float cx, cy, cz, cw;
    if (!DX12_ProjectPointToClip(fd, in->xyz, &cx, &cy, &cz, &cw, NULL)) {
        return qfalse;
    }

    out->x = cx;
    out->y = cy;
    out->z = cz;
    out->w = cw;
    out->u = in->st[0];
    out->v = in->st[1];
    out->r = (float)in->color[0] / 255.0f;
    out->g = (float)in->color[1] / 255.0f;
    out->b = (float)in->color[2] / 255.0f;
    out->a = (float)in->color[3] / 255.0f;
    out->wx = in->xyz[0];
    out->wy = in->xyz[1];
    out->wz = in->xyz[2];
    out->worldValid = 2.0f;
    out->nx = in->normal[0];
    out->ny = in->normal[1];
    out->nz = in->normal[2];
    out->normalValid = in->normalValid ? 1.0f : 0.0f;
    return qtrue;
}

static float DX12_ClipPlaneDistance(const dx12_vertex_t *v, int plane)
{
    switch (plane) {
    case 0: return v->x + v->w;
    case 1: return v->w - v->x;
    case 2: return v->y + v->w;
    case 3: return v->w - v->y;
    case 4: return v->z;
    case 5: return v->w - v->z;
    default: return 0.0f;
    }
}

static void DX12_InterpolateClipVertex(dx12_vertex_t *out, const dx12_vertex_t *a, const dx12_vertex_t *b, float t)
{
    out->x = a->x + (b->x - a->x) * t;
    out->y = a->y + (b->y - a->y) * t;
    out->z = a->z + (b->z - a->z) * t;
    out->w = a->w + (b->w - a->w) * t;
    out->u = a->u + (b->u - a->u) * t;
    out->v = a->v + (b->v - a->v) * t;
    out->r = a->r + (b->r - a->r) * t;
    out->g = a->g + (b->g - a->g) * t;
    out->b = a->b + (b->b - a->b) * t;
    out->a = a->a + (b->a - a->a) * t;
    out->wx = a->wx + (b->wx - a->wx) * t;
    out->wy = a->wy + (b->wy - a->wy) * t;
    out->wz = a->wz + (b->wz - a->wz) * t;
    out->worldValid = (a->worldValid > 1.5f || b->worldValid > 1.5f) ? 2.0f : ((a->worldValid != 0.0f || b->worldValid != 0.0f) ? 1.0f : 0.0f);
    out->nx = a->nx + (b->nx - a->nx) * t;
    out->ny = a->ny + (b->ny - a->ny) * t;
    out->nz = a->nz + (b->nz - a->nz) * t;
    out->normalValid = (a->normalValid > 0.5f && b->normalValid > 0.5f) ? 1.0f : 0.0f;
}

static int DX12_ClipProjectedPolygonAgainstPlane(const dx12_vertex_t *inVerts, int inCount, dx12_vertex_t *outVerts, int plane)
{
    int outCount = 0;
    dx12_vertex_t prev = inVerts[inCount - 1];
    float prevDist = DX12_ClipPlaneDistance(&prev, plane);
    qboolean prevInside = prevDist >= 0.0f ? qtrue : qfalse;

    for (int i = 0; i < inCount; i++) {
        const dx12_vertex_t cur = inVerts[i];
        const float curDist = DX12_ClipPlaneDistance(&cur, plane);
        const qboolean curInside = curDist >= 0.0f ? qtrue : qfalse;

        if (curInside != prevInside) {
            const float denom = prevDist - curDist;
            const float t = denom != 0.0f ? prevDist / denom : 0.0f;
            if (outCount >= DX12_WORLD_MAX_CLIP_VERTS) {
                return 0;
            }
            DX12_InterpolateClipVertex(&outVerts[outCount++], &prev, &cur, t);
        }
        if (curInside) {
            if (outCount >= DX12_WORLD_MAX_CLIP_VERTS) {
                return 0;
            }
            outVerts[outCount++] = cur;
        }

        prev = cur;
        prevDist = curDist;
        prevInside = curInside;
    }

    return outCount;
}

static int DX12_ClipProjectedPolygon(const dx12_vertex_t *inVerts, int inCount, dx12_vertex_t *outVerts)
{
    if (inCount < 3 || inCount > DX12_WORLD_MAX_CLIP_VERTS) {
        return 0;
    }

    for (int i = 0; i < inCount; i++) {
        dx12_worldClipTempA[i] = inVerts[i];
    }

    int count = inCount;
    for (int plane = 0; plane < 6; plane++) {
        count = DX12_ClipProjectedPolygonAgainstPlane(dx12_worldClipTempA, count, dx12_worldClipTempB, plane);
        if (count < 3) {
            return 0;
        }
        for (int i = 0; i < count; i++) {
            dx12_worldClipTempA[i] = dx12_worldClipTempB[i];
        }
    }

    for (int i = 0; i < count; i++) {
        outVerts[i] = dx12_worldClipTempA[i];
    }
    return count;
}

static void DX12_RenderWorldSurface(const refdef_t *fd, const dx12_world_surface_t *surface, qboolean translucentPass)
{
    dx12_vertex_t *batch = dx12_worldFallbackBatch;
    int batchVerts = 0;

    if (!surface || surface->numIndexes < 3) {
        return;
    }

    dx12_stats.worldVisitedSurfaces++;
    for (int i = 0; i + 2 < surface->numIndexes; i += 3) {
        const int index0 = dx12_worldIndexes[surface->firstIndex + i + 0];
        const int index1 = dx12_worldIndexes[surface->firstIndex + i + 1];
        const int index2 = dx12_worldIndexes[surface->firstIndex + i + 2];

        dx12_stats.worldInputTris++;
        if (index0 < 0 || index0 >= dx12_numWorldVerts || index1 < 0 || index1 >= dx12_numWorldVerts || index2 < 0 || index2 >= dx12_numWorldVerts) {
            dx12_stats.worldClippedTris++;
            continue;
        }

        const int clippedCount = DX12_ClipWorldTriangleToNear(fd, &dx12_worldVerts[index0], &dx12_worldVerts[index1], &dx12_worldVerts[index2], dx12_worldClipScratch);
        if (clippedCount < 3) {
            dx12_stats.worldClippedTris++;
            continue;
        }

        qboolean projectFailed = qfalse;
        for (int j = 0; j < clippedCount; j++) {
            if (!DX12_ProjectWorldVertex(fd, &dx12_worldClipScratch[j].v, &dx12_worldProjectedScratch[j])) {
                projectFailed = qtrue;
                break;
            }
        }
        if (projectFailed) {
            dx12_stats.worldClippedTris++;
            continue;
        }

        const int clippedProjectedCount = DX12_ClipProjectedPolygon(dx12_worldProjectedScratch, clippedCount, dx12_worldClippedProjectedScratch);
        if (clippedProjectedCount < 3) {
            dx12_stats.worldClippedTris++;
            continue;
        }

        for (int j = 1; j + 1 < clippedProjectedCount; j++) {
            if (batchVerts + 3 > DX12_WORLD_BATCH_VERTS) {
                DX12_FlushWorldBatch(surface->hShader, translucentPass, surface->forceNoCull, batch, &batchVerts);
            }
            batch[batchVerts++] = dx12_worldClippedProjectedScratch[0];
            batch[batchVerts++] = dx12_worldClippedProjectedScratch[j];
            batch[batchVerts++] = dx12_worldClippedProjectedScratch[j + 1];
            dx12_stats.worldDrawnTris++;
        }
    }

    DX12_FlushWorldBatch(surface->hShader, translucentPass, surface->forceNoCull, batch, &batchVerts);
}

static qboolean DX12_WorldGpuBatchCulled(const refdef_t *fd, const dx12_world_gpu_batch_t *batch)
{
    return (batch && DX12_BoundingSphereCulled(fd, batch->center, batch->radius)) ? qtrue : qfalse;
}

static void DX12_DrawWorldGpuBatch(const refdef_t *fd, const dx12_world_gpu_batch_t *batch, qboolean translucentPass)
{
    if (!batch || batch->numIndexes < 3 || !dx12.frameOpen || !dx12_worldGpuReady) {
        return;
    }

    dx12_stats.worldGpuBatchesTested++;
    dx12_stats.worldVisitedSurfaces++;
    dx12_stats.worldInputTris += batch->numIndexes / 3;

    if (!DX12_WorldGpuBatchVisible(fd, batch)) {
        dx12_stats.worldGpuBatchesCulled++;
        return;
    }

    if (DX12_WorldGpuBatchCulled(fd, batch)) {
        dx12_stats.worldGpuBatchesCulled++;
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(batch->hShader);
    if (!material) {
        return;
    }

    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &dx12_worldVbv);
    dx12.commandList->IASetIndexBuffer(&dx12_worldIbv);

    int drawnIndexes = 0;
    auto drawMaterial = [&](qhandle_t hShader) {
        dx12_material_t *drawMaterial = DX12_MaterialForHandle(hShader);
        if (!drawMaterial || DX12_MaterialUsesTranslucentPass(hShader) != translucentPass) {
            return;
        }
        dx12.commandList->SetPipelineState(DX12_WorldPsoForMaterialEx(hShader, translucentPass, batch->forceNoCull));
        DX12_BindMaterial(hShader);
        drawnIndexes += DX12_DrawWorldGpuVisibleRanges(fd, batch, hShader, translucentPass);
    };

    drawMaterial(batch->hShader);
    const int layerCount = DX12_MaterialLayerCount(batch->hShader);
    for (int layer = 0; layer < layerCount; layer++) {
        drawMaterial(DX12_MaterialLayerHandle(batch->hShader, layer));
    }

    if (drawnIndexes > 0) {
        dx12_stats.worldGpuBatchesDrawn++;
    } else {
        dx12_stats.worldGpuBatchesCulled++;
    }
}

static qboolean DX12_WorldMaterialCastsShadow(qhandle_t hShader)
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

void DX12_RenderWorldShadowCasters(const refdef_t *fd)
{
    if (!fd || !dx12.frameOpen || !dx12.commandList || !dx12_worldGpuReady || dx12_worldGpuBatches.empty()) {
        return;
    }

    DX12_UpdateWorldVisibility(fd);
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &dx12_worldVbv);
    dx12.commandList->IASetIndexBuffer(&dx12_worldIbv);

    for (size_t i = 0; i < dx12_worldGpuBatches.size(); i++) {
        const dx12_world_gpu_batch_t *batch = &dx12_worldGpuBatches[i];
        if (!batch || batch->translucent || batch->numIndexes < 3 || !DX12_WorldMaterialCastsShadow(batch->hShader)) {
            continue;
        }
        if (DX12_ShadowCasterSphereCulled(batch->center, batch->radius)) {
            continue;
        }
        if (!DX12_WorldGpuBatchVisible(fd, batch)) {
            continue;
        }
        dx12.commandList->DrawIndexedInstanced((UINT)batch->numIndexes, 1, (UINT)batch->firstIndex, 0, 0);
    }
}

static qboolean DX12_BrushEntityAxisValid(const refEntity_t *ent)
{
    if (!ent) {
        return qfalse;
    }

    const float len0 = DotProduct(ent->axis[0], ent->axis[0]);
    const float len1 = DotProduct(ent->axis[1], ent->axis[1]);
    const float len2 = DotProduct(ent->axis[2], ent->axis[2]);
    return (len0 > 0.0001f && len1 > 0.0001f && len2 > 0.0001f) ? qtrue : qfalse;
}

static void DX12_FillBrushModelVertex(dx12_vertex_t *out, const refEntity_t *ent, const dx12_world_vertex_t *in)
{
    vec3_t axis[3];
    const float entityScale = (ent && ent->scale != 0.0f) ? ent->scale : 1.0f;

    if (!out || !in || !ent) {
        return;
    }

    if (DX12_BrushEntityAxisValid(ent)) {
        AxisCopy(ent->axis, axis);
    } else {
        AxisClear(axis);
    }

    out->x = ent->origin[0] + (axis[0][0] * in->xyz[0] + axis[1][0] * in->xyz[1] + axis[2][0] * in->xyz[2]) * entityScale;
    out->y = ent->origin[1] + (axis[0][1] * in->xyz[0] + axis[1][1] * in->xyz[1] + axis[2][1] * in->xyz[2]) * entityScale;
    out->z = ent->origin[2] + (axis[0][2] * in->xyz[0] + axis[1][2] * in->xyz[1] + axis[2][2] * in->xyz[2]) * entityScale;
    out->w = 1.0f;
    out->u = in->st[0];
    out->v = in->st[1];
    out->r = (float)in->color[0] / 255.0f;
    out->g = (float)in->color[1] / 255.0f;
    out->b = (float)in->color[2] / 255.0f;
    out->a = (float)in->color[3] / 255.0f;
    out->wx = out->x;
    out->wy = out->y;
    out->wz = out->z;
    out->worldValid = 2.0f;
    out->nx = axis[0][0] * in->normal[0] + axis[1][0] * in->normal[1] + axis[2][0] * in->normal[2];
    out->ny = axis[0][1] * in->normal[0] + axis[1][1] * in->normal[1] + axis[2][1] * in->normal[2];
    out->nz = axis[0][2] * in->normal[0] + axis[1][2] * in->normal[1] + axis[2][2] * in->normal[2];
    out->normalValid = in->normalValid ? 1.0f : 0.0f;
}

static void DX12_FlushBrushModelBatch(const refdef_t *fd, qhandle_t hShader, qboolean translucent, qboolean forceNoCull, dx12_vertex_t *verts, int *numVerts)
{
    if (!fd || !verts || !numVerts || *numVerts <= 0) {
        return;
    }

    DX12_DrawWorldSpaceTriangleListEx(fd, hShader, verts, *numVerts, translucent, forceNoCull);
    *numVerts = 0;
}

static void DX12_RenderBrushModelSurface(const refdef_t *fd, const refEntity_t *ent, const dx12_world_surface_t *surface, qboolean translucentPass)
{
    if (!fd || !ent || !surface || surface->numIndexes < 3 || !dx12_worldVerts || !dx12_worldIndexes) {
        return;
    }

    dx12_vertex_t *batch = dx12_brushModelBatch;
    int batchVerts = 0;

    for (int i = 0; i + 2 < surface->numIndexes; i += 3) {
        const int i0 = dx12_worldIndexes[surface->firstIndex + i + 0];
        const int i1 = dx12_worldIndexes[surface->firstIndex + i + 1];
        const int i2 = dx12_worldIndexes[surface->firstIndex + i + 2];
        if (i0 < 0 || i0 >= dx12_numWorldVerts || i1 < 0 || i1 >= dx12_numWorldVerts || i2 < 0 || i2 >= dx12_numWorldVerts) {
            continue;
        }
        if (batchVerts + 3 > DX12_WORLD_BATCH_VERTS) {
            DX12_FlushBrushModelBatch(fd, surface->hShader, translucentPass, surface->forceNoCull, batch, &batchVerts);
        }

        DX12_FillBrushModelVertex(&batch[batchVerts++], ent, &dx12_worldVerts[i0]);
        DX12_FillBrushModelVertex(&batch[batchVerts++], ent, &dx12_worldVerts[i1]);
        DX12_FillBrushModelVertex(&batch[batchVerts++], ent, &dx12_worldVerts[i2]);
    }

    DX12_FlushBrushModelBatch(fd, surface->hShader, translucentPass, surface->forceNoCull, batch, &batchVerts);
}

static void DX12_FlushBrushModelShadowBatch(dx12_vertex_t *verts, int *numVerts)
{
    if (!verts || !numVerts || *numVerts <= 0 || !dx12.frameOpen || !dx12.commandList || !dx12.vertexMapped[dx12.frameIndex]) {
        return;
    }

    const UINT bytesNeeded = (UINT)sizeof(dx12_vertex_t) * (UINT)(*numVerts);
    if (dx12.vertexOffset + bytesNeeded > (UINT)(sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS)) {
        *numVerts = 0;
        return;
    }

    memcpy(dx12.vertexMapped[dx12.frameIndex] + dx12.vertexOffset, verts, bytesNeeded);

    D3D12_VERTEX_BUFFER_VIEW vbv = {};
    vbv.BufferLocation = dx12.vertexUpload[dx12.frameIndex]->GetGPUVirtualAddress() + dx12.vertexOffset;
    vbv.SizeInBytes = bytesNeeded;
    vbv.StrideInBytes = sizeof(dx12_vertex_t);
    dx12.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    dx12.commandList->IASetVertexBuffers(0, 1, &vbv);
    dx12.commandList->DrawInstanced((UINT)(*numVerts), 1, 0, 0);
    dx12.vertexOffset += bytesNeeded;
    *numVerts = 0;
}

static void DX12_RenderBrushModelShadowSurface(const refEntity_t *ent, const dx12_world_surface_t *surface)
{
    if (!ent || !surface || surface->translucent || surface->numIndexes < 3 || !dx12_worldVerts || !dx12_worldIndexes) {
        return;
    }
    if (!DX12_WorldMaterialCastsShadow(surface->hShader)) {
        return;
    }

    dx12_vertex_t *batch = dx12_brushModelBatch;
    int batchVerts = 0;
    for (int i = 0; i + 2 < surface->numIndexes; i += 3) {
        const int i0 = dx12_worldIndexes[surface->firstIndex + i + 0];
        const int i1 = dx12_worldIndexes[surface->firstIndex + i + 1];
        const int i2 = dx12_worldIndexes[surface->firstIndex + i + 2];
        if (i0 < 0 || i0 >= dx12_numWorldVerts || i1 < 0 || i1 >= dx12_numWorldVerts || i2 < 0 || i2 >= dx12_numWorldVerts) {
            continue;
        }
        if (batchVerts + 3 > DX12_WORLD_BATCH_VERTS) {
            DX12_FlushBrushModelShadowBatch(batch, &batchVerts);
        }

        DX12_FillBrushModelVertex(&batch[batchVerts++], ent, &dx12_worldVerts[i0]);
        DX12_FillBrushModelVertex(&batch[batchVerts++], ent, &dx12_worldVerts[i1]);
        DX12_FillBrushModelVertex(&batch[batchVerts++], ent, &dx12_worldVerts[i2]);
    }

    DX12_FlushBrushModelShadowBatch(batch, &batchVerts);
}

static void DX12_RenderBrushModelShadowEntity(const refEntity_t *ent)
{
    if (!ent || ent->reType != RT_MODEL || (ent->renderfx & (RF_NOSHADOW | RF_FIRST_PERSON | RF_DEPTHHACK | RF_SKYENTITY | RF_DONTDRAW | RF_SHADOW_PLANE))) {
        return;
    }

    const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
    if (!model || !model->isInlineBrush || model->inlineBrushIndex <= 0 || model->inlineBrushIndex >= dx12_numWorldBModels || !dx12_worldBModels || !dx12_worldSurfaceLookup) {
        return;
    }

    const float entityScale = ent->scale != 0.0f ? fabsf(ent->scale) : 1.0f;
    const float radius = DX12_WorldBrushModelRadius(model->inlineBrushIndex) * entityScale + 32.0f;
    if (DX12_ShadowCasterSphereCulled(ent->origin, radius)) {
        return;
    }

    const dx12_world_bmodel_t *bmodel = &dx12_worldBModels[model->inlineBrushIndex];
    for (int i = 0; i < bmodel->numSurfaces; i++) {
        const int sourceSurface = bmodel->firstSurface + i;
        if (sourceSurface < 0 || sourceSurface >= dx12_numSourceWorldSurfaces) {
            continue;
        }

        const int surfaceIndex = dx12_worldSurfaceLookup[sourceSurface];
        if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces) {
            continue;
        }
        DX12_RenderBrushModelShadowSurface(ent, &dx12_worldSurfaces[surfaceIndex]);
    }
}

static void DX12_RenderBrushModelShadowCallback(const refEntity_t *ent, void *userData)
{
    (void)userData;
    DX12_RenderBrushModelShadowEntity(ent);
}

void DX12_RenderBrushModelShadowCasters()
{
    if (!dx12.frameOpen || !dx12.commandList) {
        return;
    }
    DX12_ForEachSceneEntity(DX12_RenderBrushModelShadowCallback, NULL);
}

void DX12_RenderBrushModelEntity(const refdef_t *fd, const refEntity_t *ent, qboolean translucentPass)
{
    if (!fd || !ent || ent->reType != RT_MODEL || (ent->renderfx & RF_DONTDRAW)) {
        return;
    }

    const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
    if (!model || !model->isInlineBrush || model->inlineBrushIndex <= 0 || model->inlineBrushIndex >= dx12_numWorldBModels || !dx12_worldBModels || !dx12_worldSurfaceLookup) {
        return;
    }

    const dx12_world_bmodel_t *bmodel = &dx12_worldBModels[model->inlineBrushIndex];
    for (int i = 0; i < bmodel->numSurfaces; i++) {
        const int sourceSurface = bmodel->firstSurface + i;
        if (sourceSurface < 0 || sourceSurface >= dx12_numSourceWorldSurfaces) {
            continue;
        }

        const int surfaceIndex = dx12_worldSurfaceLookup[sourceSurface];
        if (surfaceIndex < 0 || surfaceIndex >= dx12_numWorldSurfaces) {
            continue;
        }

        const dx12_world_surface_t *surface = &dx12_worldSurfaces[surfaceIndex];
        if (!DX12_MaterialHasPass(surface->hShader, translucentPass)) {
            continue;
        }

        DX12_RenderBrushModelSurface(fd, ent, surface, translucentPass);
    }
}

static void DX12_RenderWorldGpu(const refdef_t *fd)
{
    if (!dx12.frameOpen) {
        DX12_BeginFrame();
    }
    if (!dx12.frameOpen || !dx12_worldGpuReady) {
        return;
    }

    DX12_SetWorldViewConstants(fd);
    DX12_UpdateWorldVisibility(fd);
    for (size_t pass = 0; pass < 2; pass++) {
        const qboolean translucentPass = pass ? qtrue : qfalse;
        for (size_t i = 0; i < dx12_worldGpuBatches.size(); i++) {
            if (DX12_MaterialHasPass(dx12_worldGpuBatches[i].hShader, translucentPass)) {
                DX12_DrawWorldGpuBatch(fd, &dx12_worldGpuBatches[i], translucentPass);
            }
        }
    }
}

void DX12_RenderWorld(const refdef_t *fd)
{
    if (!fd || !dx12_worldVerts || !dx12_worldIndexes || !dx12_worldSurfaces || dx12_numWorldSurfaces <= 0) {
        return;
    }

    if (!r_dx12GpuWorld) {
        r_dx12GpuWorld = ri.Cvar_Get("r_dx12GpuWorld", "1", CVAR_ARCHIVE);
    }

    const qboolean useGpuWorld = (!r_dx12GpuWorld || r_dx12GpuWorld->integer) ? qtrue : qfalse;
    if (useGpuWorld && dx12_worldGpuReady) {
        DX12_RenderWorldGpu(fd);
        return;
    }

    DX12_UpdateWorldVisibility(fd);
    for (int i = 0; i < dx12_numWorldSurfaces; i++) {
        if (dx12_worldSurfaces[i].drawInWorld &&
            DX12_MaterialHasPass(dx12_worldSurfaces[i].hShader, qfalse) &&
            DX12_WorldSurfaceDrawableForView(fd, &dx12_worldSurfaces[i]) && DX12_WorldSurfaceVisible(i)) {
            DX12_RenderWorldSurface(fd, &dx12_worldSurfaces[i], qfalse);
        }
    }

    for (int i = 0; i < dx12_numWorldSurfaces; i++) {
        if (dx12_worldSurfaces[i].drawInWorld &&
            DX12_MaterialHasPass(dx12_worldSurfaces[i].hShader, qtrue) &&
            DX12_WorldSurfaceDrawableForView(fd, &dx12_worldSurfaces[i]) && DX12_WorldSurfaceVisible(i)) {
            DX12_RenderWorldSurface(fd, &dx12_worldSurfaces[i], qtrue);
        }
    }
}
