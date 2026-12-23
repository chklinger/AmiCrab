#ifndef OPENCLAW_OC_NODE_STATUS_AMIGA_H
#define OPENCLAW_OC_NODE_STATUS_AMIGA_H

#include "openclaw/oc_node_status.h"

/*
 * Exec IPC for the node's local status.
 *
 * The node's main process allocates one MEMF_PUBLIC structure that begins
 * with a named public MsgPort ("OpenClawNode.status", PA_IGNORE: it never
 * receives messages) and adds it with AddPort. The node alone writes the
 * snapshot, always inside Forbid(); it removes and frees the structure
 * before its process ends, so the status cannot outlive the node.
 *
 * A reader copies the snapshot inside Forbid() and accepts it only when the
 * magic, version, and size match and the recorded owner is the task that
 * currently carries the node's process name. A node process without a
 * valid structure (an older node, or one still setting up) reads as
 * UNKNOWN; no node process reads as ABSENT. Nothing is ever sent to the
 * node through this port, and nothing here talks to the Gateway.
 */

#define OC_NODE_STATUS_PORT_NAME "OpenClawNode.status"
#define OC_NODE_PROCESS_NAME "OpenClaw Node"

typedef struct oc_node_status_port oc_node_status_port;

/* Node side. NULL when memory is short or another structure is published. */
oc_node_status_port *oc_node_status_publish(
    const char *host,
    unsigned int port,
    int secure,
    const char *version);
void oc_node_status_set(oc_node_status_port *status, oc_node_state state, oc_node_end_reason end);
/* hello-ok accepted: ONLINE and one more authenticated session. */
void oc_node_status_online(oc_node_status_port *status);
void oc_node_status_withdraw(oc_node_status_port *status);

/* Window side. */
void oc_node_status_read(oc_node_status_snapshot *snapshot);

#endif
