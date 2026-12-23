#ifndef OPENCLAW_OC_AMIGA_PATH_H
#define OPENCLAW_OC_AMIGA_PATH_H

#include <stddef.h>

/*
 * Validation for absolute AmigaDOS paths used by the node.invoke capability
 * core. A path is accepted only when it names a volume or assign explicitly
 * ("Work:...", "RAM:...") and contains no parent-directory traversal.
 *
 * AmigaDOS treats an empty path component (a leading '/', "//", or a
 * trailing '/') as "parent directory", so every empty component is rejected,
 * as are the POSIX-style "." and ".." components and relative paths without
 * a volume prefix. "Volume:" alone (the volume root) is valid.
 *
 * No platform dependencies and no heap use; built and tested on the host.
 */

#define OC_AMIGA_PATH_MAX 256U

typedef enum oc_amiga_path_result {
    OC_AMIGA_PATH_OK = 0,
    OC_AMIGA_PATH_EMPTY = 1,
    OC_AMIGA_PATH_TOO_LONG = 2,
    OC_AMIGA_PATH_RELATIVE = 3,
    OC_AMIGA_PATH_BAD_VOLUME = 4,
    OC_AMIGA_PATH_TRAVERSAL = 5,
    OC_AMIGA_PATH_BAD_CHARACTER = 6
} oc_amiga_path_result;

/* Full validation verdict for one path. */
oc_amiga_path_result oc_amiga_path_validate(const char *path);

/* Convenience: 1 when oc_amiga_path_validate reports OC_AMIGA_PATH_OK. */
int oc_amiga_path_is_absolute(const char *path);
int oc_amiga_path_is_volume_root(const char *path);

#endif
