#ifndef OPENCLAW_OC_CHAT_ATTACH_H
#define OPENCLAW_OC_CHAT_ATTACH_H

#include <stddef.h>

#include "openclaw/oc_chat_outbox.h"

/*
 * Attachments of chat messages: screenshots (0.9.27; several per message
 * since 0.9.32) and files (0.9.35, dropped on the window or chosen in the
 * file requester). Who owns each attachment's bytes from the review or the
 * file read until its message was written, and the bytes of a chat.send
 * request that carries them. A message holds up to
 * OC_CHAT_ATTACH_PER_MESSAGE attachments of either kind, mixed, in the
 * order they were attached. The word "picture" below means any attachment;
 * only a screenshot has a size in pixels and a preview.
 * Platform-free and host-tested (tests/test_chat_attach.c).
 *
 * Ownership. A picture lives only in memory, in exactly one place:
 *
 *   DRAFT   attached to one chat's unsent message. A chat's draft holds
 *           up to OC_CHAT_ATTACH_PER_MESSAGE pictures in the order they
 *           were attached (by id); a new picture is appended, never
 *           replaces one, and a full draft refuses it (the draft stays
 *           exactly as it was). Each draft picture can be removed on its
 *           own. A draft is shown and sent only while that chat is open;
 *           another chat never sees it.
 *   QUEUED  Senden moved the whole draft into that chat's outbox message:
 *           every picture of it carries the message's group (never 0,
 *           never reused while the table lives), and
 *           oc_chat_outbox_entry.attachment names the group. The worker
 *           reads the bytes while the message is SENDING.
 *
 * A QUEUED group is freed by oc_chat_attach_sync as soon as no outbox
 * message can still write it: its message was written (acknowledged,
 * refused, or uncertain; a written message is never written again),
 * cancelled, or discarded. A message that could not be written at all
 * keeps its pictures for the retry. The table itself never writes to disk;
 * since #122 the window saves the pictures of unsent messages at exit
 * (src/oc_chat_unsent.c) and gives them back with oc_chat_attach_restore.
 *
 * Every bound is fixed; the table itself allocates nothing. The bytes
 * come from the caller (the capture) and go back through `release`.
 */

/* Pictures of one message (one chat's draft, one outbox message). */
#define OC_CHAT_ATTACH_PER_MESSAGE 4U
/* Pictures in drafts and unsent messages together: a full draft and a
 * full message on its way, or several chats' drafts. */
#define OC_CHAT_ATTACH_CAPACITY 8U
/* One PNG; equals the capture's limit (OC_SCREEN_GRAB_PNG_LIMIT). */
#define OC_CHAT_ATTACH_BYTES_MAX (2UL * 1024UL * 1024UL)
/* One file (0.9.35): far below the Gateway's 20 MiB chat attachment
 * default and its 25 MiB frame, small enough for one block of a 68k
 * machine's memory. */
#define OC_CHAT_ATTACH_FILE_BYTES_MAX (4UL * 1024UL * 1024UL)
/* All attachments held at once. */
#define OC_CHAT_ATTACH_TOTAL_MAX (8UL * 1024UL * 1024UL)
/* The name on the wire (UTF-8): a 107-character AmigaOS name as UTF-8. */
#define OC_CHAT_ATTACH_NAME_CAPACITY 224U
/* The name as shown (the Amiga's Latin-1): the file's own name only. */
#define OC_CHAT_ATTACH_LABEL_CAPACITY 112U
#define OC_CHAT_ATTACH_MIME_CAPACITY 48U

typedef enum oc_chat_attach_kind {
    /* A reviewed screenshot: a PNG with its size in pixels. */
    OC_CHAT_ATTACH_PICTURE = 0,
    /* A regular file's bytes, sent as they are (0.9.35). */
    OC_CHAT_ATTACH_FILE = 1
} oc_chat_attach_kind;

typedef enum oc_chat_attach_state {
    OC_CHAT_ATTACH_FREE = 0,
    OC_CHAT_ATTACH_DRAFT = 1,
    OC_CHAT_ATTACH_QUEUED = 2
} oc_chat_attach_state;

typedef enum oc_chat_attach_result {
    OC_CHAT_ATTACH_OK = 0,
    OC_CHAT_ATTACH_INVALID = 1,
    /* Not a PNG, empty, or above OC_CHAT_ATTACH_BYTES_MAX. */
    OC_CHAT_ATTACH_UNSUPPORTED = 2,
    /* OC_CHAT_ATTACH_CAPACITY or OC_CHAT_ATTACH_TOTAL_MAX reached. */
    OC_CHAT_ATTACH_FULL = 3,
    /* The chat's draft holds OC_CHAT_ATTACH_PER_MESSAGE pictures. */
    OC_CHAT_ATTACH_LIMIT = 4,
    /* A file above OC_CHAT_ATTACH_FILE_BYTES_MAX. */
    OC_CHAT_ATTACH_TOO_LARGE = 5,
    /* A file without a byte. */
    OC_CHAT_ATTACH_EMPTY = 6
} oc_chat_attach_result;

/* Gives the bytes back to whoever allocated them. */
typedef void (*oc_chat_attach_release)(void *user, unsigned char *data, size_t length);

typedef struct oc_chat_attach_item {
    oc_chat_attach_state state;
    /* Never 0 and never reused while the table lives; a later picture
     * has a larger id (the order of a draft and of a message). */
    unsigned long id;
    /* QUEUED: the message's group (oc_chat_outbox_entry.attachment). */
    unsigned long group;
    char session_key[OC_CHAT_OUTBOX_KEY_CAPACITY];
    unsigned char *data;
    size_t length;
    /* PICTURE only (0 for a file). */
    unsigned long width;
    unsigned long height;
    oc_chat_attach_kind kind;
    /* The wire's fileName (UTF-8): "amicrab-screenshot-<id>.png", or the
     * file's own name, never a drawer or volume. */
    char name[OC_CHAT_ATTACH_NAME_CAPACITY];
    /* The same name in the Amiga's charset, for the strip and status. */
    char label[OC_CHAT_ATTACH_LABEL_CAPACITY];
    /* "image/png", or the file's type by its name (oc_chat_attach_mime). */
    char mime[OC_CHAT_ATTACH_MIME_CAPACITY];
} oc_chat_attach_item;

typedef struct oc_chat_attach {
    oc_chat_attach_item items[OC_CHAT_ATTACH_CAPACITY];
    /* Ids and groups come from one counter: a group is never an id. */
    unsigned long next_id;
    oc_chat_attach_release release;
    void *release_user;
} oc_chat_attach;

void oc_chat_attach_init(oc_chat_attach *table, oc_chat_attach_release release, void *user);

/*
 * The reviewed picture is appended to session_key's draft. The table owns
 * `data` from this call on in every case: a refused picture is released
 * before returning, and the draft is left exactly as it was.
 */
oc_chat_attach_result oc_chat_attach_adopt(
    oc_chat_attach *table,
    const char *session_key,
    unsigned char *data,
    size_t length,
    unsigned long width,
    unsigned long height,
    unsigned long *id);

/*
 * A file's bytes (0.9.35) are appended to session_key's draft like a
 * screenshot. `name` is the file's own name in the Amiga's charset
 * (oc_chat_attach_label makes it from a path); the wire name and the
 * type follow from it. Ownership as for oc_chat_attach_adopt: refused
 * bytes are released, the draft stays exactly as it was. EMPTY for no
 * bytes, TOO_LARGE above OC_CHAT_ATTACH_FILE_BYTES_MAX.
 */
oc_chat_attach_result oc_chat_attach_adopt_file(
    oc_chat_attach *table,
    const char *session_key,
    unsigned char *data,
    size_t length,
    const char *name,
    unsigned long *id);

/*
 * The shown name of a file from its path or name (Amiga charset): the
 * part after the last ':' or '/' (a path ending in one names the drawer or
 * volume itself: "Work:Drawer/" is "Drawer", "DH0:" is "DH0"), without
 * control characters, at most capacity - 1 bytes; "file" when nothing is
 * left. Never the drawers or volume above it. Returns the length.
 */
size_t oc_chat_attach_label(const char *path, char *output, size_t capacity);

/* The MIME type the Gateway is told for a file of this name (by its
 * extension, case-insensitive), "application/octet-stream" when unknown.
 * The Gateway still looks at the bytes itself. Never an image type for
 * something it cannot show (IFF ILBM is octet-stream). */
const char *oc_chat_attach_mime(const char *name);

/* How many of the chat's draft attachments are files. */
unsigned int oc_chat_attach_draft_files(const oc_chat_attach *table, const char *session_key);

/* Whether one more picture would be taken for session_key now (OK, LIMIT
 * or FULL for a picture of `length` bytes); the capture asks before it
 * spends memory on a picture that could not be attached. */
oc_chat_attach_result oc_chat_attach_room(const oc_chat_attach *table, const char *session_key,
    size_t length);

/*
 * The chat's draft pictures in order (oldest first) into items[0..capacity);
 * returns how many the draft holds. Keys compare like the Gateway's.
 */
unsigned int oc_chat_attach_drafts(const oc_chat_attach *table, const char *session_key,
    const oc_chat_attach_item **items, unsigned int capacity);
/* The chat's first draft picture, or NULL. */
const oc_chat_attach_item *oc_chat_attach_draft(const oc_chat_attach *table, const char *session_key);
/* Removes (frees) one draft picture of the chat; 1 when it was one. */
int oc_chat_attach_remove(oc_chat_attach *table, const char *session_key, unsigned long id);
/* Removes (frees) all of the chat's draft pictures; how many. */
unsigned int oc_chat_attach_remove_draft(oc_chat_attach *table, const char *session_key);

/* Senden: the chat's draft joins a message. Returns the group for
 * oc_chat_outbox_enqueue_with, or 0 when the draft is empty. */
unsigned long oc_chat_attach_commit(oc_chat_attach *table, const char *session_key);
/*
 * The message did not join the outbox, or a never-written message returns
 * to the composer: its pictures are the chat's draft again, in their
 * order and before any picture attached since. 0 (nothing changes) when
 * the draft would then hold more than OC_CHAT_ATTACH_PER_MESSAGE.
 */
int oc_chat_attach_uncommit(oc_chat_attach *table, unsigned long group);

/* Whether oc_chat_attach_uncommit(group) would succeed now (the group
 * exists and the chat's draft has room for all of it); nothing changes. */
int oc_chat_attach_uncommit_fits(const oc_chat_attach *table, unsigned long group);

/*
 * One attachment of a message restored after a restart (#122): the kind,
 * the bytes (the table owns them from oc_chat_attach_restore on, in every
 * case), a picture's size, and a file's shown name (Amiga charset; the
 * wire name and type follow from it as for oc_chat_attach_adopt_file).
 */
typedef struct oc_chat_attach_restored {
    oc_chat_attach_kind kind;
    unsigned char *data;
    size_t length;
    unsigned long width;
    unsigned long height;
    char label[OC_CHAT_ATTACH_LABEL_CAPACITY];
} oc_chat_attach_restored;

/*
 * The attachments of a restored message become one QUEUED group of
 * session_key, in their order, all or none: never merged with a draft or
 * another group. Returns the group (for oc_chat_outbox_restore) or 0 with
 * *result saying why (INVALID, UNSUPPORTED, TOO_LARGE, EMPTY, LIMIT for
 * more than OC_CHAT_ATTACH_PER_MESSAGE, FULL); on 0 every byte was
 * released. count 0 returns 0 with OK.
 */
unsigned long oc_chat_attach_restore(oc_chat_attach *table, const char *session_key,
    oc_chat_attach_restored *items, unsigned int count, oc_chat_attach_result *result);

/* Frees the pictures of a group whatever names it (a restore that could
 * not complete); how many. */
unsigned int oc_chat_attach_drop_group(oc_chat_attach *table, unsigned long group);

/* The pictures of a group in order into items[0..capacity); how many. */
unsigned int oc_chat_attach_group(const oc_chat_attach *table, unsigned long group,
    const oc_chat_attach_item **items, unsigned int capacity);

/* A picture by id (DRAFT or QUEUED), or NULL. */
const oc_chat_attach_item *oc_chat_attach_find(const oc_chat_attach *table, unsigned long id);

/*
 * Frees every QUEUED picture whose group no outbox message in a
 * never-written state (QUEUED, SENDING, HELD) names any more. Call after
 * every change of the outbox; returns how many pictures were freed.
 */
unsigned int oc_chat_attach_sync(oc_chat_attach *table, const oc_chat_outbox *box);

/* The chat is gone (archived): its draft pictures are freed. */
void oc_chat_attach_drop_session(oc_chat_attach *table, const char *session_key);
/* Every draft picture (another Gateway: the chats are others). */
void oc_chat_attach_drop_drafts(oc_chat_attach *table);
/* Everything (exit). */
void oc_chat_attach_clear(oc_chat_attach *table);

unsigned int oc_chat_attach_used(const oc_chat_attach *table);
unsigned long oc_chat_attach_bytes(const oc_chat_attach *table);

/* 1 when the item may go on the wire as it is: a PNG of at most
 * OC_CHAT_ATTACH_BYTES_MAX with a size, or a file of 1 to
 * OC_CHAT_ATTACH_FILE_BYTES_MAX bytes with a name and a type. */
int oc_chat_attach_item_sendable(const oc_chat_attach_item *item);

/* 1 when data starts like a PNG file (signature and IHDR). */
int oc_chat_attach_is_png(const unsigned char *data, size_t length);

/* --- The request on the wire --------------------------------------------- */

/*
 * A chat.send request with pictures is one text with a cut before every
 * picture's base64 content:
 *
 *   text[0..cut[0])          the request up to the first "content":"
 *   base64 of picture 0
 *   text[cut[0]..cut[1])     "},{ ... "content":"  (the next picture's head)
 *   base64 of picture 1
 *   ...
 *   text[cut[n-1]..length)   OC_CHAT_ATTACH_TAIL
 *
 * oc_build_chat_send_pictures (oc_gateway.h) writes the text and the cuts;
 * oc_build_chat_send_attachment_head writes the one-picture head (whose
 * tail is the constant below). The stream yields the whole payload in
 * pieces of any size, so no PNG is ever held a second time: four 2 MiB
 * pictures need no 11 MiB buffer.
 */
#define OC_CHAT_ATTACH_TAIL "\"}]}}"

typedef struct oc_chat_attach_part {
    /* Plain text (base64 0) or the bytes of a picture (base64 1). */
    const unsigned char *bytes;
    size_t length;
    int base64;
} oc_chat_attach_part;

#define OC_CHAT_ATTACH_STREAM_PARTS (2U * OC_CHAT_ATTACH_PER_MESSAGE + 1U)

typedef struct oc_chat_attach_stream {
    oc_chat_attach_part parts[OC_CHAT_ATTACH_STREAM_PARTS];
    unsigned int count;
    /* Payload bytes handed out so far. */
    size_t position;
} oc_chat_attach_stream;

/* One picture: head, its base64, OC_CHAT_ATTACH_TAIL. */
void oc_chat_attach_stream_init(oc_chat_attach_stream *stream, const char *head,
    const unsigned char *data, size_t data_length);
/*
 * Several pictures: text[0..text_length) cut at cuts[0..count) (ascending,
 * each at most text_length) with the pictures data[i] of lengths[i].
 * Returns 0 (and an empty stream) for more than OC_CHAT_ATTACH_PER_MESSAGE
 * pictures or cuts out of order.
 */
int oc_chat_attach_stream_init_many(oc_chat_attach_stream *stream, const char *text,
    size_t text_length, const size_t *cuts, const unsigned char *const *data,
    const size_t *lengths, unsigned int count);
/* Length of the whole payload. */
size_t oc_chat_attach_stream_total(const oc_chat_attach_stream *stream);
/* Copies the next bytes (at most capacity); 0 at the end. The bytes do
 * not depend on how the payload is cut into pieces. */
size_t oc_chat_attach_stream_read(oc_chat_attach_stream *stream, unsigned char *output,
    size_t capacity);

/* --- Files to attach (0.9.35; src/oc_chat_file.c) ----------------------- */

/*
 * Files attached to a chat message (0.9.35): reading one regular file
 * into memory with a fixed bound, and what the status line says after a
 * drop on the window or a choice in the file requester. Platform-free and
 * host-tested (tests/test_chat_file.c); the dos.library calls, the drop
 * and the requester are src/oc_chat_file_amiga.c (oc_chat_thumb_amiga.h).
 *
 * Only regular files are read: a drawer, a volume or a link that is no
 * file is refused before a byte is read. The size is checked before the
 * memory is taken, the bytes are read in bounded pieces, and a file that
 * turns out shorter or longer than it said is refused (it changed while
 * it was read). Nothing is written, nothing stays open. Every result
 * names the file by its own name only, never by its drawer or volume.
 */

/* The most bytes asked of one Read(). */
#define OC_CHAT_FILE_PIECE 32768UL
/* A path from Workbench or the requester (drawer and name). */
#define OC_CHAT_FILE_PATH_CAPACITY 512U
/* Paths taken from one drop or one requester choice. */
#define OC_CHAT_FILE_BATCH 8U

typedef enum oc_chat_file_result {
    OC_CHAT_FILE_OK = 0,
    OC_CHAT_FILE_INVALID = 1,
    OC_CHAT_FILE_NOT_FOUND = 2,
    /* A drawer, a volume or anything else that is no regular file. */
    OC_CHAT_FILE_NOT_REGULAR = 3,
    OC_CHAT_FILE_EMPTY = 4,
    OC_CHAT_FILE_TOO_LARGE = 5,
    OC_CHAT_FILE_NO_MEMORY = 6,
    /* Open or Read failed (protected, a disk error). */
    OC_CHAT_FILE_UNREADABLE = 7,
    /* Fewer or more bytes than its size said. */
    OC_CHAT_FILE_CHANGED = 8
} oc_chat_file_result;

/* The file system, injected (dos.library on the Amiga, a fake in tests). */
typedef struct oc_chat_file_io {
    void *user;
    /*
     * Opens the regular file at path for reading: OK with *handle and its
     * size; otherwise NOT_FOUND, NOT_REGULAR (a drawer, a volume) or
     * UNREADABLE with nothing open.
     */
    oc_chat_file_result (*open)(void *user, const char *path, void **handle, unsigned long *size);
    /* Up to length bytes; 0 at the end, -1 on an error. */
    long (*read)(void *user, void *handle, unsigned char *output, unsigned long length);
    void (*close)(void *user, void *handle);
    /* Memory for the bytes (NULL: none); freed with release. */
    unsigned char *(*allocate)(void *user, unsigned long size);
    void (*release)(void *user, unsigned char *data, unsigned long size);
} oc_chat_file_io;

/*
 * Reads the regular file at path, at most `limit` bytes (1 or more). On OK
 * *data holds exactly *length bytes from io->allocate (the caller owns
 * them); on every other result nothing is held and nothing is open.
 */
oc_chat_file_result oc_chat_file_load(const oc_chat_file_io *io, const char *path,
    unsigned long limit, unsigned char **data, unsigned long *length);

/* --- What the status line says after one drop or one choice -------------- */

typedef struct oc_chat_file_batch {
    /* Paths offered (also beyond what was taken). */
    unsigned int offered;
    unsigned int attached;
    /* Left out because the message held four attachments. */
    unsigned int over_limit;
    /* Left out because all chats' attachments filled the budget. */
    unsigned int over_budget;
    /* The first other failure and its file's shown name. */
    oc_chat_file_result failure;
    char failure_label[OC_CHAT_ATTACH_LABEL_CAPACITY];
    /* The first attached file's shown name. */
    char attached_label[OC_CHAT_ATTACH_LABEL_CAPACITY];
} oc_chat_file_batch;

void oc_chat_file_batch_init(oc_chat_file_batch *batch);
/* One path's outcome: a read result, then (for OK) the table's answer. */
void oc_chat_file_batch_note(oc_chat_file_batch *batch, const char *path,
    oc_chat_file_result read, oc_chat_attach_result attach);

/*
 * The status text for the batch: a catalog id (oc_text_ids.h) and up to
 * two arguments, written as text into first/second (capacity each). 0 when
 * nothing was offered.
 */
unsigned long oc_chat_file_batch_text(const oc_chat_file_batch *batch, char *first,
    char *second, size_t capacity);

/* --- Where the file requester opens (0.9.36) ---------------------------- */

/*
 * The first requester of a session is sized for the screen: half its
 * width (320 to 640 pixels) and two thirds of its height (200 to 520), so
 * a large RTG screen gets a comfortable list and a 640 x 256 screen a
 * 320 x 200 one. Once the user resized it, that size is used again (it is
 * remembered in memory only). Either way the box is clamped so that it
 * lies fully on the screen, below the screen's title bar when there is
 * room for it, as near to the anchor (the chat window's corner) as fits.
 */
#define OC_CHAT_FILE_REQ_MIN_WIDTH 320L
#define OC_CHAT_FILE_REQ_MAX_WIDTH 640L
#define OC_CHAT_FILE_REQ_MIN_HEIGHT 200L
#define OC_CHAT_FILE_REQ_MAX_HEIGHT 520L
/* The smallest size taken over from a requester the user resized. */
#define OC_CHAT_FILE_REQ_KEEP_MIN 64L

typedef struct oc_chat_file_req_box {
    long left;
    long top;
    long width;
    long height;
} oc_chat_file_req_box;

/*
 * screen_width/screen_height: the screen; bar_height: its title bar (0:
 * none); anchor_left/anchor_top: where it would like to open (screen
 * coordinates); remembered_width/remembered_height: the size the user left
 * the last one at (0: none yet).
 */
void oc_chat_file_req_geometry(long screen_width, long screen_height, long bar_height,
    long anchor_left, long anchor_top, long remembered_width, long remembered_height,
    oc_chat_file_req_box *box);

#endif
