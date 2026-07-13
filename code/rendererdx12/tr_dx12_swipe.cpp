#include "tr_dx12_local.h"

#include <string.h>

static const int DX12_MAX_SWIPE_POINTS = 1024;

struct dx12_swipe_point_t {
    vec3_t points[2] = {};
    float time = 0.0f;
};

struct dx12_swipe_t {
    qboolean active = qfalse;
    float time = 0.0f;
    float life = 0.0f;
    qhandle_t shader = 0;
    int numPoints = 0;
    dx12_swipe_point_t points[DX12_MAX_SWIPE_POINTS];
};

static dx12_swipe_t dx12_swipe;

static void DX12_ResetSwipe()
{
    memset(&dx12_swipe, 0, sizeof(dx12_swipe));
}

void DX12_SwipeBegin(float thisTime, float life, qhandle_t hShader)
{
    DX12_ResetSwipe();
    if (life <= 0.0f || hShader <= 0) {
        return;
    }

    dx12_swipe.active = qtrue;
    dx12_swipe.time = thisTime;
    dx12_swipe.life = life;
    dx12_swipe.shader = hShader;
}

void DX12_SwipePoint(vec3_t point1, vec3_t point2, float time)
{
    if (!dx12_swipe.active || dx12_swipe.numPoints >= DX12_MAX_SWIPE_POINTS) {
        return;
    }

    dx12_swipe_point_t *point = &dx12_swipe.points[dx12_swipe.numPoints++];
    VectorCopy(point1, point->points[0]);
    VectorCopy(point2, point->points[1]);
    point->time = time;
}

void DX12_SwipeEnd()
{
    if (!dx12_swipe.active || dx12_swipe.numPoints < 2 || dx12_swipe.life <= 0.0f) {
        DX12_ResetSwipe();
        return;
    }

    const float invLife = 1.0f / dx12_swipe.life;
    const float denom = (float)Q_max(dx12_swipe.numPoints - 1, 1);
    for (int i = 0; i + 1 < dx12_swipe.numPoints; i++) {
        const dx12_swipe_point_t *a = &dx12_swipe.points[i];
        const dx12_swipe_point_t *b = &dx12_swipe.points[i + 1];
        const float ageA = dx12_swipe.time - a->time;
        const float ageB = dx12_swipe.time - b->time;
        const float alphaA = (ageA >= 0.0f) ? Q_clamp_float(1.0f - ageA * invLife, 0.0f, 1.0f) : 0.0f;
        const float alphaB = (ageB >= 0.0f) ? Q_clamp_float(1.0f - ageB * invLife, 0.0f, 1.0f) : 0.0f;
        if (alphaA <= 0.0f && alphaB <= 0.0f) {
            continue;
        }

        const float s0 = (float)i / denom;
        const float s1 = (float)(i + 1) / denom;
        const byte modA = (byte)(Q_clamp_float(alphaA, 0.0f, 1.0f) * 255.0f);
        const byte modB = (byte)(Q_clamp_float(alphaB, 0.0f, 1.0f) * 255.0f);

        polyVert_t tri[3] = {};
        VectorCopy(a->points[0], tri[0].xyz);
        tri[0].st[0] = s0;
        tri[0].st[1] = 0.0f;
        tri[0].modulate[0] = tri[0].modulate[1] = tri[0].modulate[2] = tri[0].modulate[3] = modA;
        VectorCopy(a->points[1], tri[1].xyz);
        tri[1].st[0] = s0;
        tri[1].st[1] = 1.0f;
        tri[1].modulate[0] = tri[1].modulate[1] = tri[1].modulate[2] = tri[1].modulate[3] = modA;
        VectorCopy(b->points[0], tri[2].xyz);
        tri[2].st[0] = s1;
        tri[2].st[1] = 0.0f;
        tri[2].modulate[0] = tri[2].modulate[1] = tri[2].modulate[2] = tri[2].modulate[3] = modB;
        DX12_AddPolyToScene(dx12_swipe.shader, 3, tri, 0);

        VectorCopy(b->points[0], tri[0].xyz);
        tri[0].st[0] = s1;
        tri[0].st[1] = 0.0f;
        tri[0].modulate[0] = tri[0].modulate[1] = tri[0].modulate[2] = tri[0].modulate[3] = modB;
        VectorCopy(a->points[1], tri[1].xyz);
        tri[1].st[0] = s0;
        tri[1].st[1] = 1.0f;
        tri[1].modulate[0] = tri[1].modulate[1] = tri[1].modulate[2] = tri[1].modulate[3] = modA;
        VectorCopy(b->points[1], tri[2].xyz);
        tri[2].st[0] = s1;
        tri[2].st[1] = 1.0f;
        tri[2].modulate[0] = tri[2].modulate[1] = tri[2].modulate[2] = tri[2].modulate[3] = modB;
        DX12_AddPolyToScene(dx12_swipe.shader, 3, tri, 0);
    }

    DX12_ResetSwipe();
}
