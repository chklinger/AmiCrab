#include "openclaw/oc_text.h"

#include <string.h>

/* Catalog text per message ID - 1; NULL keeps the built-in string. */
static const char *overrides[OC_TEXT_COUNT];
static unsigned long installed;

const char *oc_text(unsigned long id)
{
    const char *text;
    if (id == 0UL || id > OC_TEXT_COUNT) return "";
    text = overrides[id - 1UL];
    return text != NULL ? text : oc_text_builtin[id - 1UL];
}

/* Number of %s, or -1 when another conversion follows a percent sign. */
static long placeholder_count(const char *text)
{
    long count;
    count = 0L;
    while (*text != '\0') {
        if (*text == '%') {
            if (text[1] == 's') count++;
            else if (text[1] != '%') return -1L;
            text += 2;
            continue;
        }
        text++;
    }
    return count;
}

int oc_text_compatible(const char *candidate, const char *builtin)
{
    long wanted;
    if (candidate == NULL || builtin == NULL || candidate[0] == '\0') return 0;
    wanted = placeholder_count(builtin);
    return wanted >= 0L && placeholder_count(candidate) == wanted;
}

unsigned long oc_text_install(oc_text_lookup lookup, void *context)
{
    unsigned long id;
    oc_text_reset();
    if (lookup == NULL) return 0UL;
    for (id = 1UL; id <= OC_TEXT_COUNT; id++) {
        const char *candidate;
        candidate = lookup(context, id);
        if (candidate != NULL && candidate != oc_text_builtin[id - 1UL] &&
            oc_text_compatible(candidate, oc_text_builtin[id - 1UL])) {
            overrides[id - 1UL] = candidate;
            installed++;
        }
    }
    return installed;
}

void oc_text_reset(void)
{
    unsigned long i;
    for (i = 0UL; i < OC_TEXT_COUNT; i++) overrides[i] = NULL;
    installed = 0UL;
}

unsigned long oc_text_installed(void)
{
    return installed;
}

size_t oc_text_fill(char *output, size_t capacity, const char *template_text,
    const char *const *arguments, unsigned int count)
{
    size_t used;
    unsigned int next;
    if (output == NULL || capacity == 0U) return 0U;
    used = 0U;
    next = 0U;
    output[0] = '\0';
    if (template_text == NULL) return 0U;
    while (*template_text != '\0' && used + 1U < capacity) {
        if (template_text[0] == '%' && template_text[1] == 's') {
            const char *argument;
            argument = next < count && arguments != NULL ? arguments[next] : NULL;
            next++;
            if (argument == NULL) argument = "";
            while (*argument != '\0' && used + 1U < capacity) output[used++] = *argument++;
            template_text += 2;
            continue;
        }
        if (template_text[0] == '%' && template_text[1] == '%') template_text++;
        output[used++] = *template_text++;
    }
    output[used] = '\0';
    return used;
}

const char *oc_text_format(char *output, size_t capacity, unsigned long id,
    const char *first, const char *second)
{
    const char *arguments[2];
    arguments[0] = first;
    arguments[1] = second;
    (void)oc_text_fill(output, capacity, oc_text(id), arguments, 2U);
    return output;
}

const char *oc_text_number(char *buffer, unsigned long value)
{
    char digits[12];
    size_t used;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && used < sizeof(digits));
    {
        size_t i;
        for (i = 0U; i < used; i++) buffer[i] = digits[used - 1U - i];
        buffer[used] = '\0';
    }
    return buffer;
}

size_t oc_text_latin1_to_utf8(char *output, size_t capacity, const char *input)
{
    size_t used;
    if (output == NULL || capacity == 0U) return 0U;
    used = 0U;
    if (input != NULL) {
        while (*input != '\0') {
            unsigned char ch;
            ch = (unsigned char)*input++;
            if (ch < 0x80U) {
                if (used + 1U >= capacity) break;
                output[used++] = (char)ch;
            } else {
                if (used + 2U >= capacity) break;
                output[used++] = (char)(0xC0U | (ch >> 6));
                output[used++] = (char)(0x80U | (ch & 0x3FU));
            }
        }
    }
    output[used] = '\0';
    return used;
}

const char *oc_text_utf8(char *output, size_t capacity, unsigned long id)
{
    (void)oc_text_latin1_to_utf8(output, capacity, oc_text(id));
    return output;
}
