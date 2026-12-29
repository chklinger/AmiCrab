#ifndef OPENCLAW_OC_JSON_H
#define OPENCLAW_OC_JSON_H

#include <stddef.h>

typedef enum oc_json_result {
    OC_JSON_OK = 0,
    OC_JSON_INVALID = 1,
    OC_JSON_TOO_MANY_TOKENS = 2,
    OC_JSON_TOO_DEEP = 3,
    OC_JSON_BUFFER_TOO_SMALL = 4,
    OC_JSON_NOT_FOUND = 5,
    OC_JSON_WRONG_TYPE = 6,
    OC_JSON_NUMBER_RANGE = 7
} oc_json_result;

typedef enum oc_json_type {
    OC_JSON_UNDEFINED = 0,
    OC_JSON_OBJECT = 1,
    OC_JSON_ARRAY = 2,
    OC_JSON_STRING = 3,
    OC_JSON_PRIMITIVE = 4
} oc_json_type;

typedef struct oc_json_token {
    oc_json_type type;
    int start;
    int end;
    int parent;
    unsigned int children;
} oc_json_token;

oc_json_result oc_json_parse(
    const char *json,
    size_t length,
    oc_json_token *tokens,
    unsigned int capacity,
    unsigned int max_depth,
    unsigned int *token_count);

int oc_json_token_equals(
    const char *json,
    const oc_json_token *token,
    const char *text);

oc_json_result oc_json_object_get(
    const char *json,
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int object_index,
    const char *key,
    unsigned int *value_index);

oc_json_result oc_json_array_get(
    const oc_json_token *tokens,
    unsigned int token_count,
    unsigned int array_index,
    unsigned int element_index,
    unsigned int *value_index);

/* Whole string or OC_JSON_BUFFER_TOO_SMALL; a decoded U+0000 (\u0000),
 * which a C string cannot carry, is OC_JSON_INVALID. Output is empty on
 * either failure. */
oc_json_result oc_json_copy_string(
    const char *json,
    const oc_json_token *token,
    char *output,
    size_t output_capacity);

/*
 * Copies the longest decoded prefix that fits (never splitting a UTF-8
 * sequence) and reports *truncated. \\u escapes, including surrogate pairs,
 * decode to UTF-8; a lone surrogate becomes U+FFFD.
 */
oc_json_result oc_json_copy_string_prefix(
    const char *json,
    const oc_json_token *token,
    char *output,
    size_t output_capacity,
    int *truncated);

/*
 * Token-free member lookup for messages too large to tokenize. object/length
 * must span exactly one JSON object; the whole object is validated (strings,
 * primitives, separators, nesting up to max_depth) without storing tokens.
 * On success, value and value_length span the member's value, which callers then
 * parse with oc_json_parse. A duplicate key is OC_JSON_INVALID.
 */
oc_json_result oc_json_find_member(
    const char *object,
    size_t length,
    const char *key,
    unsigned int max_depth,
    const char **value,
    size_t *value_length);

oc_json_result oc_json_get_ulong(
    const char *json,
    const oc_json_token *token,
    unsigned long *value);

#endif
