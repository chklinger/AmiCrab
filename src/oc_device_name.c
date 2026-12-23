#include <string.h>

#include "openclaw/oc_device_name.h"

static int printable(unsigned int c)
{
    return (c >= 0x20U && c <= 0x7EU) || c >= 0xA0U;
}

int oc_device_name_valid(const char *name)
{
    size_t length;
    size_t i;
    if (name == NULL) return 0;
    length = strlen(name);
    if (length == 0U) return 1;
    if (length > OC_DEVICE_NAME_MAX) return 0;
    for (i = 0U; i < length; i++)
        if (!printable((unsigned char)name[i])) return 0;
    return name[0] != ' ' && name[length - 1U] != ' ';
}

int oc_device_name_from_prefs_value(const char *value, char *name, size_t capacity)
{
    size_t length;
    if (name == NULL || capacity == 0U) return 0;
    name[0] = '\0';
    if (value == NULL) return 0;
    length = strcspn(value, "\r\n");
    if (length == 0U || length > OC_DEVICE_NAME_MAX || length >= capacity) return 0;
    memcpy(name, value, length);
    name[length] = '\0';
    if (!oc_device_name_valid(name)) {
        name[0] = '\0';
        return 0;
    }
    return 1;
}

int oc_device_name_display(
    const char *name,
    const char *fallback,
    char *output,
    size_t capacity)
{
    size_t used;
    const unsigned char *cursor;
    if (output == NULL || capacity == 0U) return 0;
    output[0] = '\0';
    if (name != NULL && name[0] != '\0' && oc_device_name_valid(name)) {
        used = 0U;
        for (cursor = (const unsigned char *)name; *cursor != '\0'; cursor++) {
            unsigned int c;
            c = *cursor;
            if (c < 0x80U) {
                if (used + 1U >= capacity) break;
                output[used++] = (char)c;
            } else {
                if (used + 2U >= capacity) break;
                output[used++] = (char)(0xC0U | (c >> 6));
                output[used++] = (char)(0x80U | (c & 0x3FU));
            }
        }
        if (*cursor == '\0') {
            output[used] = '\0';
            return 1;
        }
        output[0] = '\0';
    }
    if (fallback == NULL || strlen(fallback) >= capacity) return 0;
    strcpy(output, fallback);
    return 0;
}

/* ASCII case-insensitive key match followed by '='. */
static int key_matches(const char *line, size_t length, const char *key)
{
    size_t i;
    for (i = 0U; key[i] != '\0'; i++) {
        char a;
        char b;
        if (i >= length) return 0;
        a = line[i];
        b = key[i];
        if (a >= 'a' && a <= 'z') a = (char)(a - 'a' + 'A');
        if (b >= 'a' && b <= 'z') b = (char)(b - 'a' + 'A');
        if (a != b) return 0;
    }
    return i < length && line[i] == '=';
}

oc_device_name_scan oc_device_name_from_prefs_text(
    const char *text,
    size_t length,
    char *name,
    size_t capacity)
{
    oc_device_name_scan result;
    size_t start;
    size_t key_length;
    if (name == NULL || capacity == 0U) return OC_DEVICE_NAME_SCAN_NONE;
    name[0] = '\0';
    if (text == NULL) return OC_DEVICE_NAME_SCAN_NONE;
    result = OC_DEVICE_NAME_SCAN_NONE;
    key_length = strlen(OC_DEVICE_NAME_PREFS_KEY);
    start = 0U;
    while (start < length) {
        size_t end;
        end = start;
        while (end < length && text[end] != '\n' && text[end] != '\0') end++;
        if (key_matches(text + start, end - start, OC_DEVICE_NAME_PREFS_KEY)) {
            char value[OC_DEVICE_NAME_CAPACITY + 2U];
            size_t value_length;
            value_length = end - start - key_length - 1U;
            if (value_length > 0U && text[start + key_length + value_length] == '\r')
                value_length--;
            if (value_length == 0U) {
                name[0] = '\0';
                result = OC_DEVICE_NAME_SCAN_NONE;
            } else if (value_length >= sizeof(value)) {
                name[0] = '\0';
                result = OC_DEVICE_NAME_SCAN_INVALID;
            } else {
                memcpy(value, text + start + key_length + 1U, value_length);
                value[value_length] = '\0';
                result = oc_device_name_from_prefs_value(value, name, capacity)
                    ? OC_DEVICE_NAME_SCAN_SET : OC_DEVICE_NAME_SCAN_INVALID;
            }
        }
        if (end < length && text[end] == '\0') break;
        start = end + 1U;
    }
    return result;
}

static int label_usable(const char *label)
{
    return label != NULL && label[0] != '\0' && strlen(label) < OC_DEVICE_NAME_UTF8_CAPACITY;
}

void oc_device_name_follow_init(oc_device_name_follow *follow, const char *label)
{
    if (follow == NULL) return;
    memset(follow, 0, sizeof(*follow));
    if (!label_usable(label)) label = OC_DEVICE_NAME_NODE_DEFAULT;
    strcpy(follow->session, label);
    strcpy(follow->wanted, label);
}

int oc_device_name_follow_set(oc_device_name_follow *follow, const char *label)
{
    if (follow == NULL) return 0;
    if (!label_usable(label)) return follow->pending;
    if (strcmp(follow->wanted, label) != 0) {
        strcpy(follow->wanted, label);
        follow->changes++;
    }
    follow->pending = strcmp(follow->wanted, follow->session) != 0;
    return follow->pending;
}

int oc_device_name_follow_due(const oc_device_name_follow *follow, unsigned long quiet_ms)
{
    return follow != NULL && follow->pending && quiet_ms >= OC_DEVICE_NAME_RELOGIN_QUIET_MS;
}

const char *oc_device_name_follow_begin(oc_device_name_follow *follow)
{
    if (follow == NULL) return OC_DEVICE_NAME_NODE_DEFAULT;
    strcpy(follow->session, follow->wanted);
    follow->pending = 0;
    return follow->session;
}
