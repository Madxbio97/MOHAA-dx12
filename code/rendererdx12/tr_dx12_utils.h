#pragma once

#include "tr_dx12_local.h"

void DX12_CopyString(char *dest, size_t destSize, const char *src);
qboolean DX12_ComputeUploadSize(size_t elementCount, size_t elementSize, UINT *bytes);
qboolean DX12_FrameUploadFits(UINT bytes);
qboolean DX12_AllocateFrameUpload(UINT bytes, UINT alignment, UINT *offset, byte **mapped);
