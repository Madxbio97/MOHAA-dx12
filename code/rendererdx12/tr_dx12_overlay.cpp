#include "tr_dx12_private.h"

dx12_frame_stats_t dx12_stats;

static const char *DX12_GlyphRows(char c)
{
    switch (c) {
    case '0': return "111101101101111";
    case '1': return "010110010010111";
    case '2': return "111001111100111";
    case '3': return "111001111001111";
    case '4': return "101101111001001";
    case '5': return "111100111001111";
    case '6': return "111100111101111";
    case '7': return "111001010010010";
    case '8': return "111101111101111";
    case '9': return "111101111001111";
    case 'A': return "111101111101101";
    case 'B': return "110101110101110";
    case 'C': return "111100100100111";
    case 'D': return "110101101101110";
    case 'E': return "111100110100111";
    case 'F': return "111100110100100";
    case 'G': return "111100101101111";
    case 'H': return "101101111101101";
    case 'I': return "111010010010111";
    case 'J': return "001001001101111";
    case 'K': return "101101110101101";
    case 'L': return "100100100100111";
    case 'M': return "101111111101101";
    case 'N': return "101111111111101";
    case 'O': return "111101101101111";
    case 'P': return "111101111100100";
    case 'Q': return "111101101111001";
    case 'R': return "111101111110101";
    case 'S': return "111100111001111";
    case 'T': return "111010010010010";
    case 'U': return "101101101101111";
    case 'V': return "101101101101010";
    case 'W': return "101101111111101";
    case 'X': return "101101010101101";
    case 'Y': return "101101010010010";
    case 'Z': return "111001010100111";
    case ':': return "000010000010000";
    case '.': return "000000000000010";
    case '-': return "000000111000000";
    case '/': return "001001010100100";
    case '%': return "101001010100101";
    case '+': return "000010111010000";
    default: return NULL;
    }
}

void DX12_BeginFrameStats()
{
    dx12_stats.frameStartTicks = SDL_GetTicks();
    if (!dx12_stats.fpsLastTicks) {
        dx12_stats.fpsLastTicks = dx12_stats.frameStartTicks;
    }

    dx12_stats.frameNumber++;
    dx12_stats.drawCalls2D = 0;
    dx12_stats.drawCallsWorld = 0;
    dx12_stats.verts2D = 0;
    dx12_stats.vertsWorld = 0;
    dx12_stats.sceneEntities = 0;
    dx12_stats.scenePolys = 0;
    dx12_stats.sceneSprites = 0;
    dx12_stats.worldGpuBatchesTested = 0;
    dx12_stats.worldGpuBatchesDrawn = 0;
    dx12_stats.worldGpuBatchesCulled = 0;
    dx12_stats.worldSurfaceRangesTested = 0;
    dx12_stats.worldSurfaceRangesDrawn = 0;
    dx12_stats.worldSurfaceRangesCulled = 0;
    dx12_stats.worldPvsCluster = -1;
    dx12_stats.worldPvsSurfaces = 0;
    dx12_stats.worldPvsStaticModels = 0;
    dx12_stats.worldVisitedSurfaces = 0;
    dx12_stats.worldInputTris = 0;
    dx12_stats.worldDrawnTris = 0;
    dx12_stats.worldClippedTris = 0;
    dx12_stats.dynamicGpuSkinSurfaces = 0;
    dx12_stats.dynamicCpuSkinSurfaces = 0;
    dx12_stats.dynamicBoneCacheHits = 0;
    dx12_stats.dynamicBoneCacheMisses = 0;
    dx12_stats.dynamicLights = 0;
    dx12_stats.shadowMaps = 0;
    dx12_stats.shadowPasses = 0;
    dx12_stats.lightQueries = 0;
    dx12_stats.lightQueryCacheHits = 0;
    dx12_stats.lightTraceTests = 0;
}

void DX12_EndFrameStats()
{
    const Uint32 now = SDL_GetTicks();
    const Uint32 frameTicks = now - dx12_stats.frameStartTicks;
    dx12_stats.frameMs = (float)frameTicks;

    dx12_stats.fpsFrames++;
    const Uint32 fpsTicks = now - dx12_stats.fpsLastTicks;
    if (fpsTicks >= 500) {
        dx12_stats.fps = (float)dx12_stats.fpsFrames * 1000.0f / (float)fpsTicks;
        dx12_stats.fpsFrames = 0;
        dx12_stats.fpsLastTicks = now;
    }
}

void DX12_RecordDrawCall(qboolean world, int numVerts)
{
    if (world) {
        dx12_stats.drawCallsWorld++;
        dx12_stats.vertsWorld += numVerts;
    } else {
        dx12_stats.drawCalls2D++;
        dx12_stats.verts2D += numVerts;
    }
}

void DX12_RecordWorldLoaded(int surfaces, int verts, int indexes)
{
    dx12_stats.worldLoadedSurfaces = surfaces;
    dx12_stats.worldLoadedVerts = verts;
    dx12_stats.worldLoadedIndexes = indexes;
}

void DX12_RecordWorldMaterialCounts(int opaqueSurfaces, int alphaTestSurfaces, int translucentSurfaces)
{
    dx12_stats.worldLoadedOpaqueSurfaces = opaqueSurfaces;
    dx12_stats.worldLoadedAlphaTestSurfaces = alphaTestSurfaces;
    dx12_stats.worldLoadedTranslucentSurfaces = translucentSurfaces;
}

void DX12_RecordWorldGpuBatches(int batches)
{
    dx12_stats.worldLoadedGpuBatches = batches;
}

void DX12_RecordSceneCounts(int entities, int polys, int sprites)
{
    dx12_stats.sceneEntities = entities;
    dx12_stats.scenePolys = polys;
    dx12_stats.sceneSprites = sprites;
}

static void DX12_DrawDebugChar(float x, float y, char c, float scale, const float *color)
{
    const char *rows = DX12_GlyphRows(c);
    if (!rows) {
        return;
    }

    for (int row = 0; row < 5; row++) {
        for (int col = 0; col < 3; col++) {
            if (rows[row * 3 + col] == '1') {
                DX12_DrawBox(x + (float)col * scale, y + (float)row * scale, scale, scale, color);
            }
        }
    }
}

static void DX12_DrawDebugText(float x, float y, const char *text, float scale, const float *color)
{
    float cursor = x;
    for (const char *p = text; p && *p; p++) {
        if (*p == ' ') {
            cursor += scale * 4.0f;
            continue;
        }
        DX12_DrawDebugChar(cursor, y, *p, scale, color);
        cursor += scale * 4.0f;
    }
}

void DX12_DrawDiagnosticsOverlay()
{
    const bool keyDown = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0;
    if (keyDown && !dx12_stats.overlayKeyDown) {
        dx12_stats.overlayVisible = !dx12_stats.overlayVisible;
    }
    dx12_stats.overlayKeyDown = keyDown;

    if (!dx12_stats.overlayVisible || !dx12.initialized) {
        return;
    }

    DX12_SetScissor(0, 0, 0, 0);
    DX12_Set2DWindow(0, 0, glConfig.vidWidth, glConfig.vidHeight, 0.0f, (float)glConfig.vidWidth, (float)glConfig.vidHeight, 0.0f);

    const float scale = glConfig.vidHeight >= 1000 ? 3.0f : 2.0f;
    const float line = scale * 7.0f;
    const float bg[4] = { 0.0f, 0.0f, 0.0f, 0.72f };
    const float title[4] = { 0.35f, 0.9f, 1.0f, 1.0f };
    const float text[4] = { 0.9f, 0.95f, 0.85f, 1.0f };
    char buffer[160];
    float y = 24.0f;

    DX12_DrawBox(14.0f, 14.0f, 700.0f, line * 21.0f + 24.0f, bg);

    DX12_DrawDebugText(28.0f, y, "DX12 DIAG DEL", scale, title);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "FPS %.1f  MS %.1f", dx12_stats.fps, dx12_stats.frameMs);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "PRESENT %.2f WAIT %.2f", dx12_stats.presentMs, dx12_stats.gpuWaitMs);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "RES %d X %d", glConfig.vidWidth, glConfig.vidHeight);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "FRAME %I64u", dx12_stats.frameNumber);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "WORLD CALLS %d VERTS %d", dx12_stats.drawCallsWorld, dx12_stats.vertsWorld);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "WORLD TRIS %d/%d", dx12_stats.worldDrawnTris, dx12_stats.worldInputTris);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "CLIPPED %d SURF %d", dx12_stats.worldClippedTris, dx12_stats.worldVisitedSurfaces);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "BATCH %d/%d CULL %d", dx12_stats.worldGpuBatchesDrawn, dx12_stats.worldGpuBatchesTested, dx12_stats.worldGpuBatchesCulled);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "RANGE %d/%d CULL %d", dx12_stats.worldSurfaceRangesDrawn, dx12_stats.worldSurfaceRangesTested, dx12_stats.worldSurfaceRangesCulled);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "PVS C %d SURF %d SM %d", dx12_stats.worldPvsCluster, dx12_stats.worldPvsSurfaces, dx12_stats.worldPvsStaticModels);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "LOADED SURF %d", dx12_stats.worldLoadedSurfaces);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "LOADED VERT %d IDX %d", dx12_stats.worldLoadedVerts, dx12_stats.worldLoadedIndexes);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "PASS O %d A %d T %d", dx12_stats.worldLoadedOpaqueSurfaces, dx12_stats.worldLoadedAlphaTestSurfaces, dx12_stats.worldLoadedTranslucentSurfaces);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "SCENE ENT %d POLY %d SPR %d", dx12_stats.sceneEntities, dx12_stats.scenePolys, dx12_stats.sceneSprites);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "LIGHTS %d SHADOW %d/%d", dx12_stats.dynamicLights, dx12_stats.shadowPasses, dx12_stats.shadowMaps);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "LQUERY %d HIT %d TRACE %d", dx12_stats.lightQueries, dx12_stats.lightQueryCacheHits, dx12_stats.lightTraceTests);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "SKIN GPU %d CPU %d BONE %d/%d", dx12_stats.dynamicGpuSkinSurfaces, dx12_stats.dynamicCpuSkinSurfaces, dx12_stats.dynamicBoneCacheHits, dx12_stats.dynamicBoneCacheMisses);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "UI CALLS %d VERTS %d", dx12_stats.drawCalls2D, dx12_stats.verts2D);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
    y += line;
    Com_sprintf(buffer, sizeof(buffer), "MAT %u ALIAS %u B %d", dx12_numMaterials, dx12_numShaderAliases, dx12_stats.worldLoadedGpuBatches);
    DX12_DrawDebugText(28.0f, y, buffer, scale, text);
}
