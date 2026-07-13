#include "tr_dx12_private.h"

#include <math.h>

static void DX12_FillBaseConstants(float *constants)
{
    memset(constants, 0, sizeof(float) * DX12_ROOT_CONSTANT_DWORDS);
    constants[0] = dx12.width > 0 ? 2.0f / (float)dx12.width : 0.0f;
    constants[1] = dx12.height > 0 ? 2.0f / (float)dx12.height : 0.0f;
}

qboolean DX12_ProjectPointToScreen(const refdef_t *fd, const vec3_t point, float *screenX, float *screenY, float *depth)
{
    if (!fd || fd->width <= 0 || fd->height <= 0 || !screenX || !screenY || !depth) {
        return qfalse;
    }

    vec3_t local;
    VectorSubtract(point, fd->vieworg, local);

    const float forward = DotProduct(local, fd->viewaxis[0]);
    if (forward <= 1.0f) {
        return qfalse;
    }

    const float right = -DotProduct(local, fd->viewaxis[1]);
    const float up = DotProduct(local, fd->viewaxis[2]);
    const float xScale = (float)fd->width * 0.5f / tanf(DEG2RAD(fd->fov_x * 0.5f));
    const float yScale = (float)fd->height * 0.5f / tanf(DEG2RAD(fd->fov_y * 0.5f));

    *screenX = (float)fd->x + (float)fd->width * 0.5f + right * xScale / forward;
    *screenY = (float)fd->y + (float)fd->height * 0.5f - up * yScale / forward;
    *depth = forward;
    return qtrue;
}

qboolean DX12_ProjectPointToClip(const refdef_t *fd, const vec3_t point, float *clipX, float *clipY, float *clipZ, float *clipW, float *depth)
{
    float sx, sy, viewDepth;
    if (!clipX || !clipY || !clipZ || !clipW || !DX12_ProjectPointToScreen(fd, point, &sx, &sy, &viewDepth)) {
        return qfalse;
    }

    const float ndcX = sx * (2.0f / (float)dx12.width) - 1.0f;
    const float ndcY = 1.0f - sy * (2.0f / (float)dx12.height);
    const float z = DX12_DepthFromViewDepth(fd, viewDepth);

    *clipX = ndcX * viewDepth;
    *clipY = ndcY * viewDepth;
    *clipZ = z * viewDepth;
    *clipW = viewDepth;
    if (depth) {
        *depth = viewDepth;
    }
    return qtrue;
}

float DX12_DepthFromViewDepth(const refdef_t *fd, float depth)
{
    const float farDepth = DX12_FarDepthForView(fd);
    const float nearDepth = DX12_DEPTH_NEAR;
    const float depthRange = dx12.worldDepthMax - dx12.worldDepthMin;

    float z;
    if (depth <= nearDepth) {
        z = dx12.worldDepthMax;
    } else if (farDepth <= nearDepth + 1.0f) {
        z = dx12.worldDepthMin + depthRange * (nearDepth / depth);
    } else {
        const float invRange = 1.0f / (farDepth - nearDepth);
        const float a = -nearDepth * invRange;
        const float b = nearDepth * farDepth * invRange;
        z = a + b / depth;
        z = dx12.worldDepthMin + depthRange * z;
    }
    if (z < 0.0f) {
        z = 0.0f;
    } else if (z > 1.0f) {
        z = 1.0f;
    }
    return z;
}

float DX12_FarDepthForView(const refdef_t *fd)
{
    float farDepth = DX12_DEPTH_FAR_DEFAULT;
    if (fd) {
        if (fd->farclipOverride > DX12_DEPTH_NEAR + 1.0f) {
            farDepth = fd->farclipOverride;
        } else if (fd->farplane_distance > DX12_DEPTH_NEAR + 1.0f) {
            farDepth = fd->farplane_distance;
        }
    }
    if (farDepth < DX12_DEPTH_NEAR + 1.0f) {
        farDepth = DX12_DEPTH_FAR_DEFAULT;
    }
    return farDepth;
}

qboolean DX12_BoundingSphereCulled(const refdef_t *fd, const vec3_t center, float radius)
{
    if (!fd || !center || radius <= 0.0f) {
        return qfalse;
    }

    vec3_t local;
    VectorSubtract(center, fd->vieworg, local);
    const float forward = DotProduct(local, fd->viewaxis[0]);
    const float right = -DotProduct(local, fd->viewaxis[1]);
    const float up = DotProduct(local, fd->viewaxis[2]);

    if (forward + radius < DX12_DEPTH_NEAR) {
        return qtrue;
    }
    if (forward - radius > DX12_FarDepthForView(fd)) {
        return qtrue;
    }

    const float tanHalfX = tanf(DEG2RAD(fd->fov_x * 0.5f));
    const float tanHalfY = tanf(DEG2RAD(fd->fov_y * 0.5f));
    if (tanHalfX <= 0.0f || tanHalfY <= 0.0f) {
        return qfalse;
    }

    const float cosX = 1.0f / sqrtf(1.0f + tanHalfX * tanHalfX);
    const float sinX = tanHalfX * cosX;
    const float cosY = 1.0f / sqrtf(1.0f + tanHalfY * tanHalfY);
    const float sinY = tanHalfY * cosY;

    if (fabsf(right) * cosX - forward * sinX > radius) {
        return qtrue;
    }
    if (fabsf(up) * cosY - forward * sinY > radius) {
        return qtrue;
    }

    return qfalse;
}

void DX12_SetScreenConstants()
{
    float constants[DX12_ROOT_CONSTANT_DWORDS];
    DX12_FillBaseConstants(constants);
    if (dx12.commandList) {
        dx12.commandList->SetGraphicsRoot32BitConstants(1, DX12_ROOT_CONSTANT_DWORDS, constants, 0);
    }
}

void DX12_SetProjectedWorldConstants()
{
    float constants[DX12_ROOT_CONSTANT_DWORDS];
    DX12_FillBaseConstants(constants);
    constants[2] = 0.0f;
    if (dx12.commandList) {
        dx12.commandList->SetGraphicsRoot32BitConstants(1, DX12_ROOT_CONSTANT_DWORDS, constants, 0);
        DX12_BindLightingResources();
    }
}

void DX12_SetWorldDepthRange(float depthMin, float depthMax)
{
    if (depthMin < 0.0f) {
        depthMin = 0.0f;
    } else if (depthMin > 1.0f) {
        depthMin = 1.0f;
    }

    if (depthMax < 0.0f) {
        depthMax = 0.0f;
    } else if (depthMax > 1.0f) {
        depthMax = 1.0f;
    }

    if (depthMax < depthMin) {
        const float tmp = depthMin;
        depthMin = depthMax;
        depthMax = tmp;
    }

    dx12.worldDepthMin = depthMin;
    dx12.worldDepthMax = depthMax;
}

void DX12_SetWorldViewConstants(const refdef_t *fd)
{
    float constants[DX12_ROOT_CONSTANT_DWORDS];
    DX12_FillBaseConstants(constants);

    if (!fd || fd->width <= 0 || fd->height <= 0) {
        DX12_SetProjectedWorldConstants();
        return;
    }

    const float farDepth = DX12_FarDepthForView(fd);
    const float nearDepth = DX12_DEPTH_NEAR;
    const float invRange = 1.0f / (farDepth - nearDepth);
    const float depthRange = dx12.worldDepthMax - dx12.worldDepthMin;
    const float depthA = dx12.worldDepthMin + depthRange * -nearDepth * invRange;
    const float depthB = depthRange * nearDepth * farDepth * invRange;

    constants[2] = 1.0f;
    constants[3] = tanf(DEG2RAD(fd->fov_x * 0.5f));
    constants[4] = fd->viewaxis[0][0];
    constants[5] = fd->viewaxis[0][1];
    constants[6] = fd->viewaxis[0][2];
    constants[7] = depthB;
    constants[8] = fd->viewaxis[1][0];
    constants[9] = fd->viewaxis[1][1];
    constants[10] = fd->viewaxis[1][2];
    constants[11] = (dx12.worldDepthMin >= 0.69f && dx12.worldDepthMax >= 0.99f) ? DX12_DEPTH_NEAR : 0.0f;
    constants[12] = fd->viewaxis[2][0];
    constants[13] = fd->viewaxis[2][1];
    constants[14] = fd->viewaxis[2][2];
    constants[15] = tanf(DEG2RAD(fd->fov_y * 0.5f));
    constants[16] = fd->vieworg[0];
    constants[17] = fd->vieworg[1];
    constants[18] = fd->vieworg[2];
    constants[19] = depthA;
    constants[20] = (float)fd->x;
    constants[21] = (float)fd->y;
    constants[22] = (float)fd->width;
    constants[23] = (float)fd->height;

    if (dx12.commandList) {
        dx12.commandList->SetGraphicsRoot32BitConstants(1, DX12_ROOT_CONSTANT_DWORDS, constants, 0);
        DX12_BindLightingResources();
    }
}

void DX12_FillProjectedPolyVert(dx12_vertex_t *out, const polyVert_t *in, float x, float y, float z, float w)
{
    if (!out || !in) {
        return;
    }

    out->x = x;
    out->y = y;
    out->z = z;
    out->w = w;
    out->u = in->st[0];
    out->v = in->st[1];
    out->r = (float)in->modulate[0] / 255.0f;
    out->g = (float)in->modulate[1] / 255.0f;
    out->b = (float)in->modulate[2] / 255.0f;
    out->a = (float)in->modulate[3] / 255.0f;
    out->worldValid = 0.0f;
    out->normalValid = 0.0f;
}
