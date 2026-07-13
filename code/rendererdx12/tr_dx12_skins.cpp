#include "tr_dx12_private.h"

static const int DX12_MAX_SKINS = 1024;

struct dx12_skin_surface_t {
    char name[MAX_QPATH] = "";
    qhandle_t shader = 0;
};

struct dx12_skin_t {
    bool used = false;
    char name[MAX_QPATH] = "";
    int numSurfaces = 0;
    dx12_skin_surface_t surfaces[MD3_MAX_SURFACES] = {};
};

static dx12_skin_t dx12_skins[DX12_MAX_SKINS];
static int dx12_numSkins = 1;

static qboolean DX12_SkinNameIsFile(const char *name)
{
    const size_t len = name ? strlen(name) : 0;
    return (len >= 5 && !_stricmp(name + len - 5, ".skin")) ? qtrue : qfalse;
}

static void DX12_SkipSkinWhitespaceAndComments(char **data)
{
    char *p = data ? *data : NULL;
    while (p && *p) {
        while (*p && (byte)*p <= ' ') {
            p++;
        }
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') {
                p++;
            }
            continue;
        }
        break;
    }
    if (data) {
        *data = p;
    }
}

static const char *DX12_ParseSkinToken(char **data)
{
    static char token[MAX_QPATH];
    char *p = data ? *data : NULL;
    char *out = token;
    char *end = token;

    token[0] = '\0';
    DX12_SkipSkinWhitespaceAndComments(&p);
    if (!p || !*p) {
        if (data) {
            *data = p;
        }
        return token;
    }

    while (*p && *p != ',' && *p != '\n' && *p != '\r') {
        if ((size_t)(out - token) < sizeof(token) - 1) {
            *out++ = *p;
        }
        p++;
    }
    *out = '\0';

    end = out;
    while (end > token && (byte)end[-1] <= ' ') {
        *--end = '\0';
    }

    while (*p && *p != ',') {
        if (*p == '\n' || *p == '\r') {
            break;
        }
        p++;
    }
    if (*p == ',') {
        p++;
    }

    if (data) {
        *data = p;
    }
    return token;
}

void DX12_ResetSkins()
{
    memset(dx12_skins, 0, sizeof(dx12_skins));
    dx12_numSkins = 1;
}

qhandle_t DX12_RegisterSkin(const char *name)
{
    if (!name || !name[0]) {
        ri.Printf(PRINT_ALL, "DX12: empty name passed to RegisterSkin\n");
        return 0;
    }
    if (strlen(name) >= MAX_QPATH) {
        ri.Printf(PRINT_ALL, "DX12: skin name exceeds MAX_QPATH: %s\n", name);
        return 0;
    }

    for (int i = 1; i < dx12_numSkins; i++) {
        if (dx12_skins[i].used && !Q_stricmp(dx12_skins[i].name, name)) {
            return dx12_skins[i].numSurfaces > 0 ? (qhandle_t)i : 0;
        }
    }

    if (dx12_numSkins >= DX12_MAX_SKINS) {
        ri.Printf(PRINT_WARNING, "DX12: too many skins, could not register %s\n", name);
        return 0;
    }

    const qhandle_t handle = (qhandle_t)dx12_numSkins++;
    dx12_skin_t *skin = &dx12_skins[handle];
    *skin = dx12_skin_t();
    skin->used = true;
    Q_strncpyz(skin->name, name, sizeof(skin->name));

    if (!DX12_SkinNameIsFile(name)) {
        skin->numSurfaces = 1;
        skin->surfaces[0].shader = DX12_RegisterShader(name);
        return handle;
    }

    void *fileBuffer = NULL;
    const long fileLength = ri.FS_ReadFile(name, &fileBuffer);
    if (fileLength <= 0 || !fileBuffer) {
        if (fileBuffer) {
            ri.FS_FreeFile(fileBuffer);
        }
        return 0;
    }

    char *text = (char *)fileBuffer;
    while (text && *text && skin->numSurfaces < MD3_MAX_SURFACES) {
        const char *surfaceName = DX12_ParseSkinToken(&text);
        if (!surfaceName[0]) {
            break;
        }
        if (strstr(surfaceName, "tag_")) {
            DX12_ParseSkinToken(&text);
            continue;
        }

        dx12_skin_surface_t *surface = &skin->surfaces[skin->numSurfaces];
        Q_strncpyz(surface->name, surfaceName, sizeof(surface->name));
        Q_strlwr(surface->name);

        const char *shaderName = DX12_ParseSkinToken(&text);
        if (!shaderName[0]) {
            continue;
        }

        surface->shader = DX12_RegisterShader(shaderName);
        skin->numSurfaces++;
    }

    ri.FS_FreeFile(fileBuffer);
    return skin->numSurfaces > 0 ? handle : 0;
}

qhandle_t DX12_SkinShaderForSurface(qhandle_t skinHandle, const char *surfaceName, qhandle_t fallbackShader)
{
    if (skinHandle <= 0 || skinHandle >= dx12_numSkins || !dx12_skins[skinHandle].used) {
        return fallbackShader;
    }
    if (!surfaceName || !surfaceName[0]) {
        return fallbackShader;
    }

    char lowered[MAX_QPATH];
    Q_strncpyz(lowered, surfaceName, sizeof(lowered));
    Q_strlwr(lowered);

    const dx12_skin_t *skin = &dx12_skins[skinHandle];
    for (int i = 0; i < skin->numSurfaces; i++) {
        if (!strcmp(skin->surfaces[i].name, lowered)) {
            return skin->surfaces[i].shader ? skin->surfaces[i].shader : fallbackShader;
        }
    }

    return fallbackShader;
}
