#include "tr_dx12_private.h"

#include <math.h>
#include <vector>

static std::vector<unsigned short> dx12_lightGridOffsets;
static std::vector<byte> dx12_lightGridData;
static byte dx12_lightGridPalette[768] = {};
static vec3_t dx12_lightGridMins = {};
static vec3_t dx12_lightGridSize = {};
static vec3_t dx12_lightGridOOSize = {};
static int dx12_lightGridBounds[3] = {};
static qboolean dx12_lightGridLoaded = qfalse;
static int dx12_lightGridLightingShift = -1;

static float DX12_LightGridClampFloat(float value, float low, float high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static qboolean DX12_LightGridValidateLump(const lump_t *lump, long fileLength, int elementSize, const char *name)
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

static int DX12_LightGridLightingShift()
{
    if (dx12_lightGridLightingShift >= 0) {
        return dx12_lightGridLightingShift;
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
    dx12_lightGridLightingShift = shift;
    return dx12_lightGridLightingShift;
}

static void DX12_LightGridColorShift(const byte in[3], byte out[3])
{
    const int shift = DX12_LightGridLightingShift();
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

    out[0] = (byte)DX12_LightGridClampFloat((float)r, 0.0f, 255.0f);
    out[1] = (byte)DX12_LightGridClampFloat((float)g, 0.0f, 255.0f);
    out[2] = (byte)DX12_LightGridClampFloat((float)b, 0.0f, 255.0f);
}

void DX12_ResetLightGrid()
{
    dx12_lightGridOffsets.clear();
    dx12_lightGridData.clear();
    memset(dx12_lightGridPalette, 0, sizeof(dx12_lightGridPalette));
    VectorClear(dx12_lightGridMins);
    VectorClear(dx12_lightGridSize);
    VectorClear(dx12_lightGridOOSize);
    dx12_lightGridBounds[0] = dx12_lightGridBounds[1] = dx12_lightGridBounds[2] = 0;
    dx12_lightGridLoaded = qfalse;
    dx12_lightGridLightingShift = -1;
}

static void DX12_LightGridSizeForVersion(int bspVersion, vec3_t gridSize)
{
    if (bspVersion == 21) {
        VectorSet(gridSize, 80.0f, 80.0f, 80.0f);
    } else if (bspVersion == 20) {
        VectorSet(gridSize, 48.0f, 48.0f, 64.0f);
    } else {
        VectorSet(gridSize, 32.0f, 32.0f, 32.0f);
    }
}

void DX12_LoadWorldLightGrid(const void *fileBuffer, long fileLength, dheader_t *header, const dmodel_t *models, int numModels, int bspVersion)
{
    DX12_ResetLightGrid();
    if (!fileBuffer || fileLength <= 0 || !header || !models || numModels <= 0) {
        return;
    }

    const lump_t *paletteLump = Q_GetLumpByVersion(header, LUMP_LIGHTGRIDPALETTE);
    const lump_t *offsetLump = Q_GetLumpByVersion(header, LUMP_LIGHTGRIDOFFSETS);
    const lump_t *dataLump = Q_GetLumpByVersion(header, LUMP_LIGHTGRIDDATA);
    if (!paletteLump || !offsetLump || !dataLump ||
        paletteLump->filelen <= 0 || offsetLump->filelen <= 0 || dataLump->filelen <= 0) {
        return;
    }
    if (!DX12_LightGridValidateLump(paletteLump, fileLength, sizeof(byte), "lightgrid palette") ||
        !DX12_LightGridValidateLump(offsetLump, fileLength, sizeof(short), "lightgrid offsets") ||
        !DX12_LightGridValidateLump(dataLump, fileLength, sizeof(byte), "lightgrid data")) {
        return;
    }
    if (paletteLump->filelen != (int)sizeof(dx12_lightGridPalette)) {
        ri.Printf(PRINT_WARNING, "DX12: lightgrid palette size mismatch\n");
        return;
    }

    DX12_LightGridSizeForVersion(bspVersion, dx12_lightGridSize);
    for (int i = 0; i < 3; i++) {
        dx12_lightGridOOSize[i] = dx12_lightGridSize[i] > 0.0f ? 1.0f / dx12_lightGridSize[i] : 0.0f;
    }

    vec3_t worldMins;
    vec3_t worldMaxs;
    vec3_t maxs;
    for (int i = 0; i < 3; i++) {
        worldMins[i] = LittleFloat(models[0].mins[i]);
        worldMaxs[i] = LittleFloat(models[0].maxs[i]);
        dx12_lightGridMins[i] = dx12_lightGridSize[i] * ceilf(worldMins[i] / dx12_lightGridSize[i]);
        maxs[i] = dx12_lightGridSize[i] * floorf(worldMaxs[i] / dx12_lightGridSize[i]);
        dx12_lightGridBounds[i] = (int)((maxs[i] - dx12_lightGridMins[i]) / dx12_lightGridSize[i] + 1.0f);
        if (dx12_lightGridBounds[i] < 2) {
            DX12_ResetLightGrid();
            return;
        }
    }

    const int xyColumns = dx12_lightGridBounds[0] * dx12_lightGridBounds[1];
    const int offsetCount = xyColumns + dx12_lightGridBounds[0];
    if (offsetCount <= 0 || offsetLump->filelen != offsetCount * (int)sizeof(short)) {
        ri.Printf(PRINT_WARNING, "DX12: lightgrid offset size mismatch\n");
        DX12_ResetLightGrid();
        return;
    }

    memcpy(dx12_lightGridPalette, (const byte *)fileBuffer + paletteLump->fileofs, sizeof(dx12_lightGridPalette));
    const short *srcOffsets = (const short *)((const byte *)fileBuffer + offsetLump->fileofs);
    dx12_lightGridOffsets.resize((size_t)offsetCount);
    for (int i = 0; i < offsetCount; i++) {
        dx12_lightGridOffsets[(size_t)i] = LittleUnsignedShort(srcOffsets[i]);
    }

    const byte *srcData = (const byte *)fileBuffer + dataLump->fileofs;
    dx12_lightGridData.assign(srcData, srcData + dataLump->filelen);
    dx12_lightGridLoaded = (!dx12_lightGridOffsets.empty() && !dx12_lightGridData.empty()) ? qtrue : qfalse;
    if (dx12_lightGridLoaded) {
        ri.Printf(PRINT_ALL, "DX12: loaded BSP lightgrid (%d x %d x %d)\n",
            dx12_lightGridBounds[0], dx12_lightGridBounds[1], dx12_lightGridBounds[2]);
    }
}

static void DX12_AddLightGridSample(int colorIndex, float weight, vec3_t light, float *totalFactor)
{
    if (colorIndex <= 0 || colorIndex >= 256 || weight <= 0.0f || !light || !totalFactor) {
        return;
    }

    const int paletteIndex = colorIndex * 3;
    if (paletteIndex < 0 || paletteIndex + 2 >= (int)sizeof(dx12_lightGridPalette)) {
        return;
    }

    byte shifted[3];
    DX12_LightGridColorShift(&dx12_lightGridPalette[paletteIndex], shifted);
    light[0] += (float)shifted[0] * weight;
    light[1] += (float)shifted[1] * weight;
    light[2] += (float)shifted[2] * weight;
    *totalFactor += weight;
}

static qboolean DX12_LightGridColumnOffset(int x, int y, size_t *offset)
{
    if (!offset || !dx12_lightGridLoaded ||
        x < 0 || y < 0 || x >= dx12_lightGridBounds[0] || y >= dx12_lightGridBounds[1]) {
        return qfalse;
    }

    const int baseOffset = dx12_lightGridBounds[0] + y + dx12_lightGridBounds[1] * x;
    if (baseOffset < 0 || (size_t)baseOffset >= dx12_lightGridOffsets.size() ||
        (size_t)x >= dx12_lightGridOffsets.size()) {
        return qfalse;
    }

    const size_t dataOffset =
        (size_t)dx12_lightGridOffsets[(size_t)baseOffset] +
        ((size_t)dx12_lightGridOffsets[(size_t)x] << 8);
    if (dataOffset >= dx12_lightGridData.size()) {
        return qfalse;
    }

    *offset = dataOffset;
    return qtrue;
}

static qboolean DX12_DecodeLightGridColumn(int x, int y, int z, float weight, float weight2, vec3_t light, float *totalFactor)
{
    size_t columnOffset = 0;
    if (!DX12_LightGridColumnOffset(x, y, &columnOffset) || z < 0 || z >= dx12_lightGridBounds[2] - 1) {
        return qfalse;
    }

    int rowPos = z;
    size_t dataIndex = 0;
    int curData = 0;
    int len = 0;
    qboolean decodedPair = qfalse;

    while (columnOffset + dataIndex < dx12_lightGridData.size()) {
        while (columnOffset + dataIndex < dx12_lightGridData.size()) {
            curData = (int)(signed char)dx12_lightGridData[columnOffset + dataIndex];
            dataIndex++;
            if (curData >= 0) {
                break;
            }

            len = -curData;
            if (len > rowPos) {
                dataIndex += (size_t)rowPos;
                if (columnOffset + dataIndex >= dx12_lightGridData.size()) {
                    return qfalse;
                }

                DX12_AddLightGridSample(dx12_lightGridData[columnOffset + dataIndex], weight, light, totalFactor);
                dataIndex++;
                if (len - 1 == rowPos) {
                    dataIndex++;
                }
                if (columnOffset + dataIndex >= dx12_lightGridData.size()) {
                    return qfalse;
                }

                DX12_AddLightGridSample(dx12_lightGridData[columnOffset + dataIndex], weight2, light, totalFactor);
                decodedPair = qtrue;
                break;
            }

            rowPos -= len;
            dataIndex += (size_t)len;
        }

        if (decodedPair) {
            return qtrue;
        }
        if (columnOffset + dataIndex >= dx12_lightGridData.size()) {
            return qfalse;
        }

        len = curData + 2;
        if (len - 1 >= rowPos) {
            break;
        }

        rowPos -= len;
        dataIndex++;
    }

    if (columnOffset + dataIndex >= dx12_lightGridData.size()) {
        return qfalse;
    }

    if (len - 1 > rowPos) {
        DX12_AddLightGridSample(dx12_lightGridData[columnOffset + dataIndex], weight + weight2, light, totalFactor);
    } else {
        DX12_AddLightGridSample(dx12_lightGridData[columnOffset + dataIndex], weight, light, totalFactor);
        dataIndex += 2;
        if (columnOffset + dataIndex < dx12_lightGridData.size()) {
            DX12_AddLightGridSample(dx12_lightGridData[columnOffset + dataIndex], weight2, light, totalFactor);
        }
    }

    return qtrue;
}

qboolean DX12_LightGridValue(const vec3_t point, vec3_t light)
{
    if (!light) {
        return qfalse;
    }
    if (!point || !dx12_lightGridLoaded || dx12_lightGridBounds[0] < 2 ||
        dx12_lightGridBounds[1] < 2 || dx12_lightGridBounds[2] < 2) {
        VectorSet(light, 255.0f, 255.0f, 255.0f);
        return qfalse;
    }

    vec3_t lightOrigin;
    VectorSubtract(point, dx12_lightGridMins, lightOrigin);

    int gridPos[3];
    float frac[3];
    float omFrac[3];
    for (int i = 0; i < 3; i++) {
        const float v = lightOrigin[i] * dx12_lightGridOOSize[i];
        gridPos[i] = (int)floorf(v);
        frac[i] = v - (float)gridPos[i];
        omFrac[i] = 1.0f - frac[i];

        if (gridPos[i] < 0) {
            gridPos[i] = 0;
        } else if (gridPos[i] > dx12_lightGridBounds[i] - 2) {
            gridPos[i] = dx12_lightGridBounds[i] - 2;
        }
    }

    VectorClear(light);
    float totalFactor = 0.0f;
    DX12_DecodeLightGridColumn(gridPos[0],     gridPos[1],     gridPos[2], omFrac[0] * omFrac[1] * omFrac[2], omFrac[0] * omFrac[1] * frac[2], light, &totalFactor);
    DX12_DecodeLightGridColumn(gridPos[0],     gridPos[1] + 1, gridPos[2], omFrac[0] * frac[1]   * omFrac[2], omFrac[0] * frac[1]   * frac[2], light, &totalFactor);
    DX12_DecodeLightGridColumn(gridPos[0] + 1, gridPos[1],     gridPos[2], frac[0]   * omFrac[1] * omFrac[2], frac[0]   * omFrac[1] * frac[2], light, &totalFactor);
    DX12_DecodeLightGridColumn(gridPos[0] + 1, gridPos[1] + 1, gridPos[2], frac[0]   * frac[1]   * omFrac[2], frac[0]   * frac[1]   * frac[2], light, &totalFactor);

    if (totalFactor > 0.0f && totalFactor < 0.99f) {
        VectorScale(light, 1.0f / totalFactor, light);
    }

    if (totalFactor > 0.0f) {
        const float maxValue = Q_max(light[0], Q_max(light[1], light[2]));
        if (maxValue > 255.0f) {
            VectorScale(light, 255.0f / maxValue, light);
        }
        for (int i = 0; i < 3; i++) {
            light[i] = DX12_LightGridClampFloat(light[i], 0.0f, 255.0f);
        }
        return qtrue;
    }

    VectorSet(light, 255.0f, 255.0f, 255.0f);
    return qfalse;
}

int DX12_LightForPoint(vec3_t point, vec3_t ambientLight, vec3_t directedLight, vec3_t lightDir)
{
    if (!ambientLight || !directedLight || !lightDir) {
        return qfalse;
    }

    vec3_t gridLight;
    const qboolean sampled = DX12_LightGridValue(point, gridLight);
    for (int i = 0; i < 3; i++) {
        ambientLight[i] = DX12_LightGridClampFloat(gridLight[i] * 0.82f + 18.0f, 0.0f, 255.0f);
        directedLight[i] = DX12_LightGridClampFloat(gridLight[i] * 0.22f, 0.0f, 96.0f);
    }
    VectorSet(lightDir, 0.35f, -0.45f, 0.82f);
    VectorNormalize(lightDir);
    return sampled;
}
