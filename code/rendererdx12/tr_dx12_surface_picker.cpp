#include "tr_dx12_private.h"

#include <stdarg.h>
#include <vector>

struct dx12_surface_picker_entry_t {
    int drawId = -1;
    UINT64 frameNumber = 0;
    char stableKey[1024] = "";
    int duplicateOrdinal = 0;
    char category[32] = "";
    char pass[32] = "";
    char source[64] = "";
    char materialName[DX12_MAX_ASSET_PATH] = "";
    char modelName[DX12_MAX_ASSET_PATH] = "";
    char surfaceName[DX12_MAX_ASSET_PATH] = "";
    qhandle_t hShader = 0;
    int textureWidth = 0;
    int textureHeight = 0;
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
    qboolean materialAlphaTest = qfalse;
    qboolean materialTranslucent = qfalse;
    qboolean materialDepthWrite = qfalse;
    qboolean materialDepthEqual = qfalse;
    qboolean materialDepthBias = qfalse;
    qboolean materialTwoSided = qfalse;
    qboolean materialCutout = qfalse;
    qboolean materialBlendedAlpha = qfalse;
    dx12_blend_mode_t blendMode = DX12_BLEND_OPAQUE;
    int layerCount = 0;
    UINT srvIndex = 0;
};

static cvar_t *r_dx12SurfacePicker = NULL;
static std::vector<dx12_surface_picker_entry_t> dx12_surfacePickerEntries;
static int dx12_surfacePickerSelected = -1;
static char dx12_surfacePickerSelectedKey[1024] = "";
static int dx12_surfacePickerSelectedOrdinal = 0;
static qboolean dx12_surfacePickerActive = qfalse;
static qboolean dx12_surfacePickerPgUpDown = qfalse;
static qboolean dx12_surfacePickerPgDnDown = qfalse;
static qboolean dx12_surfacePickerInsertDown = qfalse;

static qboolean DX12_SurfacePickerEnabled()
{
    if (!r_dx12SurfacePicker) {
        r_dx12SurfacePicker = ri.Cvar_Get("r_dx12SurfacePicker", "1", CVAR_ARCHIVE);
    }
    return (!r_dx12SurfacePicker || r_dx12SurfacePicker->integer) ? qtrue : qfalse;
}

static void DX12_SurfacePickerCopyString(char *dst, size_t dstSize, const char *src)
{
    if (!dst || dstSize == 0) {
        return;
    }
    if (!src) {
        src = "";
    }
    snprintf(dst, dstSize, "%s", src);
    dst[dstSize - 1] = '\0';
}

static const char *DX12_SurfacePickerBlendName(dx12_blend_mode_t blendMode)
{
    switch (blendMode) {
    case DX12_BLEND_OPAQUE:
        return "opaque";
    case DX12_BLEND_ALPHA:
        return "alpha";
    case DX12_BLEND_INVERSE_ALPHA:
        return "inverse_alpha";
    case DX12_BLEND_ADDITIVE:
        return "additive";
    case DX12_BLEND_FILTER:
        return "filter";
    case DX12_BLEND_PREMULTIPLIED_ALPHA:
        return "premultiplied_alpha";
    case DX12_BLEND_ONE_SRC_ALPHA:
        return "one_src_alpha";
    case DX12_BLEND_ZERO_ONE:
        return "zero_one";
    case DX12_BLEND_ZERO_INV_SRC_COLOR:
        return "zero_inv_src_color";
    case DX12_BLEND_ONE_INV_SRC_COLOR:
        return "one_inv_src_color";
    case DX12_BLEND_DST_COLOR_ONE:
        return "dst_color_one";
    case DX12_BLEND_DST_ALPHA_ZERO:
        return "dst_alpha_zero";
    default:
        return "unknown";
    }
}

static void DX12_SurfacePickerAppend(char *buffer, size_t bufferSize, size_t *offset, const char *fmt, ...)
{
    if (!buffer || !offset || *offset >= bufferSize) {
        return;
    }

    va_list args;
    va_start(args, fmt);
    const int written = vsnprintf(buffer + *offset, bufferSize - *offset, fmt, args);
    va_end(args);

    if (written <= 0) {
        return;
    }
    const size_t available = bufferSize - *offset;
    *offset += (size_t)written < available ? (size_t)written : available - 1u;
}

static const dx12_surface_picker_entry_t *DX12_SurfacePickerSelectedEntry()
{
    if (dx12_surfacePickerSelected < 0 || dx12_surfacePickerSelected >= (int)dx12_surfacePickerEntries.size()) {
        return NULL;
    }
    return &dx12_surfacePickerEntries[(size_t)dx12_surfacePickerSelected];
}

static void DX12_SurfacePickerBuildStableKey(dx12_surface_picker_entry_t *entry)
{
    if (!entry) {
        return;
    }

    snprintf(
        entry->stableKey,
        sizeof(entry->stableKey),
        "%s|%s|%s|%s|%s|%s|ss=%d|st=%d|sm=%d|ent=%d|skin=%d|vm=%d|gpu=%d|idx=%d",
        entry->category,
        entry->pass,
        entry->source,
        entry->materialName,
        entry->modelName,
        entry->surfaceName,
        entry->sourceSurface,
        entry->sourceTerrainPatch,
        entry->sourceModel,
        entry->entityNumber,
        entry->skinNum,
        entry->viewModel,
        entry->gpuSkinned,
        entry->indexed);
    entry->stableKey[sizeof(entry->stableKey) - 1] = '\0';
}

static int DX12_SurfacePickerFindSelectedIndex()
{
    if (!dx12_surfacePickerSelectedKey[0]) {
        return -1;
    }

    for (size_t i = 0; i < dx12_surfacePickerEntries.size(); i++) {
        const dx12_surface_picker_entry_t &entry = dx12_surfacePickerEntries[i];
        if (entry.duplicateOrdinal == dx12_surfacePickerSelectedOrdinal &&
            strcmp(entry.stableKey, dx12_surfacePickerSelectedKey) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static void DX12_SurfacePickerAdoptSelection()
{
    const dx12_surface_picker_entry_t *entry = DX12_SurfacePickerSelectedEntry();
    if (!entry) {
        dx12_surfacePickerSelectedKey[0] = '\0';
        dx12_surfacePickerSelectedOrdinal = 0;
        return;
    }

    DX12_SurfacePickerCopyString(dx12_surfacePickerSelectedKey, sizeof(dx12_surfacePickerSelectedKey), entry->stableKey);
    dx12_surfacePickerSelectedOrdinal = entry->duplicateOrdinal;
}

static void DX12_SurfacePickerPrintSelection(const char *reason)
{
    const int count = (int)dx12_surfacePickerEntries.size();
    const dx12_surface_picker_entry_t *entry = DX12_SurfacePickerSelectedEntry();
    if (!entry) {
        ri.Printf(PRINT_ALL, "DX12 picker: %s, selected %d/%d, waiting for draw calls\n",
            reason ? reason : "selected", dx12_surfacePickerSelected + 1, count);
        return;
    }

    ri.Printf(PRINT_ALL, "DX12 picker: %s %d/%d category=%s pass=%s source=%s material=%s model=%s surface=%s verts=%d indexes=%d\n",
        reason ? reason : "selected",
        dx12_surfacePickerSelected + 1,
        count,
        entry->category,
        entry->pass,
        entry->source,
        entry->materialName,
        entry->modelName,
        entry->surfaceName,
        entry->numVerts,
        entry->numIndexes);
}

static void DX12_SurfacePickerDumpSelected()
{
    const dx12_surface_picker_entry_t *entry = DX12_SurfacePickerSelectedEntry();
    if (!entry) {
        ri.Printf(PRINT_ALL, "DX12 picker: Insert pressed, but no selected draw call is available yet\n");
        return;
    }

    char dump[4096];
    size_t offset = 0;
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "DX12 surface picker dump\n");
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "frame: %I64u\n", entry->frameNumber);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "selected: %d / %d\n", dx12_surfacePickerSelected + 1, (int)dx12_surfacePickerEntries.size());
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "drawId: %d\n", entry->drawId);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "stableKey: %s\n", entry->stableKey);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "duplicateOrdinal: %d\n", entry->duplicateOrdinal);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "category: %s\n", entry->category);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "pass: %s\n", entry->pass);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "source: %s\n", entry->source);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "material: %s\n", entry->materialName);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "hShader: %d srvIndex: %u texture: %dx%d\n", entry->hShader, entry->srvIndex, entry->textureWidth, entry->textureHeight);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "blend: %s alphaTest: %d translucent: %d depthWrite: %d depthEqual: %d depthBias: %d twoSided: %d cutoutAlpha: %d blendedAlpha: %d layers: %d\n",
        DX12_SurfacePickerBlendName(entry->blendMode),
        entry->materialAlphaTest,
        entry->materialTranslucent,
        entry->materialDepthWrite,
        entry->materialDepthEqual,
        entry->materialDepthBias,
        entry->materialTwoSided,
        entry->materialCutout,
        entry->materialBlendedAlpha,
        entry->layerCount);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "draw: indexed=%d firstIndex=%d numIndexes=%d numVerts=%d depthTest=%d translucentPass=%d forceNoCull=%d gpuSkinned=%d viewModel=%d\n",
        entry->indexed,
        entry->firstIndex,
        entry->numIndexes,
        entry->numVerts,
        entry->depthTest,
        entry->translucentPass,
        entry->forceNoCull,
        entry->gpuSkinned,
        entry->viewModel);
    DX12_SurfacePickerAppend(dump, sizeof(dump), &offset, "model: %s sourceModel=%d sourceSurface=%d sourceTerrainPatch=%d entityNumber=%d skinNum=%d surface=%s\n",
        entry->modelName,
        entry->sourceModel,
        entry->sourceSurface,
        entry->sourceTerrainPatch,
        entry->entityNumber,
        entry->skinNum,
        entry->surfaceName);

    ri.Printf(PRINT_ALL, "%s", dump);
    ri.FS_WriteFile("dx12_surface_picker_dump.txt", dump, (int)strlen(dump));
}

void DX12_InitSurfacePickerModule()
{
    r_dx12SurfacePicker = ri.Cvar_Get("r_dx12SurfacePicker", "1", CVAR_ARCHIVE);
    dx12_surfacePickerEntries.reserve(4096u);
}

void DX12_ShutdownSurfacePickerModule()
{
    dx12_surfacePickerEntries.clear();
    dx12_surfacePickerSelected = -1;
    dx12_surfacePickerSelectedKey[0] = '\0';
    dx12_surfacePickerSelectedOrdinal = 0;
    dx12_surfacePickerActive = qfalse;
}

void DX12_BeginSurfacePickerFrame()
{
    const qboolean enabled = DX12_SurfacePickerEnabled();
    const int previousCount = (int)dx12_surfacePickerEntries.size();
    const qboolean pgUpDown = (GetAsyncKeyState(VK_PRIOR) & 0x8000) != 0 ? qtrue : qfalse;
    const qboolean pgDnDown = (GetAsyncKeyState(VK_NEXT) & 0x8000) != 0 ? qtrue : qfalse;
    const qboolean insertDown = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0 ? qtrue : qfalse;
    const qboolean shiftDown = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 ? qtrue : qfalse;
    const int pickerStep = shiftDown ? 10 : 1;

    if (enabled) {
        const int resolvedIndex = DX12_SurfacePickerFindSelectedIndex();
        if (resolvedIndex >= 0) {
            dx12_surfacePickerSelected = resolvedIndex;
        } else if (dx12_surfacePickerActive && dx12_surfacePickerSelectedKey[0]) {
            dx12_surfacePickerSelected = -1;
        }

        if (pgDnDown && !dx12_surfacePickerPgDnDown) {
            if (!dx12_surfacePickerActive) {
                dx12_surfacePickerActive = qtrue;
                dx12_surfacePickerSelected = 0;
            } else if (previousCount > 0) {
                dx12_surfacePickerSelected = (dx12_surfacePickerSelected + pickerStep) % previousCount;
            } else {
                dx12_surfacePickerSelected = 0;
            }
            DX12_SurfacePickerAdoptSelection();
            DX12_SurfacePickerPrintSelection(shiftDown ? "Shift+PgDn" : "PgDn");
        }

        if (pgUpDown && !dx12_surfacePickerPgUpDown) {
            if (!dx12_surfacePickerActive) {
                dx12_surfacePickerActive = qtrue;
                dx12_surfacePickerSelected = previousCount > 0 ? previousCount - 1 : 0;
            } else if (previousCount > 0) {
                dx12_surfacePickerSelected = (dx12_surfacePickerSelected + previousCount - (pickerStep % previousCount)) % previousCount;
            } else {
                dx12_surfacePickerSelected = 0;
            }
            DX12_SurfacePickerAdoptSelection();
            DX12_SurfacePickerPrintSelection(shiftDown ? "Shift+PgUp" : "PgUp");
        }

        if (insertDown && !dx12_surfacePickerInsertDown) {
            DX12_SurfacePickerDumpSelected();
        }

        if (previousCount > 0 && dx12_surfacePickerSelected >= previousCount) {
            dx12_surfacePickerSelected = previousCount - 1;
        }
    } else {
        dx12_surfacePickerActive = qfalse;
        dx12_surfacePickerSelected = -1;
        dx12_surfacePickerSelectedKey[0] = '\0';
        dx12_surfacePickerSelectedOrdinal = 0;
    }

    dx12_surfacePickerPgUpDown = pgUpDown;
    dx12_surfacePickerPgDnDown = pgDnDown;
    dx12_surfacePickerInsertDown = insertDown;
    dx12_surfacePickerEntries.clear();
}

void DX12_SurfacePickerSetOverride(qboolean enabled)
{
    if (!dx12.commandList || !dx12.frameOpen) {
        return;
    }

    const float color[4] = {
        enabled ? 1.0f : 0.0f,
        0.0f,
        enabled ? 1.0f : 0.0f,
        enabled ? 0.92f : 0.0f
    };
    dx12.commandList->SetGraphicsRoot32BitConstants(1, 4, color, 24);
}

qboolean DX12_SurfacePickerWantsDraws()
{
    return (DX12_SurfacePickerEnabled() && dx12_surfacePickerActive) ? qtrue : qfalse;
}

int DX12_SurfacePickerRegisterDraw(const dx12_surface_picker_desc_t *desc)
{
    if (!DX12_SurfacePickerWantsDraws()) {
        return -1;
    }

    if (dx12_surfacePickerEntries.size() >= 65536u) {
        return -1;
    }

    dx12_surface_picker_entry_t entry;
    entry.drawId = (int)dx12_surfacePickerEntries.size();
    entry.frameNumber = dx12_stats.frameNumber;

    if (desc) {
        DX12_SurfacePickerCopyString(entry.category, sizeof(entry.category), desc->category);
        DX12_SurfacePickerCopyString(entry.pass, sizeof(entry.pass), desc->pass);
        DX12_SurfacePickerCopyString(entry.source, sizeof(entry.source), desc->source);
        DX12_SurfacePickerCopyString(entry.modelName, sizeof(entry.modelName), desc->modelName);
        DX12_SurfacePickerCopyString(entry.surfaceName, sizeof(entry.surfaceName), desc->surfaceName);
        entry.hShader = desc->hShader;
        entry.firstIndex = desc->firstIndex;
        entry.numIndexes = desc->numIndexes;
        entry.numVerts = desc->numVerts;
        entry.sourceSurface = desc->sourceSurface;
        entry.sourceTerrainPatch = desc->sourceTerrainPatch;
        entry.sourceModel = desc->sourceModel;
        entry.entityNumber = desc->entityNumber;
        entry.skinNum = desc->skinNum;
        entry.indexed = desc->indexed;
        entry.depthTest = desc->depthTest;
        entry.translucentPass = desc->translucentPass;
        entry.forceNoCull = desc->forceNoCull;
        entry.gpuSkinned = desc->gpuSkinned;
        entry.viewModel = desc->viewModel;
    }

    dx12_material_t *material = DX12_MaterialForHandle(entry.hShader);
    if (material) {
        if (!entry.materialName[0]) {
            DX12_SurfacePickerCopyString(entry.materialName, sizeof(entry.materialName), material->name);
        }
        entry.textureWidth = material->width;
        entry.textureHeight = material->height;
        entry.materialAlphaTest = material->alphaTest ? qtrue : qfalse;
        entry.materialTranslucent = material->translucent ? qtrue : qfalse;
        entry.materialDepthWrite = material->depthWrite ? qtrue : qfalse;
        entry.materialDepthEqual = material->depthEqual ? qtrue : qfalse;
        entry.materialDepthBias = material->depthBias ? qtrue : qfalse;
        entry.materialTwoSided = material->twoSided ? qtrue : qfalse;
        entry.materialCutout = material->hasCutoutAlpha ? qtrue : qfalse;
        entry.materialBlendedAlpha = material->hasBlendedAlpha ? qtrue : qfalse;
        entry.blendMode = material->blendMode;
        entry.layerCount = material->layerCount;
        entry.srvIndex = material->srvIndex;
    } else if (!entry.materialName[0]) {
        DX12_SurfacePickerCopyString(entry.materialName, sizeof(entry.materialName), "<missing material>");
    }

    DX12_SurfacePickerBuildStableKey(&entry);
    entry.duplicateOrdinal = 0;
    for (size_t i = 0; i < dx12_surfacePickerEntries.size(); i++) {
        if (strcmp(dx12_surfacePickerEntries[i].stableKey, entry.stableKey) == 0) {
            entry.duplicateOrdinal++;
        }
    }

    dx12_surfacePickerEntries.push_back(entry);
    if (!dx12_surfacePickerSelectedKey[0]) {
        if (dx12_surfacePickerSelected < 0) {
            dx12_surfacePickerSelected = 0;
        }
        if (entry.drawId == dx12_surfacePickerSelected) {
            DX12_SurfacePickerCopyString(dx12_surfacePickerSelectedKey, sizeof(dx12_surfacePickerSelectedKey), entry.stableKey);
            dx12_surfacePickerSelectedOrdinal = entry.duplicateOrdinal;
        }
    }
    return entry.drawId;
}

qboolean DX12_SurfacePickerShouldHighlight(int drawId)
{
    if (!dx12_surfacePickerActive || drawId < 0 || !dx12_surfacePickerSelectedKey[0]) {
        return qfalse;
    }
    if (drawId >= (int)dx12_surfacePickerEntries.size()) {
        return qfalse;
    }

    const dx12_surface_picker_entry_t &entry = dx12_surfacePickerEntries[(size_t)drawId];
    return entry.duplicateOrdinal == dx12_surfacePickerSelectedOrdinal &&
        strcmp(entry.stableKey, dx12_surfacePickerSelectedKey) == 0 ? qtrue : qfalse;
}
