#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#ifdef USE_INTERNAL_SDL_HEADERS
#include "SDL.h"
#include "SDL_syswm.h"
#else
#include <SDL.h>
#include <SDL_syswm.h>
#endif

#include <stdint.h>

#include "../qcommon/q_shared.h"
#include "../tiki/tiki_shared.h"
#include "../renderercommon/tr_public.h"

extern "C" {
extern refimport_t ri;
extern glconfig_t glConfig;
float R_NoiseGet4f(float x, float y, float z, double t);
void R_NoiseInit(void);
}

qboolean DX12_Init();
void DX12_Shutdown(qboolean destroyWindow);
void DX12_BeginFrame();
void DX12_EndFrame();
const char *DX12_GraphicsInfo();

qhandle_t DX12_RegisterShader(const char *name);
qhandle_t DX12_RegisterShaderNoMip(const char *name);
qhandle_t DX12_RegisterSkin(const char *name);
void DX12_ResetSkins();
qhandle_t DX12_SkinShaderForSurface(qhandle_t skinHandle, const char *surfaceName, qhandle_t fallbackShader);
void DX12_RemapShader(const char *oldShader, const char *newShader);
void DX12_SetShaderUsesGlobalColor(qhandle_t hShader, qboolean usesGlobalColor);
void DX12_DrawStretchPic(float x, float y, float w, float h, float s1, float t1, float s2, float t2, qhandle_t hShader, const float *color);
void DX12_DrawTrianglePic(const vec2_t vPoints[3], const vec2_t vTexCoords[3], qhandle_t hShader, const float *color);
void DX12_DrawTilePic(float x, float y, float w, float h, qhandle_t hShader, int offsetX, int offsetY, const float *color);
void DX12_DrawStretchRaw(int x, int y, int w, int h, int cols, int rows, int components, const byte *data, const float *color);
void DX12_DrawBox(float x, float y, float w, float h, const float *color);
void DX12_Set2DWindow(int x, int y, int w, int h, float left, float right, float bottom, float top);
void DX12_SetScissor(int x, int y, int width, int height);
int DX12_GetShaderWidth(qhandle_t hShader);
int DX12_GetShaderHeight(qhandle_t hShader);
const char *DX12_GetShaderName(qhandle_t hShader);
int DX12_CountTextureMemory();
qboolean DX12_LoadRawImage(const char *name, byte **pic, int *width, int *height);
void DX12_FreeRawImage(byte *pic);
qboolean DX12_ImageExists(const char *name);

qhandle_t DX12_RegisterModel(const char *name);
void DX12_ResetModels();
const char *DX12_GetModelName(qhandle_t handle);
dtiki_t *DX12_ModelTikiForHandle(qhandle_t handle);
float DX12_ModelRadiusForHandle(qhandle_t handle);
void DX12_ModelBoundsForHandle(qhandle_t handle, vec3_t mins, vec3_t maxs);

void DX12_LoadWorld(const char *name);
void DX12_ResetWorld();
int DX12_WorldMapVersion();
qboolean DX12_WorldBrushModelBounds(int modelIndex, vec3_t mins, vec3_t maxs);
void DX12_ClearScene();
void DX12_AddRefEntityToScene(const refEntity_t *ent, int parentEntityNumber);
void DX12_AddRefSpriteToScene(const refEntity_t *ent);
qboolean DX12_AddPolyToScene(qhandle_t hShader, int numVerts, const polyVert_t *verts, int renderfx);
void DX12_SwipeBegin(float thisTime, float life, qhandle_t hShader);
void DX12_SwipePoint(vec3_t point1, vec3_t point2, float time);
void DX12_SwipeEnd();
void DX12_AddTerrainMarkToScene(int terrainIndex, qhandle_t hShader, int numVerts, const polyVert_t *verts, int renderfx);
int DX12_MarkFragments(int numPoints, const vec3_t *points, const vec3_t projection,
    int maxPoints, vec3_t pointBuffer, int maxFragments, markFragment_t *fragmentBuffer, float radiusSquared);
int DX12_MarkFragmentsForInlineModel(clipHandle_t bmodel, const vec3_t angles, const vec3_t origin, int numPoints,
    const vec3_t *points, const vec3_t projection, int maxPoints, vec3_t pointBuffer,
    int maxFragments, markFragment_t *fragmentBuffer, float radiusSquared);
void DX12_AddDynamicLight(const vec3_t org, float intensity, float r, float g, float b, int type, qboolean additive);
qboolean DX12_LightGridValue(const vec3_t point, vec3_t light);
int DX12_LightForPoint(vec3_t point, vec3_t ambientLight, vec3_t directedLight, vec3_t lightDir);
void DX12_GetLightingForDecal(vec3_t light, const vec3_t facing, const vec3_t origin);
void DX12_GetLightingForSmoke(vec3_t light, const vec3_t origin);
int DX12_GatherLightSources(const vec3_t pos, vec3_t *lightPos, vec3_t *lightIntensity, int maxLights);
refEntity_t *DX12_GetRenderEntity(int entityNumber);
void DX12_RenderScene(const refdef_t *fd);
