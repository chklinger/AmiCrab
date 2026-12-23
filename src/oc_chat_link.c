#include <string.h>

#include "openclaw/oc_chat_link.h"

void oc_chat_link_init(oc_chat_link *link)
{
    if (link == NULL) return;
    memset(link, 0, sizeof(*link));
    link->next_request = 2UL;
}

void oc_chat_link_authenticated(oc_chat_link *link, unsigned long now)
{
    if (link == NULL) return;
    link->up = 1;
    link->broken = 0;
    link->refused = 0;
    link->failures = 0UL;
    link->retry_at = 0UL;
    /* "1" was the connect request of this connection. */
    link->next_request = 2UL;
    link->authentications++;
    link->quiet_since = now;
    link->probing = 0;
    link->subscribed_key[0] = '\0';
}

void oc_chat_link_connect_failed(oc_chat_link *link, unsigned long now, int refused)
{
    unsigned long backoff;
    if (link == NULL) return;
    link->up = 0;
    link->broken = 0;
    link->subscribed_key[0] = '\0';
    link->failures++;
    backoff = link->failures * OC_CHAT_LINK_RETRY_STEP_S;
    if (backoff > OC_CHAT_LINK_RETRY_MAX_S) backoff = OC_CHAT_LINK_RETRY_MAX_S;
    link->retry_at = now + backoff;
    if (refused) link->refused = 1;
}

void oc_chat_link_closed(oc_chat_link *link, unsigned long now)
{
    if (link == NULL) return;
    if (link->up) link->drops++;
    link->up = 0;
    link->broken = 0;
    link->probing = 0;
    link->subscribed_key[0] = '\0';
    /* A dropped link is tried again after one step, never in a tight loop;
     * failing reconnects then back off further. */
    if (link->retry_at < now + OC_CHAT_LINK_RETRY_STEP_S)
        link->retry_at = now + OC_CHAT_LINK_RETRY_STEP_S;
}

void oc_chat_link_mark_broken(oc_chat_link *link)
{
    if (link == NULL || !link->up) return;
    link->broken = 1;
}

void oc_chat_link_command(oc_chat_link *link)
{
    if (link == NULL) return;
    link->refused = 0;
}

int oc_chat_link_usable(const oc_chat_link *link)
{
    return link != NULL && link->up && !link->broken;
}

int oc_chat_link_background_due(const oc_chat_link *link, unsigned long now)
{
    if (link == NULL || link->up || link->refused) return 0;
    return now >= link->retry_at;
}

int oc_chat_link_take_id(oc_chat_link *link, char *output, size_t capacity)
{
    char digits[12];
    unsigned long value;
    size_t used;
    size_t i;
    if (link == NULL || output == NULL || capacity == 0U) return 0;
    value = link->next_request;
    used = 0U;
    do {
        digits[used++] = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL && used < sizeof(digits));
    if (used + 1U > capacity) {
        output[0] = '\0';
        return 0;
    }
    for (i = 0U; i < used; i++) output[i] = digits[used - 1U - i];
    output[used] = '\0';
    link->next_request++;
    /* Never wrap back to "1", the connect id. */
    if (link->next_request < 2UL) link->next_request = 2UL;
    link->requests++;
    return 1;
}

void oc_chat_link_traffic(oc_chat_link *link, unsigned long now)
{
    if (link == NULL) return;
    link->quiet_since = now;
    link->probing = 0;
}

oc_chat_link_keepalive oc_chat_link_idle(oc_chat_link *link, unsigned long now)
{
    if (link == NULL || !link->up) return OC_CHAT_LINK_KEEP;
    /* A clock step backwards restarts the quiet period. */
    if (now < link->quiet_since) link->quiet_since = now;
    if (now - link->quiet_since <= OC_CHAT_LINK_KEEPALIVE_S) return OC_CHAT_LINK_KEEP;
    if (link->probing) return OC_CHAT_LINK_DEAD;
    link->probing = 1;
    link->quiet_since = now;
    return OC_CHAT_LINK_PING;
}

int oc_chat_link_needs_probe(const oc_chat_link *link, unsigned long now)
{
    if (link == NULL || !link->up) return 0;
    if (now < link->quiet_since) return 1;
    return now - link->quiet_since >= OC_CHAT_LINK_PROBE_AFTER_S;
}

int oc_chat_send_may_retry(oc_chat_send_phase phase)
{
    return phase == OC_CHAT_SEND_UNSENT;
}

oc_chat_link_subscription oc_chat_link_subscription_for(
    const oc_chat_link *link,
    int live_updates,
    const char *session_key)
{
    if (link == NULL || !link->up) return OC_CHAT_LINK_SUBSCRIBED;
    if (!live_updates || session_key == NULL || session_key[0] == '\0')
        return link->subscribed_key[0] != '\0' ? OC_CHAT_LINK_UNSUBSCRIBE : OC_CHAT_LINK_SUBSCRIBED;
    if (link->subscribed_key[0] == '\0') return OC_CHAT_LINK_SUBSCRIBE;
    if (strcmp(link->subscribed_key, session_key) == 0) return OC_CHAT_LINK_SUBSCRIBED;
    return OC_CHAT_LINK_SWITCH;
}

void oc_chat_link_subscribed(oc_chat_link *link, const char *session_key)
{
    size_t length;
    if (link == NULL || session_key == NULL) return;
    length = strlen(session_key);
    if (length >= sizeof(link->subscribed_key)) length = sizeof(link->subscribed_key) - 1U;
    memcpy(link->subscribed_key, session_key, length);
    link->subscribed_key[length] = '\0';
}

void oc_chat_link_unsubscribed(oc_chat_link *link)
{
    if (link == NULL) return;
    link->subscribed_key[0] = '\0';
}
