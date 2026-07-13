#include "tr_dx12_private.h"

#include <math.h>
#include <vector>

static const int DX12_MAX_SCENE_ENTITIES = MAX_REFENTITIES;
static const int DX12_MAX_SCENE_POLYS = 4096;
static const int DX12_MAX_SCENE_VERTS = 65536;
static const int DX12_MAX_SCENE_SPRITES = 2048;

static float DX12_SceneClampFloat(float value, float low, float high)
{
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

struct dx12_scene_poly_t {
    qhandle_t hShader = 0;
    int firstVert = 0;
    int numVerts = 0;
    int renderfx = 0;
};

struct dx12_scene_sprite_t {
    qhandle_t hModel = 0;
    vec3_t origin = {};
    vec3_t axis[3] = {};
    float scale = 1.0f;
    float rotation = 0.0f;
    byte shaderRGBA[4] = { 255, 255, 255, 255 };
    int renderfx = 0;
    float shaderTime = 0.0f;
};

static refEntity_t dx12_sceneEntities[DX12_MAX_SCENE_ENTITIES];
static int dx12_numSceneEntities = 0;

static dx12_scene_poly_t dx12_scenePolys[DX12_MAX_SCENE_POLYS];
static polyVert_t dx12_sceneVerts[DX12_MAX_SCENE_VERTS];
static int dx12_numScenePolys = 0;
static int dx12_numSceneVerts = 0;

static dx12_scene_sprite_t dx12_sceneSprites[DX12_MAX_SCENE_SPRITES];
static int dx12_numSceneSprites = 0;
static std::vector<dx12_vertex_t> dx12_scenePolyTriScratch;

void DX12_ClearScene()
{
    dx12_numSceneEntities = 0;
    dx12_numScenePolys = 0;
    dx12_numSceneVerts = 0;
    dx12_numSceneSprites = 0;
    DX12_ClearDynamicLights();
}

void DX12_AddRefEntityToScene(const refEntity_t *ent, int parentEntityNumber)
{
    if (!ent || dx12_numSceneEntities >= DX12_MAX_SCENE_ENTITIES) {
        return;
    }
    if (ent->reType < 0 || ent->reType >= RT_MAX_REF_ENTITY_TYPE) {
        ri.Printf(PRINT_WARNING, "DX12: bad refEntity type %i\n", ent->reType);
        return;
    }

    refEntity_t *dst = &dx12_sceneEntities[dx12_numSceneEntities++];
    *dst = *ent;
    dst->parentEntity = ENTITYNUM_NONE;

    if (parentEntityNumber != ENTITYNUM_NONE) {
        for (int i = 0; i < dx12_numSceneEntities - 1; i++) {
            if (dx12_sceneEntities[i].entityNumber == parentEntityNumber) {
                dst->parentEntity = i;
                break;
            }
        }
    }
}

void DX12_AddRefSpriteToScene(const refEntity_t *ent)
{
    if (!ent || dx12_numSceneSprites >= DX12_MAX_SCENE_SPRITES) {
        return;
    }

    dx12_scene_sprite_t *sprite = &dx12_sceneSprites[dx12_numSceneSprites++];
    sprite->hModel = ent->hModel;
    VectorCopy(ent->origin, sprite->origin);
    AxisCopy(ent->axis, sprite->axis);
    sprite->scale = ent->scale != 0.0f ? ent->scale : 1.0f;
    sprite->rotation = ent->rotation;
    memcpy(sprite->shaderRGBA, ent->shaderRGBA, sizeof(sprite->shaderRGBA));
    sprite->renderfx = ent->renderfx;
    sprite->shaderTime = ent->shaderTime;
}

qboolean DX12_AddPolyToScene(qhandle_t hShader, int numVerts, const polyVert_t *verts, int renderfx)
{
    if (!verts || numVerts < 3) {
        return qfalse;
    }
    if (dx12_numScenePolys >= DX12_MAX_SCENE_POLYS ||
        dx12_numSceneVerts > DX12_MAX_SCENE_VERTS ||
        numVerts > DX12_MAX_SCENE_VERTS - dx12_numSceneVerts) {
        ri.Printf(PRINT_WARNING, "DX12: exceeded scene poly budget\n");
        return qfalse;
    }

    dx12_scene_poly_t *poly = &dx12_scenePolys[dx12_numScenePolys++];
    poly->hShader = hShader;
    poly->firstVert = dx12_numSceneVerts;
    poly->numVerts = numVerts;
    poly->renderfx = renderfx;

    memcpy(&dx12_sceneVerts[dx12_numSceneVerts], verts, sizeof(polyVert_t) * numVerts);
    dx12_numSceneVerts += numVerts;
    return qtrue;
}

void DX12_AddTerrainMarkToScene(int terrainIndex, qhandle_t hShader, int numVerts, const polyVert_t *verts, int renderfx)
{
    (void)terrainIndex;
    DX12_AddPolyToScene(hShader, numVerts, verts, renderfx);
}

refEntity_t *DX12_GetRenderEntity(int entityNumber)
{
    for (int i = 0; i < dx12_numSceneEntities; i++) {
        if (dx12_sceneEntities[i].entityNumber == entityNumber) {
            return &dx12_sceneEntities[i];
        }
    }

    return NULL;
}

void DX12_ForEachSceneEntity(dx12_scene_entity_callback_t callback, void *userData)
{
    if (!callback) {
        return;
    }

    for (int i = 0; i < dx12_numSceneEntities; i++) {
        callback(&dx12_sceneEntities[i], userData);
    }
}

static void DX12_RenderScenePoly(const refdef_t *fd, const dx12_scene_poly_t *poly, qboolean translucentPass)
{
    if (!poly || poly->numVerts < 3) {
        return;
    }

    if (!DX12_MaterialHasPass(poly->hShader, translucentPass)) {
        return;
    }

    const polyVert_t *verts = &dx12_sceneVerts[poly->firstVert];
    const size_t neededVerts = (size_t)(poly->numVerts - 2) * 3u;
    dx12_scenePolyTriScratch.clear();
    if (dx12_scenePolyTriScratch.capacity() < neededVerts) {
        dx12_scenePolyTriScratch.reserve(neededVerts);
    }
    for (int i = 1; i + 1 < poly->numVerts; i++) {
        const polyVert_t *tri[3] = { &verts[0], &verts[i], &verts[i + 1] };
        dx12_vertex_t out[3] = {};

        for (int j = 0; j < 3; j++) {
            out[j].x = tri[j]->xyz[0];
            out[j].y = tri[j]->xyz[1];
            out[j].z = tri[j]->xyz[2];
            out[j].w = 1.0f;
            out[j].u = tri[j]->st[0];
            out[j].v = tri[j]->st[1];
            out[j].r = (float)tri[j]->modulate[0] / 255.0f;
            out[j].g = (float)tri[j]->modulate[1] / 255.0f;
            out[j].b = (float)tri[j]->modulate[2] / 255.0f;
            out[j].a = (float)tri[j]->modulate[3] / 255.0f;
            out[j].wx = tri[j]->xyz[0];
            out[j].wy = tri[j]->xyz[1];
            out[j].wz = tri[j]->xyz[2];
            out[j].worldValid = 4.0f;
        }

        dx12_scenePolyTriScratch.push_back(out[0]);
        dx12_scenePolyTriScratch.push_back(out[1]);
        dx12_scenePolyTriScratch.push_back(out[2]);
    }

    if (!dx12_scenePolyTriScratch.empty()) {
        DX12_DrawWorldSpaceTriangleList(fd, poly->hShader, dx12_scenePolyTriScratch.data(), (int)dx12_scenePolyTriScratch.size(), translucentPass);
    }
}

static void DX12_AddScenePolyLightcaster(const refdef_t *fd, const dx12_scene_poly_t *poly, int *added)
{
    if (!fd || !poly || !added || *added >= 48 || poly->numVerts < 3) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(poly->hShader);
    if (!material || !material->name[0]) {
        return;
    }

    float radius = 0.0f;
    float intensity = 0.0f;
    vec3_t color;
    if (!DX12_TextureLightInfoForName(material->name, &radius, color, &intensity)) {
        return;
    }

    const polyVert_t *verts = &dx12_sceneVerts[poly->firstVert];
    vec3_t origin;
    vec3_t normal;
    VectorClear(origin);
    VectorClear(normal);
    for (int i = 0; i < poly->numVerts; i++) {
        VectorAdd(origin, verts[i].xyz, origin);
    }
    VectorScale(origin, 1.0f / (float)poly->numVerts, origin);

    for (int i = 1; i + 1 < poly->numVerts; i++) {
        vec3_t a;
        vec3_t b;
        vec3_t cross;
        VectorSubtract(verts[i].xyz, verts[0].xyz, a);
        VectorSubtract(verts[i + 1].xyz, verts[0].xyz, b);
        CrossProduct(a, b, cross);
        VectorAdd(normal, cross, normal);
    }
    if (VectorNormalize(normal) <= 0.0001f) {
        VectorCopy(fd->viewaxis[0], normal);
    }

    float projection = 0.0f;
    float bloom = 0.0f;
    DX12_TextureLightStyleForName(material->name, &projection, &bloom);
    VectorMA(origin, DX12_SceneClampFloat(radius * 0.035f, 6.0f, 24.0f), normal, origin);
    DX12_AddDynamicLightEx(origin, DX12_SceneClampFloat(radius, 80.0f, 1200.0f), color[0] * intensity, color[1] * intensity, color[2] * intensity, 0, qfalse, normal, projection, bloom);
    (*added)++;
}

static void DX12_AddSceneSpriteLightcaster(const refdef_t *fd, const dx12_scene_sprite_t *sprite, int *added)
{
    if (!fd || !sprite || !added || *added >= 48) {
        return;
    }

    const dx12_model_t *model = DX12_ModelForHandle(sprite->hModel);
    if (!model || !model->isSprite || !model->spriteShader) {
        return;
    }

    dx12_material_t *material = DX12_MaterialForHandle(model->spriteShader);
    if (!material || !material->name[0]) {
        return;
    }

    float radius = 0.0f;
    float intensity = 0.0f;
    vec3_t color;
    if (!DX12_TextureLightInfoForName(material->name, &radius, color, &intensity)) {
        return;
    }

    float projection = 0.0f;
    float bloom = 0.0f;
    DX12_TextureLightStyleForName(material->name, &projection, &bloom);
    projection = DX12_SceneClampFloat(projection * 0.25f, 0.0f, 0.18f);
    DX12_AddDynamicLightEx(sprite->origin, DX12_SceneClampFloat(radius, 96.0f, 1400.0f), color[0] * intensity, color[1] * intensity, color[2] * intensity, 0, qtrue, fd->viewaxis[0], projection, bloom);
    (*added)++;
}

static void DX12_AddSceneLightcasters(const refdef_t *fd)
{
    int added = 0;
    for (int i = 0; i < dx12_numScenePolys && added < 48; i++) {
        DX12_AddScenePolyLightcaster(fd, &dx12_scenePolys[i], &added);
    }
    for (int i = 0; i < dx12_numSceneSprites && added < 48; i++) {
        DX12_AddSceneSpriteLightcaster(fd, &dx12_sceneSprites[i], &added);
    }
}

static void DX12_RenderSprite(const refdef_t *fd, const dx12_scene_sprite_t *sprite)
{
    const dx12_model_t *model = DX12_ModelForHandle(sprite->hModel);
    if (!model || !model->isSprite || !model->spriteShader) {
        return;
    }

    if (!fd || fd->width <= 0 || fd->height <= 0) {
        return;
    }

    vec3_t right;
    vec3_t up;
    VectorClear(right);
    VectorClear(up);

    switch (model->spriteType) {
    case DX12_SPRITE_PARALLEL_ORIENTED: {
        const float mag = sqrtf(sprite->axis[1][2] * sprite->axis[1][2] + sprite->axis[1][1] * sprite->axis[1][1]);
        if (mag > 0.0001f) {
            const float invmag = 1.0f / mag;
            const float cr = invmag * sprite->axis[1][1];
            const float sr = invmag * sprite->axis[1][2];
            for (int i = 0; i < 3; i++) {
                up[i] = fd->viewaxis[2][i] * cr - fd->viewaxis[1][i] * sr;
                right[i] = fd->viewaxis[1][i] * cr + fd->viewaxis[2][i] * sr;
            }
        } else {
            VectorNegate(fd->viewaxis[1], right);
            VectorCopy(fd->viewaxis[2], up);
        }
        break;
    }
    case DX12_SPRITE_ORIENTED:
        VectorCopy(sprite->axis[1], right);
        VectorCopy(sprite->axis[2], up);
        break;
    case DX12_SPRITE_PARALLEL_UPRIGHT:
        if (fd->viewaxis[0][2] > 0.999f || fd->viewaxis[0][2] < -0.999f) {
            return;
        }
        VectorSet(up, 0.0f, 0.0f, 1.0f);
        VectorSet(right, fd->viewaxis[0][1], -fd->viewaxis[0][0], 0.0f);
        VectorNormalize(right);
        break;
    case DX12_SPRITE_PARALLEL:
    default:
        VectorNegate(fd->viewaxis[1], right);
        VectorCopy(fd->viewaxis[2], up);
        break;
    }

    if (sprite->rotation != 0.0f) {
        const float radians = DEG2RAD(sprite->rotation);
        const float c = cosf(radians);
        const float s = sinf(radians);
        vec3_t rotatedRight;
        vec3_t rotatedUp;
        for (int i = 0; i < 3; i++) {
            rotatedRight[i] = right[i] * c + up[i] * s;
            rotatedUp[i] = up[i] * c - right[i] * s;
        }
        VectorCopy(rotatedRight, right);
        VectorCopy(rotatedUp, up);
    }

    const float spriteScale = (sprite->scale != 0.0f ? sprite->scale : 1.0f) * model->spriteScale;
    const float halfW = (float)(model->width > 0 ? model->width : 32) * spriteScale * 0.5f;
    const float halfH = (float)(model->height > 0 ? model->height : 32) * spriteScale * 0.5f;
    VectorScale(right, halfW, right);
    VectorScale(up, halfH, up);

    vec3_t points[4];
    for (int i = 0; i < 3; i++) {
        points[0][i] = sprite->origin[i] + up[i] - right[i];
        points[1][i] = sprite->origin[i] + up[i] + right[i];
        points[2][i] = sprite->origin[i] - up[i] - right[i];
        points[3][i] = sprite->origin[i] - up[i] + right[i];
    }

    const float color[4] = {
        (float)sprite->shaderRGBA[0] / 255.0f,
        (float)sprite->shaderRGBA[1] / 255.0f,
        (float)sprite->shaderRGBA[2] / 255.0f,
        (float)sprite->shaderRGBA[3] / 255.0f
    };

    dx12_vertex_t corners[4] = {};
    const float uv[4][2] = {
        { 0.0f, 0.0f },
        { 1.0f, 0.0f },
        { 0.0f, 1.0f },
        { 1.0f, 1.0f }
    };
    for (int i = 0; i < 4; i++) {
        corners[i].x = points[i][0];
        corners[i].y = points[i][1];
        corners[i].z = points[i][2];
        corners[i].w = 1.0f;
        corners[i].u = uv[i][0];
        corners[i].v = uv[i][1];
        corners[i].r = color[0];
        corners[i].g = color[1];
        corners[i].b = color[2];
        corners[i].a = color[3];
        corners[i].wx = points[i][0];
        corners[i].wy = points[i][1];
        corners[i].wz = points[i][2];
        corners[i].worldValid = 4.0f;
    }

    dx12_vertex_t tri[6] = {};
    tri[0] = corners[0];
    tri[1] = corners[2];
    tri[2] = corners[1];
    tri[3] = corners[1];
    tri[4] = corners[2];
    tri[5] = corners[3];
    if (DX12_MaterialHasPass(model->spriteShader, qfalse)) {
        DX12_DrawWorldSpaceTriangleListEx(fd, model->spriteShader, tri, 6, qfalse, qtrue);
    }
    if (DX12_MaterialHasPass(model->spriteShader, qtrue)) {
        DX12_DrawWorldSpaceTriangleListEx(fd, model->spriteShader, tri, 6, qtrue, qtrue);
    }
}

void DX12_RenderScene(const refdef_t *fd)
{
    if (!fd || fd->width <= 0 || fd->height <= 0) {
        return;
    }

    DX12_RecordSceneCounts(dx12_numSceneEntities, dx12_numScenePolys, dx12_numSceneSprites);
    DX12_SetScissor(fd->x, fd->y, fd->width, fd->height);
    DX12_RenderSkyAndFog(fd);
    DX12_AddSceneLightcasters(fd);
    DX12_AddModelLightcastersToScene(fd);
    DX12_RenderShadows(fd);

    if (!(fd->rdflags & RDF_NOWORLDMODEL)) {
        DX12_RenderWorld(fd);
    }

    for (int i = 0; i < dx12_numScenePolys; i++) {
        DX12_RenderScenePoly(fd, &dx12_scenePolys[i], qfalse);
    }
    DX12_RenderModelEntities(fd);

    for (int i = 0; i < dx12_numScenePolys; i++) {
        DX12_RenderScenePoly(fd, &dx12_scenePolys[i], qtrue);
    }

    for (int i = 0; i < dx12_numSceneSprites; i++) {
        DX12_RenderSprite(fd, &dx12_sceneSprites[i]);
    }

    DX12_RenderEffectEntities(fd);
    DX12_RenderLightBlooms(fd);

    DX12_SetScissor(0, 0, 0, 0);
    DX12_Set2DWindow(0, 0, glConfig.vidWidth, glConfig.vidHeight, 0.0f, (float)glConfig.vidWidth, (float)glConfig.vidHeight, 0.0f);
}
