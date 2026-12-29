#ifndef OC_TESTS_NODE_RUN_ENVELOPE_H
#define OC_TESTS_NODE_RUN_ENVELOPE_H

#include "openclaw/oc_node_invoke.h"

/*
 * Envelope timeoutMs (the Gateway's wait) used by the native lifecycle
 * test (tests/test_node_platform_amiga.c) for system.run requests (#14).
 *
 * Since the bounded system.run (#14 M1) a run must end, be broken and
 * answered OC_NI_RUN_REPLY_MARGIN_MS before the envelope expires;
 * oc_ni_begin refuses an envelope below margin + OC_NI_RUN_TIMEOUT_MIN_MS.
 * The 5000 ms the harness uses for file commands is below that, so every
 * approved system.run of the native test was refused before it started
 * ("native lifecycle failed at run-execute"). The host suite never saw it
 * because its requests carry no envelope timeoutMs.
 *
 * The value must leave the longest params timeoutMs the native test
 * sends (5000 ms) unchanged, so the bounded-timeout checks stay as strict
 * as before. test_node_invoke replays the native requests with it.
 */
#define OC_TEST_NATIVE_FILE_ENVELOPE_MS 5000UL
#define OC_TEST_NATIVE_RUN_PARAMS_MAX_MS 5000UL
#define OC_TEST_NATIVE_RUN_ENVELOPE_MS \
    (OC_NI_RUN_REPLY_MARGIN_MS + OC_TEST_NATIVE_RUN_PARAMS_MAX_MS + 5000UL)

typedef char oc_test_native_run_envelope_fits[
    (OC_TEST_NATIVE_RUN_ENVELOPE_MS >= OC_NI_RUN_REPLY_MARGIN_MS + OC_TEST_NATIVE_RUN_PARAMS_MAX_MS) ? 1 : -1];

#endif
