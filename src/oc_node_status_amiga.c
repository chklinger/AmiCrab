#include <string.h>

#include <exec/memory.h>
#include <exec/nodes.h>
#include <exec/ports.h>
#include <exec/tasks.h>
#include <proto/exec.h>
#include <clib/alib_protos.h>

#include "openclaw/oc_node_status_amiga.h"

#define NODE_STATUS_MAGIC 0x4F434E53UL /* "OCNS" */
#define NODE_STATUS_VERSION 1U

struct oc_node_status_port {
    struct MsgPort port;
    ULONG magic;
    UWORD version;
    UWORD size;
    struct Task *owner;
    oc_node_status_snapshot data;
    char name[24];
};

static void copy_bounded(char *output, size_t capacity, const char *text)
{
    size_t length;
    if (text == NULL) text = "";
    length = strlen(text);
    if (length >= capacity) length = capacity - 1U;
    memcpy(output, text, length);
    output[length] = '\0';
}

oc_node_status_port *oc_node_status_publish(
    const char *host,
    unsigned int port,
    int secure,
    const char *version)
{
    oc_node_status_port *status;
    status = (oc_node_status_port *)AllocMem((ULONG)sizeof(*status), MEMF_PUBLIC | MEMF_CLEAR);
    if (status == NULL) return NULL;
    copy_bounded(status->name, sizeof(status->name), OC_NODE_STATUS_PORT_NAME);
    status->port.mp_Node.ln_Type = NT_MSGPORT;
    status->port.mp_Node.ln_Pri = 0;
    status->port.mp_Node.ln_Name = status->name;
    status->port.mp_Flags = PA_IGNORE;
    status->port.mp_SigTask = NULL;
    NewList(&status->port.mp_MsgList);
    status->magic = NODE_STATUS_MAGIC;
    status->version = (UWORD)NODE_STATUS_VERSION;
    status->size = (UWORD)sizeof(*status);
    status->owner = FindTask(NULL);
    status->data.state = OC_NODE_STATE_STARTING;
    status->data.last_end = OC_NODE_END_NONE;
    status->data.generation = 1UL;
    copy_bounded(status->data.host, sizeof(status->data.host), host);
    status->data.port = port;
    status->data.secure = secure != 0;
    copy_bounded(status->data.version, sizeof(status->data.version), version);
    Forbid();
    /* Never touch a structure someone else published (a second node started
     * by hand, or the leftover of a crashed one): readers then see a node
     * without valid status, which is never shown as connected. */
    if (FindPort((CONST_STRPTR)OC_NODE_STATUS_PORT_NAME) != NULL) {
        Permit();
        FreeMem(status, (ULONG)sizeof(*status));
        return NULL;
    }
    AddPort(&status->port);
    Permit();
    return status;
}

void oc_node_status_set(oc_node_status_port *status, oc_node_state state, oc_node_end_reason end)
{
    if (status == NULL) return;
    Forbid();
    status->data.state = state;
    if (end != OC_NODE_END_NONE || state == OC_NODE_STATE_ONLINE) status->data.last_end = end;
    status->data.generation++;
    Permit();
}

void oc_node_status_online(oc_node_status_port *status)
{
    if (status == NULL) return;
    Forbid();
    status->data.state = OC_NODE_STATE_ONLINE;
    status->data.last_end = OC_NODE_END_NONE;
    status->data.sessions++;
    status->data.generation++;
    Permit();
}

void oc_node_status_withdraw(oc_node_status_port *status)
{
    if (status == NULL) return;
    Forbid();
    status->magic = 0UL;
    RemPort(&status->port);
    Permit();
    FreeMem(status, (ULONG)sizeof(*status));
}

void oc_node_status_read(oc_node_status_snapshot *snapshot)
{
    oc_node_status_port *status;
    struct Task *task;
    if (snapshot == NULL) return;
    oc_node_snapshot_absent(snapshot);
    Forbid();
    task = FindTask((CONST_STRPTR)OC_NODE_PROCESS_NAME);
    if (task != NULL) {
        status = (oc_node_status_port *)FindPort((CONST_STRPTR)OC_NODE_STATUS_PORT_NAME);
        if (status != NULL && status->magic == NODE_STATUS_MAGIC &&
            status->version == (UWORD)NODE_STATUS_VERSION &&
            status->size == (UWORD)sizeof(*status) && status->owner == task) {
            memcpy(snapshot, &status->data, sizeof(*snapshot));
            snapshot->host[sizeof(snapshot->host) - 1U] = '\0';
            snapshot->version[sizeof(snapshot->version) - 1U] = '\0';
        } else {
            snapshot->state = OC_NODE_STATE_UNKNOWN;
        }
    }
    Permit();
}
