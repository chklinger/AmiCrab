#include <string.h>

#include "openclaw/oc_amiga_path.h"

static int oc_amiga_path_char_ok(unsigned char c)
{
    if (c < 0x20U || c == 0x7FU) return 0;
    return 1;
}

static int oc_amiga_path_component_ok(const char *start, size_t length)
{
    if (length == 0U) return 0;
    if (length == 1U && start[0] == '.') return 0;
    if (length == 2U && start[0] == '.' && start[1] == '.') return 0;
    return 1;
}

oc_amiga_path_result oc_amiga_path_validate(const char *path)
{
    size_t length;
    size_t colon;
    size_t i;
    size_t component_start;
    if (path == NULL || path[0] == '\0') return OC_AMIGA_PATH_EMPTY;
    length = strlen(path);
    if (length >= OC_AMIGA_PATH_MAX) return OC_AMIGA_PATH_TOO_LONG;
    colon = 0U;
    for (i = 0U; i < length; i++) {
        unsigned char c;
        c = (unsigned char)path[i];
        if (!oc_amiga_path_char_ok(c)) return OC_AMIGA_PATH_BAD_CHARACTER;
        if (c == ':') {
            if (colon != 0U) return OC_AMIGA_PATH_BAD_VOLUME;
            colon = i;
        }
    }
    if (colon == 0U) {
        /* Either no colon at all or a leading colon (":foo" is relative to
         * the current volume root, so it is not an explicit absolute path). */
        return path[0] == ':' ? OC_AMIGA_PATH_BAD_VOLUME : OC_AMIGA_PATH_RELATIVE;
    }
    for (i = 0U; i < colon; i++) {
        if (path[i] == '/') return OC_AMIGA_PATH_BAD_VOLUME;
    }
    /* Volume root alone is a valid absolute path. */
    if (colon + 1U == length) return OC_AMIGA_PATH_OK;
    if (path[colon + 1U] == '/') return OC_AMIGA_PATH_TRAVERSAL;
    component_start = colon + 1U;
    for (i = colon + 1U; i <= length; i++) {
        if (i == length || path[i] == '/') {
            if (!oc_amiga_path_component_ok(path + component_start, i - component_start))
                return OC_AMIGA_PATH_TRAVERSAL;
            component_start = i + 1U;
        }
    }
    return OC_AMIGA_PATH_OK;
}

int oc_amiga_path_is_absolute(const char *path)
{
    return oc_amiga_path_validate(path) == OC_AMIGA_PATH_OK;
}

int oc_amiga_path_is_volume_root(const char *path)
{
    const char *colon;
    if (oc_amiga_path_validate(path) != OC_AMIGA_PATH_OK) return 0;
    colon = strchr(path, ':');
    return colon != NULL && colon[1] == '\0';
}
