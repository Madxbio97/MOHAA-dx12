#include "tr_dx12_private.h"

#include <math.h>

static qhandle_t dx12_skyMaterials[6] = {};

static const char *const dx12_skySuffixes[6] = {
    "rt",
    "bk",
    "lf",
    "ft",
    "up",
    "dn"
};

static void DX12_ResetSkyMaterials()
{
    memset(dx12_skyMaterials, 0, sizeof(dx12_skyMaterials));
}

static qboolean DX12_SkyHasAnyMaterial()
{
    for (int i = 0; i < 6; i++) {
        if (dx12_skyMaterials[i]) {
            return qtrue;
        }
    }

    return qfalse;
}

static qboolean DX12_LoadSkyMaterialFace(const char *envBase, int face)
{
    char candidate[DX12_MAX_ASSET_PATH];

    if (!envBase || !envBase[0] || face < 0 || face >= 6) {
        return qfalse;
    }
    if (_stricmp(envBase, "-") == 0 || _stricmp(envBase, "half") == 0 || _stricmp(envBase, "full") == 0) {
        return qfalse;
    }

    Com_sprintf(candidate, sizeof(candidate), "%s_%s", envBase, dx12_skySuffixes[face]);
    if (DX12_ImageExists(candidate)) {
        dx12_skyMaterials[face] = DX12_RegisterShader(candidate);
        return dx12_skyMaterials[face] ? qtrue : qfalse;
    }

    Com_sprintf(candidate, sizeof(candidate), "%s%s", envBase, dx12_skySuffixes[face]);
    if (DX12_ImageExists(candidate)) {
        dx12_skyMaterials[face] = DX12_RegisterShader(candidate);
        return dx12_skyMaterials[face] ? qtrue : qfalse;
    }

    return qfalse;
}

static qboolean DX12_LoadSkyMaterialSet(const char *envBase)
{
    int loaded = 0;
    for (int i = 0; i < 6; i++) {
        if (DX12_LoadSkyMaterialFace(envBase, i)) {
            loaded++;
        }
    }
    return loaded > 0 ? qtrue : qfalse;
}

static qboolean DX12_InferSkyEnvBase(const char *shaderName, char *out, size_t outSize)
{
    if (!shaderName || !shaderName[0] || !out || outSize <= 0) {
        return qfalse;
    }

    const char *base = strrchr(shaderName, '/');
    if (!base) {
        base = strrchr(shaderName, '\\');
    }
    base = base ? base + 1 : shaderName;
    if (!base[0]) {
        return qfalse;
    }

    Com_sprintf(out, (int)outSize, "env/%s", base);
    return qtrue;
}

qboolean DX12_SetSkyShader(const char *shaderName)
{
    char inferredEnvBase[DX12_MAX_ASSET_PATH];

    DX12_ResetSkyMaterials();
    DX12_SetLightingSkyShader(NULL, NULL);
    if (!shaderName || !shaderName[0]) {
        return qfalse;
    }

    const char *envBase = DX12_SkyEnvBaseForShader(shaderName);
    if (envBase && envBase[0] && DX12_LoadSkyMaterialSet(envBase)) {
        DX12_SetLightingSkyShader(shaderName, envBase);
        return qtrue;
    }

    if (DX12_InferSkyEnvBase(shaderName, inferredEnvBase, sizeof(inferredEnvBase)) &&
        DX12_LoadSkyMaterialSet(inferredEnvBase)) {
        DX12_SetLightingSkyShader(shaderName, inferredEnvBase);
        return qtrue;
    }

    DX12_ResetSkyMaterials();
    DX12_SetLightingSkyShader(NULL, NULL);
    return qfalse;
}

static qhandle_t DX12_SkyBackgroundMaterial()
{
    if (dx12_skyMaterials[3]) {
        return dx12_skyMaterials[3];
    }
    if (dx12_skyMaterials[4]) {
        return dx12_skyMaterials[4];
    }
    for (int i = 0; i < 6; i++) {
        if (dx12_skyMaterials[i]) {
            return dx12_skyMaterials[i];
        }
    }
    return 0;
}

struct dx12_sky_clip_vertex_t {
    vec3_t dir = {};
    float u = 0.0f;
    float v = 0.0f;
};

static float DX12_SkyForward(const refdef_t *fd, const dx12_sky_clip_vertex_t *v)
{
    return DotProduct(v->dir, fd->viewaxis[0]);
}

static void DX12_SkyLerpVertex(dx12_sky_clip_vertex_t *out, const dx12_sky_clip_vertex_t *a, const dx12_sky_clip_vertex_t *b, float t)
{
    for (int i = 0; i < 3; i++) {
        out->dir[i] = a->dir[i] + (b->dir[i] - a->dir[i]) * t;
    }
    out->u = a->u + (b->u - a->u) * t;
    out->v = a->v + (b->v - a->v) * t;
}

static int DX12_ClipSkyFaceToView(const refdef_t *fd, const dx12_sky_clip_vertex_t *in, int inCount, dx12_sky_clip_vertex_t *out, int outMax)
{
    static const float skyNear = 0.01f;
    int outCount = 0;

    if (!fd || !in || !out || inCount <= 0 || outMax <= 0) {
        return 0;
    }

    dx12_sky_clip_vertex_t prev = in[inCount - 1];
    float prevForward = DX12_SkyForward(fd, &prev);
    qboolean prevInside = prevForward >= skyNear ? qtrue : qfalse;

    for (int i = 0; i < inCount; i++) {
        const dx12_sky_clip_vertex_t cur = in[i];
        const float curForward = DX12_SkyForward(fd, &cur);
        const qboolean curInside = curForward >= skyNear ? qtrue : qfalse;

        if (curInside != prevInside) {
            const float denom = curForward - prevForward;
            const float t = denom != 0.0f ? (skyNear - prevForward) / denom : 0.0f;
            if (outCount >= outMax) {
                return outCount;
            }
            DX12_SkyLerpVertex(&out[outCount++], &prev, &cur, t);
        }
        if (curInside) {
            if (outCount >= outMax) {
                return outCount;
            }
            out[outCount++] = cur;
        }

        prev = cur;
        prevForward = curForward;
        prevInside = curInside;
    }

    return outCount;
}

static void DX12_ProjectSkyVertex(const refdef_t *fd, const dx12_sky_clip_vertex_t *in, dx12_vertex_t *out)
{
    const float forward = Q_max(DX12_SkyForward(fd, in), 0.01f);
    const float right = -DotProduct(in->dir, fd->viewaxis[1]);
    const float up = DotProduct(in->dir, fd->viewaxis[2]);
    const float xScale = (float)fd->width * 0.5f / Q_max(tanf(DEG2RAD(fd->fov_x * 0.5f)), 0.0001f);
    const float yScale = (float)fd->height * 0.5f / Q_max(tanf(DEG2RAD(fd->fov_y * 0.5f)), 0.0001f);
    const float screenX = (float)fd->x + (float)fd->width * 0.5f + right * xScale / forward;
    const float screenY = (float)fd->y + (float)fd->height * 0.5f - up * yScale / forward;

    out->x = (screenX * (2.0f / (float)dx12.width) - 1.0f) * forward;
    out->y = (1.0f - screenY * (2.0f / (float)dx12.height)) * forward;
    out->z = 0.0f;
    out->w = forward;
    out->u = in->u;
    out->v = in->v;
    out->r = out->g = out->b = out->a = 1.0f;
    out->worldValid = 0.0f;
    out->normalValid = 0.0f;
}

static void DX12_SetSkyFaceVertex(dx12_sky_clip_vertex_t *v, float x, float y, float z, float u, float t)
{
    VectorSet(v->dir, x, y, z);
    v->u = u;
    v->v = t;
}

static qhandle_t DX12_SkyMaterialForFace(int face)
{
    if (face >= 0 && face < 6 && dx12_skyMaterials[face]) {
        return dx12_skyMaterials[face];
    }
    return DX12_SkyBackgroundMaterial();
}

static void DX12_RenderSkyFace(const refdef_t *fd, int face, const dx12_sky_clip_vertex_t faceVerts[4])
{
    qhandle_t hShader = DX12_SkyMaterialForFace(face);
    if (!hShader) {
        return;
    }

    dx12_sky_clip_vertex_t clipped[8];
    const int clippedCount = DX12_ClipSkyFaceToView(fd, faceVerts, 4, clipped, (int)(sizeof(clipped) / sizeof(clipped[0])));
    if (clippedCount < 3) {
        return;
    }

    dx12_vertex_t triVerts[18];
    int triCount = 0;
    for (int i = 1; i + 1 < clippedCount && triCount + 3 <= (int)(sizeof(triVerts) / sizeof(triVerts[0])); i++) {
        DX12_ProjectSkyVertex(fd, &clipped[0], &triVerts[triCount++]);
        DX12_ProjectSkyVertex(fd, &clipped[i], &triVerts[triCount++]);
        DX12_ProjectSkyVertex(fd, &clipped[i + 1], &triVerts[triCount++]);
    }

    if (triCount > 0) {
        DX12_DrawSkyTriangleList(hShader, triVerts, triCount);
    }
}

static void DX12_RenderSkyCube(const refdef_t *fd)
{
    dx12_sky_clip_vertex_t faces[6][4];

    DX12_SetSkyFaceVertex(&faces[0][0], -1.0f,  1.0f,  1.0f, 0.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[0][1],  1.0f,  1.0f,  1.0f, 1.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[0][2],  1.0f,  1.0f, -1.0f, 1.0f, 1.0f);
    DX12_SetSkyFaceVertex(&faces[0][3], -1.0f,  1.0f, -1.0f, 0.0f, 1.0f);

    DX12_SetSkyFaceVertex(&faces[1][0], -1.0f, -1.0f,  1.0f, 0.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[1][1], -1.0f,  1.0f,  1.0f, 1.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[1][2], -1.0f,  1.0f, -1.0f, 1.0f, 1.0f);
    DX12_SetSkyFaceVertex(&faces[1][3], -1.0f, -1.0f, -1.0f, 0.0f, 1.0f);

    DX12_SetSkyFaceVertex(&faces[2][0],  1.0f, -1.0f,  1.0f, 0.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[2][1], -1.0f, -1.0f,  1.0f, 1.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[2][2], -1.0f, -1.0f, -1.0f, 1.0f, 1.0f);
    DX12_SetSkyFaceVertex(&faces[2][3],  1.0f, -1.0f, -1.0f, 0.0f, 1.0f);

    DX12_SetSkyFaceVertex(&faces[3][0],  1.0f,  1.0f,  1.0f, 0.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[3][1],  1.0f, -1.0f,  1.0f, 1.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[3][2],  1.0f, -1.0f, -1.0f, 1.0f, 1.0f);
    DX12_SetSkyFaceVertex(&faces[3][3],  1.0f,  1.0f, -1.0f, 0.0f, 1.0f);

    DX12_SetSkyFaceVertex(&faces[4][0], -1.0f, -1.0f,  1.0f, 0.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[4][1],  1.0f, -1.0f,  1.0f, 1.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[4][2],  1.0f,  1.0f,  1.0f, 1.0f, 1.0f);
    DX12_SetSkyFaceVertex(&faces[4][3], -1.0f,  1.0f,  1.0f, 0.0f, 1.0f);

    DX12_SetSkyFaceVertex(&faces[5][0], -1.0f,  1.0f, -1.0f, 0.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[5][1],  1.0f,  1.0f, -1.0f, 1.0f, 0.0f);
    DX12_SetSkyFaceVertex(&faces[5][2],  1.0f, -1.0f, -1.0f, 1.0f, 1.0f);
    DX12_SetSkyFaceVertex(&faces[5][3], -1.0f, -1.0f, -1.0f, 0.0f, 1.0f);

    for (int i = 0; i < 6; i++) {
        DX12_RenderSkyFace(fd, i, faces[i]);
    }
}

void DX12_RenderSkyAndFog(const refdef_t *fd)
{
    if (!fd) {
        return;
    }

    if (DX12_SkyHasAnyMaterial()) {
        DX12_RenderSkyCube(fd);
    }
}
