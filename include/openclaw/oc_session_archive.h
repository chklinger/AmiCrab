#ifndef OPENCLAW_OC_SESSION_ARCHIVE_H
#define OPENCLAW_OC_SESSION_ARCHIVE_H

#include "openclaw/oc_chat.h"

/*
 * Sidebar archive (-) and restore (context menu "Wiederherstellen"),
 * decided on the roster row the user targeted, before anything is sent.
 *
 * Gateway contract (OpenClaw 2026.12.14, verified against its bundled
 * validator and sessions.patch handler): sessions.patch archived:true/false
 * changes exactly the named session. It never deletes, never cascades to
 * children, refuses an agent's main session, and refuses a session with
 * running/queued work ("still active"). expectedSessionId,
 * expectedLifecycleRevision and expectedArchived make it refuse a session
 * that was reset, replaced, or already changed since the list was read.
 *
 * The client refuses earlier, with a reason, where the Gateway would refuse
 * or where the result would surprise the user:
 * - the reserved main session (also isMain, "global", "unknown");
 * - a chat with running/queued work or local messages still in flight;
 * - a row without sessionId (an older Gateway cannot name the incarnation;
 *   nothing is sent rather than patching blind);
 * - archiving a chat that still has active child chats (listed by the
 *   Gateway as childSessions, or loaded rows naming it as parent, also
 *   through a subagent run): archiving only the parent would hide its
 *   active children in the tree without archiving them, and archiving them
 *   too would change chats the user did not target;
 * - restoring a chat whose parent is archived as well (it would come back
 *   hidden under an archived parent).
 */

typedef enum oc_session_archive_verdict {
    OC_SESSION_ARCHIVE_OK = 0,
    OC_SESSION_ARCHIVE_NOT_FOUND = 1,
    OC_SESSION_ARCHIVE_PROTECTED = 2,
    OC_SESSION_ARCHIVE_ACTIVE = 3,
    OC_SESSION_ARCHIVE_NO_IDENTITY = 4,
    OC_SESSION_ARCHIVE_HAS_CHILDREN = 5,
    OC_SESSION_ARCHIVE_WRONG_STATE = 6,
    OC_SESSION_ARCHIVE_PARENT_ARCHIVED = 7
} oc_session_archive_verdict;

/* The exact target, copied from the roster row at the moment of the action. */
typedef struct oc_session_archive_target {
    char key[OC_CHAT_SESSION_CAPACITY];
    char session_id[OC_CHAT_SESSION_ID_CAPACITY];
    char lifecycle[OC_CHAT_SESSION_ID_CAPACITY];
    /* 1 archive, 0 restore. */
    int archive;
    /* HAS_CHILDREN: active child chats found (Gateway list + loaded rows). */
    unsigned int children;
} oc_session_archive_target;

/*
 * entries/count: the roster of the view the action happens in (active for
 * archive, archived for restore). pending: the window still has messages of
 * this chat in flight. target is filled for OK (and children for
 * HAS_CHILDREN); it is cleared otherwise.
 */
oc_session_archive_verdict oc_session_archive_prepare(
    const oc_chat_session_entry *entries,
    unsigned int count,
    const char *key,
    int archive,
    int pending,
    oc_session_archive_target *target);

/* German status text for a refusal (ASCII); "" for OK. */
const char *oc_session_archive_message(oc_session_archive_verdict verdict, int archive);

#endif
