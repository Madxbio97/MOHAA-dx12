#include "../tr_dx12_private.h"

#include <limits.h>

#ifdef main
#undef main
#endif

dx12_state_t dx12;

static int TestCopyString()
{
    char buffer[5] = {};

    DX12_CopyString(buffer, sizeof(buffer), "renderer");
    if (strcmp(buffer, "rend") != 0) {
        return 1;
    }

    DX12_CopyString(buffer, sizeof(buffer), NULL);
    return buffer[0] == '\0' ? 0 : 2;
}

static int TestUploadSize()
{
    UINT bytes = 0;
    if (!DX12_ComputeUploadSize(4, sizeof(dx12_vertex_t), &bytes) || bytes != 4 * sizeof(dx12_vertex_t)) {
        return 3;
    }
    if (DX12_ComputeUploadSize((size_t)UINT_MAX + 1u, 2, &bytes)) {
        return 4;
    }
    if (DX12_ComputeUploadSize(0, sizeof(dx12_vertex_t), &bytes)) {
        return 5;
    }
    return 0;
}

static int TestFrameUpload()
{
    byte storage[1024] = {};
    UINT offset = 0;
    byte *mapped = NULL;

    dx12.frameIndex = 0;
    dx12.vertexMapped[0] = storage;
    dx12.vertexOffset = 3;

    if (!DX12_AllocateFrameUpload(16, 16, &offset, &mapped)) {
        return 6;
    }
    if (offset != 16 || mapped != storage + 16 || dx12.vertexOffset != 32) {
        return 7;
    }
    if (DX12_AllocateFrameUpload(16, 3, &offset, &mapped)) {
        return 8;
    }

    const UINT capacity = (UINT)((UINT64)sizeof(dx12_vertex_t) * 4u * DX12_MAX_QUADS);
    dx12.vertexOffset = capacity - 4;
    return DX12_FrameUploadFits(8) ? 9 : 0;
}

int main()
{
    int result = TestCopyString();
    if (result != 0) {
        return result;
    }

    result = TestUploadSize();
    return result != 0 ? result : TestFrameUpload();
}
