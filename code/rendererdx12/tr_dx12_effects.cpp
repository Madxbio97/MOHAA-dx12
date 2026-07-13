#include "tr_dx12_private.h"

#include <math.h>

static qhandle_t dx12_effectBeamFallbackShader = 0;

static void DX12_EffectColorFromEntity(const refEntity_t *ent, float color[4])
{
    if (!ent || !color) {
        return;
    }

    color[0] = (float)ent->shaderRGBA[0] / 255.0f;
    color[1] = (float)ent->shaderRGBA[1] / 255.0f;
    color[2] = (float)ent->shaderRGBA[2] / 255.0f;
    color[3] = (float)ent->shaderRGBA[3] / 255.0f;
}

static void DX12_EffectSetVertex(dx12_vertex_t *out, const vec3_t point, float u, float v, const float color[4])
{
    if (!out || !point || !color) {
        return;
    }

    *out = dx12_vertex_t();
    out->x = point[0];
    out->y = point[1];
    out->z = point[2];
    out->w = 1.0f;
    out->u = u;
    out->v = v;
    out->r = color[0];
    out->g = color[1];
    out->b = color[2];
    out->a = color[3];
    out->wx = point[0];
    out->wy = point[1];
    out->wz = point[2];
    out->worldValid = 4.0f;
}

static void DX12_DrawEffectPasses(const refdef_t *fd, qhandle_t hShader, const dx12_vertex_t *verts, int numVerts)
{
    if (!hShader || !verts || numVerts < 3) {
        return;
    }

    if (DX12_MaterialHasPass(hShader, qfalse)) {
        DX12_DrawWorldSpaceTriangleListEx(fd, hShader, verts, numVerts, qfalse, qtrue);
    }
    if (DX12_MaterialHasPass(hShader, qtrue)) {
        DX12_DrawWorldSpaceTriangleListEx(fd, hShader, verts, numVerts, qtrue, qtrue);
    }
}

static qhandle_t DX12_EffectSpriteShader(const refEntity_t *ent)
{
    if (!ent) {
        return 0;
    }
    if (ent->customShader) {
        return ent->customShader;
    }

    const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
    if (model && model->isSprite) {
        return model->spriteShader;
    }
    return 0;
}

static void DX12_RenderEntitySprite(const refdef_t *fd, const refEntity_t *ent)
{
    const qhandle_t hShader = DX12_EffectSpriteShader(ent);
    if (!fd || !ent || !hShader) {
        return;
    }

    float radius = ent->radius;
    if (radius <= 0.0f) {
        const dx12_model_t *model = DX12_ModelForHandle(ent->hModel);
        if (model && model->isSprite) {
            const int size = (model->width > model->height ? model->width : model->height);
            radius = (float)(size > 0 ? size : 32) * model->spriteScale * 0.5f;
        } else {
            radius = 16.0f;
        }
    }

    vec3_t left;
    vec3_t up;
    if (ent->rotation == 0.0f) {
        VectorScale(fd->viewaxis[1], radius, left);
        VectorScale(fd->viewaxis[2], radius, up);
    } else {
        const float radians = DEG2RAD(ent->rotation);
        const float s = sinf(radians);
        const float c = cosf(radians);
        VectorScale(fd->viewaxis[1], c * radius, left);
        VectorMA(left, -s * radius, fd->viewaxis[2], left);
        VectorScale(fd->viewaxis[2], c * radius, up);
        VectorMA(up, s * radius, fd->viewaxis[1], up);
    }

    vec3_t points[4];
    for (int i = 0; i < 3; i++) {
        points[0][i] = ent->origin[i] + left[i] + up[i];
        points[1][i] = ent->origin[i] - left[i] + up[i];
        points[2][i] = ent->origin[i] - left[i] - up[i];
        points[3][i] = ent->origin[i] + left[i] - up[i];
    }

    float color[4] = {};
    DX12_EffectColorFromEntity(ent, color);

    dx12_vertex_t corners[4] = {};
    DX12_EffectSetVertex(&corners[0], points[0], 0.0f, 0.0f, color);
    DX12_EffectSetVertex(&corners[1], points[1], 1.0f, 0.0f, color);
    DX12_EffectSetVertex(&corners[2], points[2], 1.0f, 1.0f, color);
    DX12_EffectSetVertex(&corners[3], points[3], 0.0f, 1.0f, color);

    dx12_vertex_t tris[6] = {};
    tris[0] = corners[0];
    tris[1] = corners[1];
    tris[2] = corners[3];
    tris[3] = corners[3];
    tris[4] = corners[1];
    tris[5] = corners[2];
    DX12_DrawEffectPasses(fd, hShader, tris, 6);
}

static qhandle_t DX12_EffectBeamShader(const refEntity_t *ent)
{
    if (ent && ent->customShader) {
        return ent->customShader;
    }
    if (!dx12_effectBeamFallbackShader) {
        dx12_effectBeamFallbackShader = DX12_RegisterShaderNoMip("beamshader");
    }
    return dx12_effectBeamFallbackShader ? dx12_effectBeamFallbackShader : dx12_whiteMaterial;
}

static void DX12_RenderBeam(const refdef_t *fd, const refEntity_t *ent)
{
    static const int NUM_BEAM_SEGS = 6;

    if (!fd || !ent) {
        return;
    }

    vec3_t direction;
    vec3_t normal;
    VectorSubtract(ent->oldorigin, ent->origin, direction);
    VectorCopy(direction, normal);
    if (VectorNormalize(normal) == 0.0f) {
        return;
    }

    float radius = ent->radius;
    if (radius <= 0.0f) {
        radius = ent->frame > 0 ? (float)ent->frame * 0.5f : 4.0f;
    }
    if (radius <= 0.0f) {
        radius = 4.0f;
    }

    vec3_t perp;
    PerpendicularVector(perp, normal);
    VectorScale(perp, radius, perp);

    vec3_t start[NUM_BEAM_SEGS];
    vec3_t end[NUM_BEAM_SEGS];
    for (int i = 0; i < NUM_BEAM_SEGS; i++) {
        vec3_t offset;
        RotatePointAroundVector(offset, normal, perp, (360.0f / (float)NUM_BEAM_SEGS) * (float)i);
        VectorAdd(ent->origin, offset, start[i]);
        VectorAdd(ent->oldorigin, offset, end[i]);
    }

    float color[4] = {};
    DX12_EffectColorFromEntity(ent, color);
    if (!ent->customShader && color[0] == 0.0f && color[1] == 0.0f && color[2] == 0.0f) {
        color[0] = 1.0f;
        color[3] = 1.0f;
    } else if (color[3] == 0.0f) {
        color[3] = 1.0f;
    }

    dx12_vertex_t tris[NUM_BEAM_SEGS * 6] = {};
    int out = 0;
    for (int i = 0; i < NUM_BEAM_SEGS; i++) {
        const int j = (i + 1) % NUM_BEAM_SEGS;
        const float u0 = (float)i / (float)NUM_BEAM_SEGS;
        const float u1 = (float)(i + 1) / (float)NUM_BEAM_SEGS;
        DX12_EffectSetVertex(&tris[out++], start[i], u0, 0.0f, color);
        DX12_EffectSetVertex(&tris[out++], end[i], u0, 1.0f, color);
        DX12_EffectSetVertex(&tris[out++], start[j], u1, 0.0f, color);
        DX12_EffectSetVertex(&tris[out++], start[j], u1, 0.0f, color);
        DX12_EffectSetVertex(&tris[out++], end[i], u0, 1.0f, color);
        DX12_EffectSetVertex(&tris[out++], end[j], u1, 1.0f, color);
    }

    DX12_DrawEffectPasses(fd, DX12_EffectBeamShader(ent), tris, out);
}

static void DX12_RenderEffectEntityCallback(const refEntity_t *ent, void *userData)
{
    const refdef_t *fd = (const refdef_t *)userData;
    if (!fd || !ent || (ent->renderfx & RF_DONTDRAW)) {
        return;
    }

    if (ent->reType == RT_SPRITE) {
        DX12_RenderEntitySprite(fd, ent);
    } else if (ent->reType == RT_BEAM) {
        DX12_RenderBeam(fd, ent);
    }
}

void DX12_RenderEffectEntities(const refdef_t *fd)
{
    if (!fd || fd->width <= 0 || fd->height <= 0) {
        return;
    }

    DX12_ForEachSceneEntity(DX12_RenderEffectEntityCallback, (void *)fd);
}
