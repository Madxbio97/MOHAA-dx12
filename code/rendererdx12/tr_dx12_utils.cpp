#include "tr_dx12_private.h"

#include <limits.h>

static UINT DX12_FrameUploadCapacity()
{
    const UINT64 capacity = (UINT64)sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS;
    return capacity <= UINT_MAX ? (UINT)capacity : UINT_MAX;
}

void DX12_CopyString(char *dest, size_t destSize, const char *src)
{
    if (!dest || destSize == 0) {
        return;
    }

    if (!src) {
        dest[0] = '\0';
        return;
    }

    size_t length = strlen(src);
    if (length >= destSize) {
        length = destSize - 1;
    }

    memmove(dest, src, length);
    dest[length] = '\0';
}

qboolean DX12_ComputeUploadSize(size_t elementCount, size_t elementSize, UINT *bytes)
{
    if (!bytes || elementCount == 0 || elementSize == 0 || elementCount > UINT_MAX / elementSize) {
        return qfalse;
    }

    *bytes = (UINT)(elementCount * elementSize);
    return qtrue;
}

qboolean DX12_FrameUploadFits(UINT bytes)
{
    const UINT capacity = DX12_FrameUploadCapacity();
    if (bytes == 0 || !dx12.vertexMapped[dx12.frameIndex] || dx12.vertexOffset > capacity) {
        return qfalse;
    }

    return bytes <= capacity - dx12.vertexOffset ? qtrue : qfalse;
}

qboolean DX12_AllocateFrameUpload(UINT bytes, UINT alignment, UINT *offset, byte **mapped)
{
    if (!offset || !mapped || bytes == 0 || !dx12.vertexMapped[dx12.frameIndex]) {
        return qfalse;
    }
    if (alignment == 0 || (alignment & (alignment - 1u)) != 0) {
        return qfalse;
    }

    const UINT64 alignedOffset = ((UINT64)dx12.vertexOffset + alignment - 1u) & ~((UINT64)alignment - 1u);
    const UINT capacity = DX12_FrameUploadCapacity();
    if (alignedOffset > capacity || bytes > capacity - (UINT)alignedOffset) {
        return qfalse;
    }

    *offset = (UINT)alignedOffset;
    *mapped = dx12.vertexMapped[dx12.frameIndex] + *offset;
    dx12.vertexOffset = *offset + bytes;
    return qtrue;
}
