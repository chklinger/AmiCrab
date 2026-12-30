#include <string.h>

#include "openclaw/oc_pairing.h"

static void wipe_bytes(void *data, size_t length)
{
    volatile unsigned char *bytes = (volatile unsigned char *)data;
    size_t i;
    for (i = 0U; i < length; i++) bytes[i] = 0U;
}

/* Equal strings, without stopping at the first difference. */
static int same_token(const char *a, const char *b)
{
    size_t length_a;
    size_t i;
    unsigned int difference;
    length_a = strlen(a);
    if (length_a != strlen(b)) return 0;
    difference = 0U;
    for (i = 0U; i < length_a; i++) difference |= (unsigned int)(a[i] ^ b[i]);
    return difference == 0U;
}

void oc_pairing_init(oc_pairing *pairing)
{
    if (pairing != NULL) wipe_bytes(pairing, sizeof(*pairing));
}

void oc_pairing_wipe(oc_pairing *pairing)
{
    if (pairing == NULL) return;
    wipe_bytes(pairing->token, sizeof(pairing->token));
    oc_credstore_snapshot_wipe(&pairing->record);
    pairing->active = 0;
    pairing->allow_legacy = 0;
}

/* --- start ------------------------------------------------------------------ */

typedef struct start_step {
    oc_pairing *pairing;
    oc_credential *credential;
    oc_pairing_result result;
} start_step;

/* Under the token lock: the record as it is now, and the token for it. */
static int start_locked(void *user, const char *token, oc_token_match match)
{
    start_step *step;
    oc_pairing *pairing;
    oc_credstore_pairing rule;
    step = (start_step *)user;
    pairing = step->pairing;
    pairing->loaded = oc_credstore_load_for(pairing->credential_path, pairing->gateway_id,
        pairing->transport, step->credential);
    rule = oc_credstore_pairing_for(pairing->loaded);
    if (rule == OC_CREDSTORE_USE_RECORD) {
        step->result = OC_PAIRING_RECORD;
        return OC_TOKEN_STEP_KEEP;
    }
    oc_credential_wipe(step->credential);
    if (rule == OC_CREDSTORE_REFUSE) {
        step->result = OC_PAIRING_DAMAGED;
        return OC_TOKEN_STEP_KEEP;
    }
    /* Another address, transport, pin or an earlier version's record: only
     * a token bound to exactly this connection (an unbound one predates
     * the change). No record at all: also the installer's unbound one. */
    if (match == OC_TOKEN_NONE ||
        (match == OC_TOKEN_LEGACY && rule != OC_CREDSTORE_PEND_ANY)) {
        step->result = OC_PAIRING_NO_TOKEN;
        return OC_TOKEN_STEP_KEEP;
    }
    if (oc_credential_set(step->credential, pairing->gateway_id, token,
            OC_CREDSTORE_TOKEN_BOOTSTRAP) != OC_CREDSTORE_OK ||
        oc_credential_set_transport(step->credential, pairing->transport) != OC_CREDSTORE_OK ||
        strlen(token) >= sizeof(pairing->token)) {
        oc_credential_wipe(step->credential);
        step->result = OC_PAIRING_TOKEN_INVALID;
        return OC_TOKEN_STEP_KEEP;
    }
    strcpy(pairing->token, token);
    oc_credstore_snapshot_take(pairing->credential_path, &pairing->record);
    pairing->allow_legacy = rule == OC_CREDSTORE_PEND_ANY;
    pairing->active = 1;
    step->result = OC_PAIRING_PENDING;
    return OC_TOKEN_STEP_KEEP;
}

/* With the remembered arguments. */
static oc_pairing_result choose(oc_pairing *pairing, oc_credential *credential)
{
    start_step step;
    oc_credstore_pairing rule;
    oc_token_store_result held;
    oc_pairing_wipe(pairing);
    memset(credential, 0, sizeof(*credential));
    /* A usable record needs no token file (whatever state that is in). */
    pairing->loaded = oc_credstore_load_for(pairing->credential_path, pairing->gateway_id,
        pairing->transport, credential);
    rule = oc_credstore_pairing_for(pairing->loaded);
    if (rule == OC_CREDSTORE_USE_RECORD) return OC_PAIRING_RECORD;
    oc_credential_wipe(credential);
    if (rule == OC_CREDSTORE_REFUSE) return OC_PAIRING_DAMAGED;
    step.pairing = pairing;
    step.credential = credential;
    step.result = OC_PAIRING_BUSY;
    held = oc_token_store_hold(&pairing->ops, pairing->token_path, pairing->binding, 1, 0,
        start_locked, &step);
    if (held != OC_TOKEN_STORE_OK) {
        /* The lock or the file: nothing chosen. */
        oc_pairing_wipe(pairing);
        oc_credential_wipe(credential);
        return held == OC_TOKEN_STORE_BUSY || held == OC_TOKEN_STORE_IO_ERROR
            ? OC_PAIRING_BUSY : OC_PAIRING_NO_TOKEN;
    }
    if (step.result != OC_PAIRING_PENDING) oc_pairing_wipe(pairing);
    return step.result;
}

oc_pairing_result oc_pairing_start(oc_pairing *pairing, const oc_token_store_ops *ops,
    const char *token_path, const char *credential_path, const char *gateway_id,
    const char *transport, const char *binding, oc_credential *credential)
{
    if (pairing == NULL || credential == NULL) return OC_PAIRING_INVALID;
    oc_pairing_init(pairing);
    memset(credential, 0, sizeof(*credential));
    if (ops == NULL || token_path == NULL || credential_path == NULL || gateway_id == NULL ||
        !oc_credstore_transport_valid(transport) || !oc_token_binding_valid(binding) ||
        strlen(binding) >= sizeof(pairing->binding))
        return OC_PAIRING_INVALID;
    pairing->ops = *ops;
    pairing->token_path = token_path;
    pairing->credential_path = credential_path;
    pairing->gateway_id = gateway_id;
    strcpy(pairing->transport, transport);
    strcpy(pairing->binding, binding);
    return choose(pairing, credential);
}

/* --- refresh and finish ------------------------------------------------------ */

typedef struct finish_step {
    oc_pairing *pairing;
    const char *device_token;
    oc_pairing_result result;
    /* refresh only checks. */
    int install;
    /* refresh: filled with the pending token once it is confirmed (#129). */
    oc_credential *credential;
} finish_step;

/* The token chosen is still the one pending for this connection, and the
 * record file is as it was then. */
static int still_pending(const oc_pairing *pairing, const char *token, oc_token_match match)
{
    if (match == OC_TOKEN_NONE || (match == OC_TOKEN_LEGACY && !pairing->allow_legacy))
        return 0;
    return same_token(token, pairing->token) &&
        oc_credstore_snapshot_same(pairing->credential_path, &pairing->record);
}

static int finish_locked(void *user, const char *token, oc_token_match match)
{
    finish_step *step;
    oc_pairing *pairing;
    oc_credential credential;
    oc_credstore_result installed;
    int ok;
    step = (finish_step *)user;
    pairing = step->pairing;
    if (!still_pending(pairing, token, match)) {
        step->result = OC_PAIRING_STALE;
        return OC_TOKEN_STEP_KEEP;
    }
    if (!step->install) {
        /* #129: the caller's credential may be a fresh, zeroed one (each
         * OpenClawNode handshake has its own): it gets the confirmed
         * token, under the lock, exactly as start gave it. */
        if (oc_credential_set(step->credential, pairing->gateway_id, pairing->token,
                OC_CREDSTORE_TOKEN_BOOTSTRAP) != OC_CREDSTORE_OK ||
            oc_credential_set_transport(step->credential, pairing->transport) !=
                OC_CREDSTORE_OK) {
            oc_credential_wipe(step->credential);
            step->result = OC_PAIRING_TOKEN_INVALID;
            return OC_TOKEN_STEP_KEEP;
        }
        step->result = OC_PAIRING_PENDING;
        return OC_TOKEN_STEP_KEEP;
    }
    /* Validated like every record: a device token that does not fit is
     * refused, never cut. */
    ok = oc_credential_set(&credential, pairing->gateway_id,
             step->device_token != NULL ? step->device_token : pairing->token,
             step->device_token != NULL ? OC_CREDSTORE_TOKEN_DEVICE
                                        : OC_CREDSTORE_TOKEN_BOOTSTRAP) == OC_CREDSTORE_OK &&
        oc_credential_set_transport(&credential, pairing->transport) == OC_CREDSTORE_OK;
    if (!ok) {
        oc_credential_wipe(&credential);
        step->result = OC_PAIRING_TOKEN_INVALID;
        return OC_TOKEN_STEP_KEEP;
    }
    installed = oc_credstore_install_if(pairing->credential_path, &credential, &pairing->record);
    oc_credential_wipe(&credential);
    if (installed == OC_CREDSTORE_STATE_INVALID) {
        step->result = OC_PAIRING_STALE;
        return OC_TOKEN_STEP_KEEP;
    }
    if (installed != OC_CREDSTORE_OK) {
        step->result = OC_PAIRING_SAVE_FAILED;
        return OC_TOKEN_STEP_KEEP;
    }
    step->result = OC_PAIRING_INSTALLED;
    /* Spent once a device token stands in for it; without one the record
     * holds the start token itself, which stays usable. */
    return step->device_token != NULL ? OC_TOKEN_STEP_CONSUME : OC_TOKEN_STEP_KEEP;
}

oc_pairing_result oc_pairing_refresh(oc_pairing *pairing, oc_credential *credential)
{
    finish_step step;
    oc_token_store_result held;
    if (pairing == NULL || credential == NULL || pairing->token_path == NULL)
        return OC_PAIRING_INVALID;
    if (!pairing->active) return choose(pairing, credential);
    step.pairing = pairing;
    step.device_token = NULL;
    step.result = OC_PAIRING_BUSY;
    step.install = 0;
    step.credential = credential;
    held = oc_token_store_hold(&pairing->ops, pairing->token_path, pairing->binding,
        pairing->allow_legacy, 0, finish_locked, &step);
    if (held != OC_TOKEN_STORE_OK) {
        /* Unknown whether it is still pending: not sent now, and the
         * pending token stays for the next try. */
        oc_credential_wipe(credential);
        return OC_PAIRING_BUSY;
    }
    if (step.result == OC_PAIRING_PENDING) return OC_PAIRING_PENDING;
    if (step.result == OC_PAIRING_TOKEN_INVALID) {
        /* Cannot happen for a token start accepted; never sent. */
        oc_pairing_wipe(pairing);
        return OC_PAIRING_TOKEN_INVALID;
    }
    return choose(pairing, credential);
}

oc_pairing_result oc_pairing_finish(oc_pairing *pairing, const char *device_token)
{
    finish_step step;
    oc_token_store_result held;
    if (pairing == NULL) return OC_PAIRING_INVALID;
    if (!pairing->active) return OC_PAIRING_STALE;
    pairing->consume_failed = 0;
    step.pairing = pairing;
    step.device_token = device_token;
    step.result = OC_PAIRING_BUSY;
    step.install = 1;
    step.credential = NULL;
    held = oc_token_store_hold(&pairing->ops, pairing->token_path, pairing->binding,
        pairing->allow_legacy, 1, finish_locked, &step);
    if (step.result == OC_PAIRING_INSTALLED && held != OC_TOKEN_STORE_OK)
        pairing->consume_failed = 1;
    else if (held != OC_TOKEN_STORE_OK)
        step.result = OC_PAIRING_BUSY;
    oc_pairing_wipe(pairing);
    return step.result;
}
