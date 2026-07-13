#include "tr_dx12_utils.h"

#include <stdlib.h>
#include <string.h>

extern "C" {
refimport_t ri;
glconfig_t glConfig;
}

static float dx12_color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
static int dx12_frameNumber = 0;
static int dx12_renderTime = 0;
static qboolean dx12_noiseInitialized = qfalse;

static const int DX12_MAX_LOADED_FONTS = 128;
static const int DX12_MAX_LOADED_FONT_PAGES = 256;

static fontheader_t dx12_fonts[DX12_MAX_LOADED_FONTS];
static fontheader_sgl_t dx12_fontSgl[DX12_MAX_LOADED_FONT_PAGES];
static int dx12_numFonts = 0;
static int dx12_numFontSgl = 0;
static cvar_t *dx12_fontScale = NULL;

static void DX12_ResetFonts()
{
    for (int i = 0; i < dx12_numFonts; i++) {
        if (dx12_fonts[i].charTable) {
            ri.Free(dx12_fonts[i].charTable);
            dx12_fonts[i].charTable = NULL;
        }
    }

    memset(dx12_fonts, 0, sizeof(dx12_fonts));
    memset(dx12_fontSgl, 0, sizeof(dx12_fontSgl));
    dx12_numFonts = 0;
    dx12_numFontSgl = 0;
}

static void DX12_SetIdentityOrientation(orientation_t *tag)
{
    if (!tag) {
        return;
    }

    memset(tag, 0, sizeof(*tag));
    tag->axis[0][0] = 1.0f;
    tag->axis[1][1] = 1.0f;
    tag->axis[2][2] = 1.0f;
}

static void RE_Shutdown(qboolean destroyWindow)
{
    DX12_ResetFonts();
    DX12_ResetSkins();
    DX12_ResetWorld();
    DX12_ResetModels();
    DX12_Shutdown(destroyWindow);
}

static void RE_BeginRegistration(glconfig_t *config)
{
    if (!dx12_noiseInitialized) {
        R_NoiseInit();
        dx12_noiseInitialized = qtrue;
    }
    if (config) {
        *config = glConfig;
    }
}

static qhandle_t RE_RegisterModel(const char *name)
{
    return DX12_RegisterModel(name);
}

static qhandle_t RE_RegisterSkin(const char *name)
{
    return DX12_RegisterSkin(name);
}

static qhandle_t RE_RegisterShader(const char *name)
{
    return DX12_RegisterShader(name);
}

static qhandle_t RE_RegisterShaderNoMip(const char *name)
{
    return DX12_RegisterShaderNoMip(name);
}

static void RE_LoadWorld(const char *name)
{
    DX12_LoadWorld(name);
}

static void RE_SetWorldVisData(const byte *vis)
{
    (void)vis;
}

static void RE_EndRegistration()
{
}

static void RE_ClearScene()
{
    DX12_ClearScene();
}

static void RE_AddRefEntityToScene(const refEntity_t *ent, int parentEntityNumber)
{
    DX12_AddRefEntityToScene(ent, parentEntityNumber);
}

static qboolean RE_AddPolyToScene(qhandle_t hShader, int numVerts, const polyVert_t *verts, int num)
{
    return DX12_AddPolyToScene(hShader, numVerts, verts, num);
}

static int RE_LightForPoint(vec3_t point, vec3_t ambientLight, vec3_t directedLight, vec3_t lightDir)
{
    return DX12_LightForPoint(point, ambientLight, directedLight, lightDir);
}

static void RE_AddLightToScene(const vec3_t org, float intensity, float r, float g, float b, int type)
{
    DX12_AddDynamicLight(org, intensity, r, g, b, type, qfalse);
}

static void RE_AddAdditiveLightToScene(const vec3_t org, float intensity, float r, float g, float b)
{
    DX12_AddDynamicLight(org, intensity, r, g, b, 0, qtrue);
}

static void RE_RenderScene(const refdef_t *fd)
{
    DX12_RenderScene(fd);
}

static void RE_SetColor(const float *rgba)
{
    if (rgba) {
        dx12_color[0] = rgba[0];
        dx12_color[1] = rgba[1];
        dx12_color[2] = rgba[2];
        dx12_color[3] = rgba[3];
    } else {
        dx12_color[0] = dx12_color[1] = dx12_color[2] = dx12_color[3] = 1.0f;
    }
}

static void RE_DrawStretchRaw(int x, int y, int w, int h, int cols, int rows, int components, const byte *data)
{
    DX12_DrawStretchRaw(x, y, w, h, cols, rows, components, data, dx12_color);
}

static void RE_UploadCinematic(int w, int h, int cols, int rows, const byte *data, int client, qboolean dirty)
{
    (void)w;
    (void)h;
    (void)cols;
    (void)rows;
    (void)data;
    (void)client;
    (void)dirty;
}

static void RE_BeginFrame(stereoFrame_t stereoFrame)
{
    (void)stereoFrame;
    DX12_BeginFrame();
}

static void RE_EndFrame(int *frontEndMsec, int *backEndMsec)
{
    DX12_EndFrame();
    if (frontEndMsec) {
        *frontEndMsec = 0;
    }
    if (backEndMsec) {
        *backEndMsec = 0;
    }
}

static int RE_MarkFragments(int numPoints, const vec3_t *points, const vec3_t projection, int maxPoints, vec3_t pointBuffer, int maxFragments, markFragment_t *fragmentBuffer, float fRadiusSquared)
{
    return DX12_MarkFragments(numPoints, points, projection, maxPoints, pointBuffer, maxFragments, fragmentBuffer, fRadiusSquared);
}

static int RE_LerpTag(orientation_t *tag, qhandle_t model, int startFrame, int endFrame, float frac, const char *tagName)
{
    (void)model;
    (void)startFrame;
    (void)endFrame;
    (void)frac;
    (void)tagName;
    DX12_SetIdentityOrientation(tag);
    return qfalse;
}

static void RE_ModelBounds(qhandle_t model, vec3_t mins, vec3_t maxs)
{
    DX12_ModelBoundsForHandle(model, mins, maxs);
}

static void RE_RegisterFont(const char *fontName, int pointSize, fontInfo_t *font)
{
    (void)fontName;
    (void)pointSize;
    if (font) {
        memset(font, 0, sizeof(*font));
    }
}

static void RE_RemapShader(const char *oldShader, const char *newShader, const char *offsetTime)
{
    (void)offsetTime;
    DX12_RemapShader(oldShader, newShader);
}

static qboolean RE_GetEntityToken(char *buffer, int size)
{
    if (buffer && size > 0) {
        buffer[0] = '\0';
    }
    return qfalse;
}

static qboolean RE_inPVS(const vec3_t p1, const vec3_t p2)
{
    if (!p1 || !p2 || !ri.CM_PointLeafnum || !ri.CM_LeafCluster || !ri.CM_ClusterPVS) {
        return qtrue;
    }

    const int leaf1 = ri.CM_PointLeafnum(p1);
    const int leaf2 = ri.CM_PointLeafnum(p2);
    const int cluster1 = ri.CM_LeafCluster(leaf1);
    const int cluster2 = ri.CM_LeafCluster(leaf2);
    if (cluster1 < 0 || cluster2 < 0) {
        return qtrue;
    }

    const byte *vis = ri.CM_ClusterPVS(cluster1);
    if (!vis) {
        return qtrue;
    }

    return (vis[cluster2 >> 3] & (1 << (cluster2 & 7))) ? qtrue : qfalse;
}

static void RE_TakeVideoFrame(int h, int w, byte *captureBuffer, byte *encodeBuffer, qboolean motionJpeg)
{
    (void)h;
    (void)w;
    (void)captureBuffer;
    (void)encodeBuffer;
    (void)motionJpeg;
}

static qhandle_t RE_SpawnEffectModel(const char *name, vec3_t pos, vec3_t axis[3])
{
    refEntity_t ent;
    memset(&ent, 0, sizeof(ent));
    memset(ent.shaderRGBA, 255, sizeof(ent.shaderRGBA));
    ent.reType = RT_MODEL;
    ent.scale = 1.0f;
    if (pos) {
        VectorCopy(pos, ent.origin);
    }
    if (axis) {
        AxisCopy(axis, ent.axis);
    } else {
        AxisClear(ent.axis);
    }

    ent.hModel = DX12_RegisterModel(name);
    ent.tiki = DX12_ModelTikiForHandle(ent.hModel);
    if (ent.tiki && ri.CG_ProcessInitCommands) {
        ri.CG_ProcessInitCommands(ent.tiki, &ent);
    }
    return ent.hModel;
}

static qhandle_t RE_RegisterServerModel(const char *name)
{
    return DX12_RegisterModel(name);
}

static void RE_UnregisterServerModel(qhandle_t model)
{
    (void)model;
}

static void RE_FreeModels()
{
    DX12_ResetSkins();
    DX12_ResetModels();
}

static void RE_PrintBSPFileSizes()
{
}

static int RE_MapVersion()
{
    return DX12_WorldMapVersion();
}

static void RE_AddRefSpriteToScene(const refEntity_t *ent)
{
    DX12_AddRefSpriteToScene(ent);
}

static void RE_AddTerrainMarkToScene(int terrainIndex, qhandle_t hShader, int numVerts, const polyVert_t *verts, int renderfx)
{
    DX12_AddTerrainMarkToScene(terrainIndex, hShader, numVerts, verts, renderfx);
}

static refEntity_t *RE_GetRenderEntity(int entityNumber)
{
    return DX12_GetRenderEntity(entityNumber);
}

static void RE_SavePerformanceCounters()
{
}

static void RE_Set2DWindow(int x, int y, int w, int h, float left, float right, float bottom, float top, float n, float f)
{
    (void)n;
    (void)f;
    DX12_Set2DWindow(x, y, w, h, left, right, bottom, top);
}

static void RE_DrawStretchPic(float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader)
{
    DX12_DrawStretchPic(x, y, w, h, s1, t1, s2, t2, hShader, dx12_color);
}

static void RE_DrawStretchPic2(float x, float y, float w, float h, float s1, float t1, float s2, float t2, float sx, float sy, qhandle_t hShader)
{
    (void)sx;
    (void)sy;
    RE_DrawStretchPic(x, y, w, h, s1, t1, s2, t2, hShader);
}

static void RE_DrawTilePic(float x, float y, float w, float h, qhandle_t hShader)
{
    DX12_DrawTilePic(x, y, w, h, hShader, 0, 0, dx12_color);
}

static void RE_DrawTilePicOffset(float x, float y, float w, float h, qhandle_t hShader, int offsetX, int offsetY)
{
    DX12_DrawTilePic(x, y, w, h, hShader, offsetX, offsetY, dx12_color);
}

static void RE_DrawTrianglePic(const vec2_t vPoints[3], const vec2_t vTexCoords[3], qhandle_t hShader)
{
    DX12_DrawTrianglePic(vPoints, vTexCoords, hShader, dx12_color);
}

static void RE_DrawBackground(int cols, int rows, int bgr, uint8_t *data)
{
    byte *rgba;

    if (cols <= 0 || rows <= 0 || !data) {
        return;
    }

    rgba = (byte *)ri.Malloc(cols * rows * 4);
    if (!rgba) {
        return;
    }

    for (int y = 0; y < rows; y++) {
        const byte *src = data + ((rows - 1 - y) * cols * 3);
        byte *dst = rgba + (y * cols * 4);

        for (int x = 0; x < cols; x++) {
            if (bgr) {
                dst[x * 4 + 0] = src[x * 3 + 2];
                dst[x * 4 + 1] = src[x * 3 + 1];
                dst[x * 4 + 2] = src[x * 3 + 0];
            } else {
                dst[x * 4 + 0] = src[x * 3 + 0];
                dst[x * 4 + 1] = src[x * 3 + 1];
                dst[x * 4 + 2] = src[x * 3 + 2];
            }
            dst[x * 4 + 3] = 255;
        }
    }

    DX12_DrawStretchRaw(0, 0, glConfig.vidWidth, glConfig.vidHeight, cols, rows, 4, rgba, dx12_color);
    ri.Free(rgba);
}

static void RE_DebugLine(const vec3_t start, const vec3_t end, float r, float g, float b, float alpha)
{
    (void)start;
    (void)end;
    (void)r;
    (void)g;
    (void)b;
    (void)alpha;
}

static void RE_DrawBox(float x, float y, float w, float h)
{
    DX12_DrawBox(x, y, w, h, dx12_color);
}

static void RE_AddBox(float x, float y, float w, float h)
{
    RE_DrawBox(x, y, w, h);
}

static void RE_Scissor(int x, int y, int width, int height)
{
    DX12_SetScissor(x, y, width, height);
}

static void RE_DrawLineLoop(const vec2_t *points, int count, int stippleFactor, int stippleMask)
{
    (void)points;
    (void)count;
    (void)stippleFactor;
    (void)stippleMask;
}

static int RE_MarkFragmentsForInlineModel(clipHandle_t bmodel, const vec3_t vAngles, const vec3_t vOrigin, int numPoints, const vec3_t *points, const vec3_t projection, int maxPoints, vec3_t pointBuffer, int maxFragments, markFragment_t *fragmentBuffer, float fRadiusSquared)
{
    return DX12_MarkFragmentsForInlineModel(bmodel, vAngles, vOrigin, numPoints, points, projection, maxPoints, pointBuffer, maxFragments, fragmentBuffer, fRadiusSquared);
}

static void RE_GetInlineModelBounds(int index, vec3_t mins, vec3_t maxs)
{
    if (!DX12_WorldBrushModelBounds(index, mins, maxs)) {
        VectorClear(mins);
        VectorClear(maxs);
    }
}

static void RE_GetLightingForDecal(vec3_t light, const vec3_t facing, const vec3_t origin)
{
    DX12_GetLightingForDecal(light, facing, origin);
}

static void RE_GetLightingForSmoke(vec3_t light, const vec3_t origin)
{
    DX12_GetLightingForSmoke(light, origin);
}

static int RE_GatherLightSources(const vec3_t pos, vec3_t *lightPos, vec3_t *lightIntensity, int maxLights)
{
    return DX12_GatherLightSources(pos, lightPos, lightIntensity, maxLights);
}

static float RE_ModelRadius(qhandle_t handle)
{
    return DX12_ModelRadiusForHandle(handle);
}

static dtiki_t *RE_Model_GetHandle(qhandle_t handle)
{
    return DX12_ModelTikiForHandle(handle);
}

static float DX12_FontScale()
{
    if (!dx12_fontScale) {
        dx12_fontScale = ri.Cvar_Get("r_dx12FontScale", "1", CVAR_ARCHIVE);
    }

    float scale = dx12_fontScale ? dx12_fontScale->value : 1.0f;
    if (scale <= 0.0f) {
        scale = 1.0f;
    }
    if (scale > 8.0f) {
        scale = 8.0f;
    }

    return scale;
}

static long DX12_ReadFontFile(const char *name, char **file)
{
    char path[256];
    long length;

    *file = NULL;

    Com_sprintf(path, sizeof(path), "fonts/%s.RitualFont", name);
    length = ri.FS_ReadFile(path, (void **)file);
    if (length != -1) {
        return length;
    }

    Com_sprintf(path, sizeof(path), "fonts/%s.ritualfont", name);
    return ri.FS_ReadFile(path, (void **)file);
}

static void DX12_LoadFontShader(fontheader_sgl_t *font)
{
    char filename[128];

    if (!font) {
        return;
    }

    Com_sprintf(filename, sizeof(filename), "gfx/fonts/%s", font->name);
    font->trhandle = DX12_RegisterShaderNoMip(filename);
    DX12_SetShaderUsesGlobalColor(font->trhandle, qtrue);
    font->shader = (void *)(intptr_t)font->trhandle;

    if (!font->trhandle) {
        ri.Printf(PRINT_WARNING, "DX12: could not load font shader %s\n", filename);
    }
}

static int DX12_CodeSearch(const fontheader_t *font, unsigned short uch)
{
    int left;
    int right;

    if (!font || !font->charTable || font->charTableLength <= 0) {
        return -1;
    }

    left = 0;
    right = font->charTableLength - 1;

    while (left <= right) {
        int mid = (left + right) / 2;

        if (font->charTable[mid].cp == uch) {
            return mid;
        }
        if (font->charTable[mid].cp > uch) {
            right = mid - 1;
        } else {
            left = mid + 1;
        }
    }

    return -1;
}

static qboolean DX12_DBCSIsLeadByte(const fontheader_t *font, unsigned short uch)
{
    if (!font) {
        return qfalse;
    }

    switch (font->codePage) {
    case 932:
        return ((uch >= 0x81) && (uch <= 0x9F)) || ((uch >= 0xE0) && (uch <= 0xFC));
    case 936:
    case 949:
    case 950:
        return (uch >= 0x81) && (uch <= 0xFE);
    case 1361:
        return ((uch >= 0x84) && (uch <= 0xD3)) ||
               ((uch >= 0xD8) && (uch <= 0xDE)) ||
               ((uch >= 0xE0) && (uch <= 0xF9));
    default:
        return qfalse;
    }
}

static fontheader_sgl_t *DX12_LoadFontSgl(const char *name)
{
    char *theFile;
    char *ref;
    const char *token = "";
    fontheader_sgl_t *header;
    qboolean error = qfalse;

    for (int i = 0; i < dx12_numFontSgl; i++) {
        if (!Q_stricmp(name, dx12_fontSgl[i].name)) {
            return &dx12_fontSgl[i];
        }
    }

    if (dx12_numFontSgl >= DX12_MAX_LOADED_FONT_PAGES) {
        ri.Printf(PRINT_WARNING, "DX12: too many font pages loaded, could not load %s\n", name);
        return NULL;
    }

    if (DX12_ReadFontFile(name, &theFile) == -1) {
        ri.Printf(PRINT_WARNING, "DX12: could not load font %s\n", name);
        return NULL;
    }

    header = &dx12_fontSgl[dx12_numFontSgl];
    memset(header, 0, sizeof(*header));
    DX12_CopyString(header->name, sizeof(header->name), name);
    for (int i = 0; i < 256; i++) {
        header->indirection[i] = -1;
    }

    ref = theFile;
    while (ref && !error) {
        token = COM_Parse(&ref);
        if (!token[0]) {
            break;
        }

        if (!Q_stricmp(token, "RitFont")) {
            continue;
        }

        if (!Q_stricmp(token, "indirections")) {
            token = COM_Parse(&ref);
            if (Q_stricmp(token, "{")) {
                error = qtrue;
                break;
            }

            for (int i = 0; i < 256; i++) {
                token = COM_Parse(&ref);
                if (!token[0]) {
                    error = qtrue;
                    break;
                }
                header->indirection[i] = atoi(token);
            }

            if (error) {
                break;
            }

            token = COM_Parse(&ref);
            if (Q_stricmp(token, "}")) {
                error = qtrue;
                break;
            }
        } else if (!Q_stricmp(token, "locations")) {
            token = COM_Parse(&ref);
            if (Q_stricmp(token, "{")) {
                error = qtrue;
                break;
            }

            for (int i = 0; i < 256; i++) {
                token = COM_Parse(&ref);
                if (Q_stricmp(token, "{") || header->aspectRatio == 0.0f) {
                    error = qtrue;
                    break;
                }

                header->locations[i].pos[0] = (float)atof(COM_Parse(&ref)) / 256.0f;
                header->locations[i].pos[1] = (float)atof(COM_Parse(&ref)) * header->aspectRatio / 256.0f;
                header->locations[i].size[0] = (float)atof(COM_Parse(&ref)) / 256.0f;
                header->locations[i].size[1] = (float)atof(COM_Parse(&ref)) * header->aspectRatio / 256.0f;

                token = COM_Parse(&ref);
                if (Q_stricmp(token, "}")) {
                    error = qtrue;
                    break;
                }
            }

            if (error) {
                break;
            }

            token = COM_Parse(&ref);
            if (Q_stricmp(token, "}")) {
                error = qtrue;
                break;
            }
        } else if (!Q_stricmp(token, "height")) {
            header->height = (float)atof(COM_Parse(&ref));
        } else if (!Q_stricmp(token, "aspect")) {
            header->aspectRatio = (float)atof(COM_Parse(&ref));
        } else {
            ri.Printf(PRINT_WARNING, "DX12: unknown token '%s' parsing font '%s'\n", token, name);
            error = qtrue;
            break;
        }
    }

    ri.FS_FreeFile(theFile);

    if (error || header->height <= 0.0f || header->aspectRatio <= 0.0f) {
        ri.Printf(PRINT_WARNING, "DX12: error parsing font %s\n", name);
        memset(header, 0, sizeof(*header));
        return NULL;
    }

    DX12_LoadFontShader(header);
    dx12_numFontSgl++;
    return header;
}

static void DX12_DrawStringSgl(fontheader_sgl_t *font, const char *text, float x, float y, int maxLen, const float *pvVirtualScreen)
{
    float startX;
    float startY;
    float widthScale = 1.0f;
    float heightScale = 1.0f;
    const float fontScale = DX12_FontScale();
    const float charHeight = font ? font->height * fontScale : 0.0f;

    if (!font || !text) {
        return;
    }

    if (!font->trhandle) {
        DX12_LoadFontShader(font);
    }
    if (!font->trhandle) {
        return;
    }

    if (pvVirtualScreen) {
        widthScale = pvVirtualScreen[0] ? pvVirtualScreen[0] : (float)glConfig.vidWidth / 640.0f;
        heightScale = pvVirtualScreen[1] ? pvVirtualScreen[1] : (float)glConfig.vidHeight / 480.0f;
    }

    startX = x;
    startY = y;

    for (int i = 0; text[i]; i++) {
        unsigned char c = (unsigned char)text[i];
        int indirected;
        letterloc_t *loc;
        float charWidth;
        float drawX;
        float drawY;
        float drawW;
        float drawH;

        if (maxLen != -1 && i >= maxLen) {
            break;
        }

        if (c == '\t') {
            indirected = font->indirection[' '];
            x += (indirected >= 0 && indirected < 256) ? font->locations[indirected].size[0] * 256.0f * fontScale * 3.0f : 24.0f * fontScale;
            continue;
        }
        if (c == '\n') {
            startY += charHeight;
            x = startX;
            y = startY;
            continue;
        }
        if (c == '\r') {
            x = startX;
            continue;
        }

        indirected = font->indirection[c];
        if (indirected < 0 || indirected >= 256) {
            indirected = font->indirection['?'];
            if (indirected < 0 || indirected >= 256) {
                continue;
            }
            font->indirection[c] = indirected;
        }

        loc = &font->locations[indirected];
        charWidth = loc->size[0] * 256.0f * fontScale;

        drawX = x;
        drawY = y;
        drawW = charWidth;
        drawH = charHeight;

        if (pvVirtualScreen) {
            drawX *= widthScale;
            drawY *= heightScale;
            drawW *= widthScale;
            drawH *= heightScale;
        }

        DX12_DrawStretchPic(
            drawX,
            drawY,
            drawW,
            drawH,
            loc->pos[0],
            loc->pos[1],
            loc->pos[0] + loc->size[0],
            loc->pos[1] + loc->size[1],
            font->trhandle,
            dx12_color);

        x += charWidth;
    }
}

static float DX12_GetFontStringWidthSgl(const fontheader_sgl_t *font, const char *string)
{
    float lineWidth = 0.0f;
    float maxWidth = 0.0f;
    const float fontScale = DX12_FontScale();

    if (!font || !string) {
        return 0.0f;
    }

    for (int i = 0; string[i]; i++) {
        unsigned char c = (unsigned char)string[i];
        int indirected;

        if (c == '\n') {
            if (lineWidth > maxWidth) {
                maxWidth = lineWidth;
            }
            lineWidth = 0.0f;
            continue;
        }
        if (c == '\r') {
            continue;
        }

        indirected = font->indirection[c == '\t' ? ' ' : c];
        if (indirected >= 0 && indirected < 256) {
            lineWidth += font->locations[indirected].size[0] * 256.0f * fontScale * (c == '\t' ? 3.0f : 1.0f);
        }
    }

    return lineWidth > maxWidth ? lineWidth : maxWidth;
}

static void RE_DrawString(fontheader_t *font, const char *text, float x, float y, int maxLen, const float *pvVirtualScreen)
{
    int i;
    int cursgl;
    char buffer[512];
    size_t bufferLen;
    float curX;
    float curY;
    float runWidth;
    const float fontScale = DX12_FontScale();

    if (!font || !text) {
        return;
    }

    if (!font->numPages) {
        DX12_DrawStringSgl(font->sgl[0], text, x, y, maxLen, pvVirtualScreen);
        return;
    }

    if (maxLen < 0) {
        maxLen = (int)strlen(text);
    }

    i = 0;
    cursgl = -1;
    bufferLen = 0;
    curX = x;
    curY = y;
    runWidth = 0.0f;

    while (i < maxLen && text[i]) {
        unsigned short uch = (unsigned char)text[i++];
        int code;
        fontchartable_t *ct;

        if (DX12_DBCSIsLeadByte(font, uch) && i < maxLen && text[i]) {
            uch = (unsigned short)((uch << 8) | (unsigned char)text[i++]);
        }

        if (uch == '\n' || uch == '\r') {
            if (bufferLen > 0 && cursgl >= 0) {
                buffer[bufferLen] = 0;
                DX12_DrawStringSgl(font->sgl[cursgl], buffer, curX, curY, (int)bufferLen, pvVirtualScreen);
            }

            curX = x;
            runWidth = 0.0f;
            bufferLen = 0;
            cursgl = -1;
            if (uch == '\n' && font->sgl[0]) {
                curY += font->sgl[0]->height * fontScale;
            }
            continue;
        }

        code = DX12_CodeSearch(font, uch);
        if (code < 0) {
            continue;
        }

        ct = &font->charTable[code];
        if (ct->index >= font->numPages || !font->sgl[ct->index]) {
            continue;
        }

        if (cursgl != ct->index || bufferLen >= sizeof(buffer) - 2) {
            if (bufferLen > 0 && cursgl >= 0) {
                buffer[bufferLen] = 0;
                DX12_DrawStringSgl(font->sgl[cursgl], buffer, curX, curY, (int)bufferLen, pvVirtualScreen);
                curX += runWidth;
            }

            bufferLen = 0;
            runWidth = 0.0f;
            cursgl = ct->index;
        }

        buffer[bufferLen++] = (char)ct->loc;
        runWidth += font->sgl[cursgl]->locations[ct->loc].size[0] * 256.0f * fontScale;
    }

    if (bufferLen > 0 && cursgl >= 0) {
        buffer[bufferLen] = 0;
        DX12_DrawStringSgl(font->sgl[cursgl], buffer, curX, curY, (int)bufferLen, pvVirtualScreen);
    }
}

static float RE_GetFontHeight(const fontheader_t *font)
{
    if (!font || !font->sgl[0]) {
        return 0.0f;
    }

    return font->sgl[0]->height * DX12_FontScale();
}

static float RE_GetFontStringWidth(const fontheader_t *font, const char *string)
{
    float lineWidth = 0.0f;
    float maxWidth = 0.0f;
    const float fontScale = DX12_FontScale();

    if (!font || !string) {
        return 0.0f;
    }

    if (!font->numPages) {
        return DX12_GetFontStringWidthSgl(font->sgl[0], string);
    }

    for (int i = 0; string[i];) {
        unsigned short uch = (unsigned char)string[i++];
        int code;
        fontchartable_t *ct;

        if (DX12_DBCSIsLeadByte(font, uch) && string[i]) {
            uch = (unsigned short)((uch << 8) | (unsigned char)string[i++]);
        }

        if (uch == '\n') {
            if (lineWidth > maxWidth) {
                maxWidth = lineWidth;
            }
            lineWidth = 0.0f;
            continue;
        }
        if (uch == '\r') {
            continue;
        }

        code = DX12_CodeSearch(font, uch == '\t' ? ' ' : uch);
        if (code < 0) {
            continue;
        }

        ct = &font->charTable[code];
        if (ct->index >= font->numPages || !font->sgl[ct->index]) {
            continue;
        }

        lineWidth += font->sgl[ct->index]->locations[ct->loc].size[0] * 256.0f * fontScale * (uch == '\t' ? 3.0f : 1.0f);
    }

    return lineWidth > maxWidth ? lineWidth : maxWidth;
}

static fontheader_t *RE_LoadFont(const char *name)
{
    char *theFile;
    char *ref;
    const char *token;
    fontheader_t *header;
    char *pageNames[32];
    qboolean error = qfalse;

    if (!name || !name[0]) {
        return NULL;
    }

    for (int i = 0; i < dx12_numFonts; i++) {
        if (!Q_stricmp(dx12_fonts[i].name, name)) {
            return &dx12_fonts[i];
        }
    }

    if (dx12_numFonts >= DX12_MAX_LOADED_FONTS) {
        ri.Printf(PRINT_WARNING, "DX12: too many fonts loaded, could not load %s\n", name);
        return NULL;
    }

    if (DX12_ReadFontFile(name, &theFile) == -1) {
        ri.Printf(PRINT_WARNING, "DX12: could not load font %s\n", name);
        return NULL;
    }

    memset(pageNames, 0, sizeof(pageNames));
    header = &dx12_fonts[dx12_numFonts];
    memset(header, 0, sizeof(*header));

    ref = theFile;
    token = COM_Parse(&ref);

    if (!Q_stricmp(token, "RitFont")) {
        ri.FS_FreeFile(theFile);

        header->numPages = 0;
        header->sgl[0] = DX12_LoadFontSgl(name);
        if (!header->sgl[0]) {
            memset(header, 0, sizeof(*header));
            return NULL;
        }

        DX12_CopyString(header->name, sizeof(header->name), name);
        dx12_numFonts++;
        return header;
    }

    if (Q_stricmp(token, "RitFontList")) {
        ri.Printf(PRINT_WARNING, "DX12: not a font %s\n", name);
        ri.FS_FreeFile(theFile);
        return NULL;
    }

    while (ref && !error) {
        token = COM_Parse(&ref);
        if (!token[0]) {
            break;
        }

        if (!Q_stricmp(token, "CodePage")) {
            header->codePage = (short)atoi(COM_Parse(&ref));
        } else if (!Q_stricmp(token, "Chars")) {
            header->charTableLength = atoi(COM_Parse(&ref));
            if (header->charTableLength <= 0) {
                error = qtrue;
                break;
            }

            header->charTable = (fontchartable_t *)ri.Malloc(header->charTableLength * sizeof(fontchartable_t));
            if (!header->charTable) {
                error = qtrue;
                break;
            }
            memset(header->charTable, 0, header->charTableLength * sizeof(fontchartable_t));
        } else if (!Q_stricmp(token, "Pages")) {
            header->numPages = atoi(COM_Parse(&ref));
            if (header->numPages <= 0 || header->numPages > 32) {
                error = qtrue;
                break;
            }
        } else if (!Q_stricmp(token, "RitFontName")) {
            token = COM_Parse(&ref);
            if (Q_stricmp(token, "{") || header->numPages <= 0 || header->numPages > 32) {
                error = qtrue;
                break;
            }

            for (int i = 0; i < header->numPages; i++) {
                token = COM_Parse(&ref);
                if (!token[0]) {
                    error = qtrue;
                    break;
                }

                size_t tokenLength = strlen(token) + 1;
                pageNames[i] = (char *)ri.Malloc((int)tokenLength);
                if (!pageNames[i]) {
                    error = qtrue;
                    break;
                }
                memcpy(pageNames[i], token, tokenLength);
            }

            if (error) {
                break;
            }

            token = COM_Parse(&ref);
            if (Q_stricmp(token, "}")) {
                error = qtrue;
                break;
            }
        } else if (!Q_stricmp(token, "CharTable")) {
            if (!header->charTable || header->charTableLength <= 0) {
                error = qtrue;
                break;
            }

            token = COM_Parse(&ref);
            if (Q_stricmp(token, "{")) {
                error = qtrue;
                break;
            }

            for (int i = 0; i < header->charTableLength; i++) {
                token = COM_Parse(&ref);
                if (Q_stricmp(token, "{")) {
                    error = qtrue;
                    break;
                }

                header->charTable[i].cp = (unsigned short)atoi(COM_Parse(&ref));
                header->charTable[i].index = (unsigned char)atoi(COM_Parse(&ref));
                header->charTable[i].loc = (unsigned char)atoi(COM_Parse(&ref));
                COM_Parse(&ref);

                token = COM_Parse(&ref);
                if (Q_stricmp(token, "}")) {
                    error = qtrue;
                    break;
                }
            }

            if (error) {
                break;
            }

            token = COM_Parse(&ref);
            if (Q_stricmp(token, "}")) {
                error = qtrue;
                break;
            }
        } else {
            ri.Printf(PRINT_WARNING, "DX12: bad font token '%s' in %s\n", token, name);
            error = qtrue;
            break;
        }
    }

    ri.FS_FreeFile(theFile);

    if (!error) {
        for (int i = 0; i < header->numPages; i++) {
            if (!pageNames[i]) {
                error = qtrue;
                break;
            }

            header->sgl[i] = DX12_LoadFontSgl(pageNames[i]);
            if (!header->sgl[i]) {
                error = qtrue;
                break;
            }
        }
    }

    for (int i = 0; i < 32; i++) {
        if (pageNames[i]) {
            ri.Free(pageNames[i]);
        }
    }

    if (error) {
        ri.Printf(PRINT_WARNING, "DX12: failed loading font %s\n", name);
        if (header->charTable) {
            ri.Free(header->charTable);
        }
        memset(header, 0, sizeof(*header));
        return NULL;
    }

    DX12_CopyString(header->name, sizeof(header->name), name);
    dx12_numFonts++;
    return header;
}

static void RE_SwipeBegin(float thisTime, float life, qhandle_t hShader)
{
    DX12_SwipeBegin(thisTime, life, hShader);
}

static void RE_SwipePoint(vec3_t point1, vec3_t point2, float time)
{
    DX12_SwipePoint(point1, point2, time);
}

static void RE_SwipeEnd()
{
    DX12_SwipeEnd();
}

static void RE_SetRenderTime(int t)
{
    dx12_renderTime = t;
}

static float RE_Noise(float x, float y, float z, double t)
{
    if (!dx12_noiseInitialized) {
        R_NoiseInit();
        dx12_noiseInitialized = qtrue;
    }
    return R_NoiseGet4f(x, y, z, t);
}

static qboolean RE_SetMode(int mode, const glconfig_t *config)
{
    (void)mode;
    (void)config;
    ri.Printf(PRINT_WARNING, "DX12: SetMode stub. Use vid_restart after changing r_mode.\n");
    return qfalse;
}

static void RE_SetFullscreen(qboolean fullScreen)
{
    ri.Cvar_Set("r_fullscreen", fullScreen ? "1" : "0");
    ri.Printf(PRINT_WARNING, "DX12: SetFullscreen stub. Use vid_restart.\n");
}

static int RE_GetShaderWidth(qhandle_t hShader)
{
    return DX12_GetShaderWidth(hShader);
}

static int RE_GetShaderHeight(qhandle_t hShader)
{
    return DX12_GetShaderHeight(hShader);
}

static const char *RE_GetShaderName(qhandle_t hShader)
{
    return DX12_GetShaderName(hShader);
}

static const char *RE_GetModelName(qhandle_t hModel)
{
    return DX12_GetModelName(hModel);
}

static const char *RE_GetGraphicsInfo()
{
    return DX12_GraphicsInfo();
}

static void DX12_UpdatePoseInternal(refEntity_t *model)
{
    if (!model || !model->tiki || !ri.TIKI_SetPoseInternal || !ri.TIKI_GetSkeletor) {
        return;
    }

    void *skeletor = ri.TIKI_GetSkeletor(model->tiki, model->entityNumber);
    if (!skeletor) {
        return;
    }

    ri.TIKI_SetPoseInternal(skeletor, model->frameInfo, model->bone_tag, model->bone_quat, model->actionWeight);
}

static void RE_ForceUpdatePose(refEntity_t *model)
{
    DX12_UpdatePoseInternal(model);
}

static orientation_t RE_TIKI_Orientation(refEntity_t *model, int tagNum)
{
    orientation_t tag;
    DX12_SetIdentityOrientation(&tag);

    if (!model || !model->tiki || !ri.TIKI_OrientationInternal) {
        return tag;
    }

    DX12_UpdatePoseInternal(model);
    tag = ri.TIKI_OrientationInternal(model->tiki, model->entityNumber, tagNum, model->scale);
    return tag;
}

static qboolean RE_TIKI_IsOnGround(refEntity_t *model, int tagNum, float threshold)
{
    if (!model || !model->tiki || !ri.TIKI_IsOnGroundInternal) {
        return qfalse;
    }

    DX12_UpdatePoseInternal(model);
    return ri.TIKI_IsOnGroundInternal(model->tiki, model->entityNumber, tagNum, threshold);
}

static void RE_SetFrameNumber(int frameNumber)
{
    dx12_frameNumber = frameNumber;
}

static qboolean RE_ImageExists(const char *name)
{
    return DX12_ImageExists(name);
}

static int RE_CountTextureMemory()
{
    return DX12_CountTextureMemory();
}

static qboolean RE_LoadRawImage(const char *name, byte **pic, int *width, int *height)
{
    return DX12_LoadRawImage(name, pic, width, height);
}

static void RE_FreeRawImage(byte *pic)
{
    DX12_FreeRawImage(pic);
}

static void RE_Set2DInitialShaderTime(float startTime)
{
    (void)startTime;
}

static void DX12_FillRefExport(refexport_t *re)
{
    memset(re, 0, sizeof(*re));

    re->Shutdown = RE_Shutdown;
    re->BeginRegistration = RE_BeginRegistration;
    re->RegisterModel = RE_RegisterModel;
    re->RegisterSkin = RE_RegisterSkin;
    re->RegisterShader = RE_RegisterShader;
    re->RegisterShaderNoMip = RE_RegisterShaderNoMip;
    re->LoadWorld = RE_LoadWorld;
    re->SetWorldVisData = RE_SetWorldVisData;
    re->EndRegistration = RE_EndRegistration;
    re->ClearScene = RE_ClearScene;
    re->AddRefEntityToScene = RE_AddRefEntityToScene;
    re->AddPolyToScene = RE_AddPolyToScene;
    re->LightForPoint = RE_LightForPoint;
    re->AddLightToScene = RE_AddLightToScene;
    re->AddAdditiveLightToScene = RE_AddAdditiveLightToScene;
    re->RenderScene = RE_RenderScene;
    re->SetColor = RE_SetColor;
    re->DrawStretchRaw = RE_DrawStretchRaw;
    re->UploadCinematic = RE_UploadCinematic;
    re->BeginFrame = RE_BeginFrame;
    re->EndFrame = RE_EndFrame;
    re->MarkFragments = RE_MarkFragments;
    re->LerpTag = RE_LerpTag;
    re->ModelBounds = RE_ModelBounds;
    re->RegisterFont = RE_RegisterFont;
    re->RemapShader = RE_RemapShader;
    re->GetEntityToken = RE_GetEntityToken;
    re->inPVS = RE_inPVS;
    re->TakeVideoFrame = RE_TakeVideoFrame;
    re->SpawnEffectModel = RE_SpawnEffectModel;
    re->RegisterServerModel = RE_RegisterServerModel;
    re->UnregisterServerModel = RE_UnregisterServerModel;
    re->RefreshShaderNoMip = RE_RegisterShaderNoMip;
    re->FreeModels = RE_FreeModels;
    re->PrintBSPFileSizes = RE_PrintBSPFileSizes;
    re->MapVersion = RE_MapVersion;
    re->AddRefSpriteToScene = RE_AddRefSpriteToScene;
    re->AddTerrainMarkToScene = RE_AddTerrainMarkToScene;
    re->GetRenderEntity = RE_GetRenderEntity;
    re->SavePerformanceCounters = RE_SavePerformanceCounters;
    re->Set2DWindow = RE_Set2DWindow;
    re->DrawStretchPic = RE_DrawStretchPic;
    re->DrawStretchPic2 = RE_DrawStretchPic2;
    re->DrawTilePic = RE_DrawTilePic;
    re->DrawTilePicOffset = RE_DrawTilePicOffset;
    re->DrawTrianglePic = RE_DrawTrianglePic;
    re->DrawBackground = RE_DrawBackground;
    re->DebugLine = RE_DebugLine;
    re->DrawBox = RE_DrawBox;
    re->AddBox = RE_AddBox;
    re->Scissor = RE_Scissor;
    re->DrawLineLoop = RE_DrawLineLoop;
    re->MarkFragmentsForInlineModel = RE_MarkFragmentsForInlineModel;
    re->GetInlineModelBounds = RE_GetInlineModelBounds;
    re->GetLightingForDecal = RE_GetLightingForDecal;
    re->GetLightingForSmoke = RE_GetLightingForSmoke;
    re->R_GatherLightSources = RE_GatherLightSources;
    re->ModelRadius = RE_ModelRadius;
    re->R_Model_GetHandle = RE_Model_GetHandle;
    re->DrawString = RE_DrawString;
    re->GetFontHeight = RE_GetFontHeight;
    re->GetFontStringWidth = RE_GetFontStringWidth;
    re->LoadFont = RE_LoadFont;
    re->SwipeBegin = RE_SwipeBegin;
    re->SwipePoint = RE_SwipePoint;
    re->SwipeEnd = RE_SwipeEnd;
    re->SetRenderTime = RE_SetRenderTime;
    re->Noise = RE_Noise;
    re->SetMode = RE_SetMode;
    re->SetFullscreen = RE_SetFullscreen;
    re->GetShaderWidth = RE_GetShaderWidth;
    re->GetShaderHeight = RE_GetShaderHeight;
    re->GetShaderName = RE_GetShaderName;
    re->GetModelName = RE_GetModelName;
    re->GetGraphicsInfo = RE_GetGraphicsInfo;
    re->ForceUpdatePose = RE_ForceUpdatePose;
    re->TIKI_Orientation = RE_TIKI_Orientation;
    re->TIKI_IsOnGround = RE_TIKI_IsOnGround;
    re->SetFrameNumber = RE_SetFrameNumber;
    re->ImageExists = RE_ImageExists;
    re->CountTextureMemory = RE_CountTextureMemory;
    re->LoadRawImage = RE_LoadRawImage;
    re->FreeRawImage = RE_FreeRawImage;
    re->Set2DInitialShaderTime = RE_Set2DInitialShaderTime;
}

extern "C" Q_EXPORT refexport_t *QDECL GetRefAPI(int apiVersion, refimport_t *rimp)
{
    static refexport_t re;

    if (!rimp) {
        return NULL;
    }

    ri = *rimp;
    memset(&re, 0, sizeof(re));

    if (apiVersion != REF_API_VERSION) {
        ri.Printf(PRINT_ALL, "DX12: mismatched REF_API_VERSION: expected %i, got %i\n", REF_API_VERSION, apiVersion);
        return NULL;
    }

    if (!DX12_Init()) {
        return NULL;
    }

    DX12_FillRefExport(&re);
    return &re;
}
