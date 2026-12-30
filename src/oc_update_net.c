#include <string.h>

#include "openclaw/oc_buffer.h"
#include "openclaw/oc_update_net.h"

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int host_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.';
}

/* RFC 3986 path and query characters (already percent-encoded). */
static int path_char(char c)
{
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return 1;
    return strchr("-._~!$&'()*+,;=:@/?%", c) != NULL && c != '\0';
}

int oc_update_url_parse(const char *text, oc_update_url *url)
{
    const char *p;
    const char *host;
    size_t host_length;
    size_t i;
    unsigned long port;
    if (text == NULL || url == NULL) return 0;
    memset(url, 0, sizeof(*url));
    if (strncmp(text, "https://", 8U) == 0) {
        url->secure = 1;
        p = text + 8;
    } else if (strncmp(text, "http://", 7U) == 0) {
        p = text + 7;
    } else {
        return 0;
    }
    host = p;
    while (*p != '\0' && *p != '/' && *p != ':') {
        /* '@' (user information), '?', '#', '[' and anything else end here. */
        if (!host_char(*p)) return 0;
        p++;
    }
    host_length = (size_t)(p - host);
    if (host_length == 0U || host_length >= sizeof(url->host) || host[0] == '.' || host[0] == '-' ||
        host[host_length - 1U] == '.' || host[host_length - 1U] == '-')
        return 0;
    for (i = 0U; i < host_length; i++) url->host[i] = (char)lower((unsigned char)host[i]);
    url->host[host_length] = '\0';
    if (strstr(url->host, "..") != NULL) return 0;
    port = url->secure ? 443UL : 80UL;
    if (*p == ':') {
        p++;
        port = 0UL;
        if (*p < '1' || *p > '9') return 0;
        while (*p >= '0' && *p <= '9') {
            port = port * 10UL + (unsigned long)(*p - '0');
            if (port > 65535UL) return 0;
            p++;
        }
    }
    url->port = (unsigned int)port;
    if (*p == '\0') {
        strcpy(url->path, "/");
        return 1;
    }
    if (*p != '/') return 0;
    if (strlen(p) >= sizeof(url->path)) return 0;
    for (i = 0U; p[i] != '\0'; i++)
        if (!path_char(p[i])) return 0;
    strcpy(url->path, p);
    return 1;
}

int oc_update_drawer_valid(const char *drawer)
{
    const char *colon;
    size_t i;
    size_t n;
    if (drawer == NULL) return 0;
    n = strlen(drawer);
    if (n == 0U || n >= OC_UPDATE_DRAWER_MAX) return 0;
    colon = strchr(drawer, ':');
    if (colon == NULL || colon == drawer || strchr(colon + 1, ':') != NULL) return 0;
    if (drawer[n - 1U] == '/') return 0;
    for (i = 0U; i < n; i++) {
        unsigned char c;
        c = (unsigned char)drawer[i];
        if (c < 0x20U || c == 0x7fU || (c >= 0x80U && c < 0xa0U)) return 0;
        /* AmigaDOS pattern and quoting characters. */
        if (strchr("#?*()|~[]%\"'`", (int)c) != NULL) return 0;
    }
    /* "Vol://x" climbs out of the drawer: no empty part after the colon. */
    if (strstr(colon + 1, "//") != NULL || colon[1] == '/') return 0;
    return 1;
}

static int join_url(oc_update_url *url, const char *a, const char *b, const char *c)
{
    oc_buffer buffer;
    oc_buffer_init(&buffer, url->path, sizeof(url->path));
    oc_buffer_append_text(&buffer, a);
    if (b != NULL) oc_buffer_append_text(&buffer, b);
    if (c != NULL) oc_buffer_append_text(&buffer, c);
    return oc_buffer_finish(&buffer);
}

oc_update_locate_result oc_update_locate(const oc_update_prefs *prefs, const oc_update_offer *offer,
    oc_update_location *location)
{
    const char *name;
    if (prefs == NULL || location == NULL) return OC_UPDATE_LOCATE_NO_SOURCE;
    memset(location, 0, sizeof(*location));
    name = offer != NULL ? offer->archive : OC_UPDATE_MANIFEST_NAME;
    if (offer != NULL && (!oc_update_name_safe(offer->archive, 0) || !oc_update_name_safe(offer->tag, 0)))
        return OC_UPDATE_LOCATE_BAD_SOURCE;
    switch (prefs->source) {
    case OC_UPDATE_SOURCE_HTTP: {
        oc_update_url base;
        size_t n;
        if (prefs->url[0] == '\0') return OC_UPDATE_LOCATE_NO_SOURCE;
        if (!oc_update_url_parse(prefs->url, &base) || strchr(base.path, '?') != NULL)
            return OC_UPDATE_LOCATE_BAD_SOURCE;
        location->url = base;
        n = strlen(base.path);
        if (!join_url(&location->url, base.path, base.path[n - 1U] == '/' ? NULL : "/", name))
            return OC_UPDATE_LOCATE_TOO_LONG;
        return OC_UPDATE_LOCATE_OK;
    }
    case OC_UPDATE_SOURCE_DRAWER: {
        oc_buffer buffer;
        size_t n;
        if (prefs->drawer[0] == '\0') return OC_UPDATE_LOCATE_NO_SOURCE;
        if (!oc_update_drawer_valid(prefs->drawer)) return OC_UPDATE_LOCATE_BAD_SOURCE;
        location->is_drawer = 1;
        n = strlen(prefs->drawer);
        oc_buffer_init(&buffer, location->path, sizeof(location->path));
        oc_buffer_append_text(&buffer, prefs->drawer);
        if (prefs->drawer[n - 1U] != ':') oc_buffer_append_char(&buffer, '/');
        oc_buffer_append_text(&buffer, name);
        return oc_buffer_finish(&buffer) ? OC_UPDATE_LOCATE_OK : OC_UPDATE_LOCATE_TOO_LONG;
    }
    default:
        location->url.secure = 1;
        location->url.port = 443U;
        strcpy(location->url.host, "github.com");
        if (offer == NULL)
            return join_url(&location->url, "/" OC_UPDATE_GITHUB_REPO "/releases/latest/download/",
                OC_UPDATE_MANIFEST_NAME, NULL) ? OC_UPDATE_LOCATE_OK : OC_UPDATE_LOCATE_TOO_LONG;
        {
            oc_buffer buffer;
            oc_buffer_init(&buffer, location->url.path, sizeof(location->url.path));
            oc_buffer_append_text(&buffer, "/" OC_UPDATE_GITHUB_REPO "/releases/download/");
            oc_buffer_append_text(&buffer, offer->tag);
            oc_buffer_append_char(&buffer, '/');
            oc_buffer_append_text(&buffer, offer->archive);
            return oc_buffer_finish(&buffer) ? OC_UPDATE_LOCATE_OK : OC_UPDATE_LOCATE_TOO_LONG;
        }
    }
}

int oc_update_deadline_passed(unsigned long now, unsigned long deadline)
{
    unsigned long ahead;
    ahead = (now - deadline) & 0xFFFFFFFFUL;
    return ahead != 0UL && ahead < 0x80000000UL;
}

int oc_update_github_host(const char *host)
{
    static const char *const hosts[] = {
        "github.com",
        "objects.githubusercontent.com",
        "release-assets.githubusercontent.com",
        "github-releases.githubusercontent.com"
    };
    size_t i;
    if (host == NULL) return 0;
    for (i = 0U; i < sizeof(hosts) / sizeof(hosts[0]); i++)
        if (strcmp(host, hosts[i]) == 0) return 1;
    return 0;
}

int oc_update_redirect(oc_update_source_kind source, const oc_update_url *from, const char *location,
    unsigned int hops, oc_update_url *to)
{
    if (to != NULL) memset(to, 0, sizeof(*to));
    if (source != OC_UPDATE_SOURCE_GITHUB || from == NULL || location == NULL || to == NULL) return 0;
    if (hops == 0U || hops > OC_UPDATE_REDIRECTS_MAX) return 0;
    if (!from->secure || !oc_update_github_host(from->host)) return 0;
    if (location[0] == '/' && location[1] != '/') {
        size_t i;
        /* Same host, same scheme. */
        if (strlen(location) >= sizeof(to->path)) return 0;
        for (i = 0U; location[i] != '\0'; i++)
            if (!path_char(location[i])) return 0;
        *to = *from;
        strcpy(to->path, location);
        return 1;
    }
    if (!oc_update_url_parse(location, to)) return 0;
    if (!to->secure || to->port != 443U || !oc_update_github_host(to->host)) {
        memset(to, 0, sizeof(*to));
        return 0;
    }
    return 1;
}

int oc_update_request(char *out, size_t capacity, const oc_update_url *url, const char *user_agent)
{
    return oc_update_request_ex(out, capacity, url, user_agent, 0);
}

int oc_update_request_ex(char *out, size_t capacity, const oc_update_url *url, const char *user_agent,
    int keep_alive)
{
    oc_buffer buffer;
    const char *agent;
    size_t i;
    if (out == NULL || capacity == 0U || url == NULL || url->path[0] != '/' || url->host[0] == '\0') return 0;
    agent = "AmiCrab";
    if (user_agent != NULL && user_agent[0] != '\0') {
        agent = user_agent;
        for (i = 0U; user_agent[i] != '\0'; i++)
            if ((unsigned char)user_agent[i] < 0x20U || (unsigned char)user_agent[i] > 0x7eU) agent = "AmiCrab";
    }
    for (i = 0U; url->path[i] != '\0'; i++)
        if (!path_char(url->path[i])) return 0;
    for (i = 0U; url->host[i] != '\0'; i++)
        if (!host_char(url->host[i])) return 0;
    oc_buffer_init(&buffer, out, capacity);
    oc_buffer_append_text(&buffer, "GET ");
    oc_buffer_append_text(&buffer, url->path);
    oc_buffer_append_text(&buffer, " HTTP/1.1\r\nHost: ");
    oc_buffer_append_text(&buffer, url->host);
    if (url->port != (url->secure ? 443U : 80U)) {
        oc_buffer_append_char(&buffer, ':');
        oc_buffer_append_ulong(&buffer, (unsigned long)url->port);
    }
    oc_buffer_append_text(&buffer, "\r\nUser-Agent: ");
    oc_buffer_append_text(&buffer, agent);
    oc_buffer_append_text(&buffer, keep_alive ?
        "\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: keep-alive\r\n\r\n" :
        "\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n");
    if (!oc_buffer_finish(&buffer)) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

void oc_update_response_init(oc_update_response *response, unsigned long limit, oc_update_sink sink,
    void *sink_user)
{
    memset(response, 0, sizeof(*response));
    response->content_length = -1L;
    response->limit = limit;
    response->sink = sink;
    response->sink_user = sink_user;
}

static int header(const char *line, size_t length, const char *name, const char **value, size_t *value_length)
{
    size_t n;
    size_t i;
    n = strlen(name);
    if (length <= n || line[n] != ':') return 0;
    for (i = 0U; i < n; i++)
        if (lower((unsigned char)line[i]) != lower((unsigned char)name[i])) return 0;
    i = n + 1U;
    while (i < length && (line[i] == ' ' || line[i] == '\t')) i++;
    while (length > i && (line[length - 1U] == ' ' || line[length - 1U] == '\t')) length--;
    *value = line + i;
    *value_length = length - i;
    return 1;
}

static int equals_nocase(const char *value, size_t length, const char *text)
{
    size_t i;
    if (strlen(text) != length) return 0;
    for (i = 0U; i < length; i++)
        if (lower((unsigned char)value[i]) != lower((unsigned char)text[i])) return 0;
    return 1;
}

/* A comma-separated header value holds the token (any case). */
static int has_token(const char *value, size_t length, const char *token)
{
    size_t i;
    size_t n;
    n = strlen(token);
    i = 0U;
    while (i < length) {
        size_t start;
        size_t end;
        while (i < length && (value[i] == ' ' || value[i] == '\t' || value[i] == ',')) i++;
        start = i;
        while (i < length && value[i] != ',') i++;
        end = i;
        while (end > start && (value[end - 1U] == ' ' || value[end - 1U] == '\t')) end--;
        if (end - start == n && equals_nocase(value + start, n, token)) return 1;
    }
    return 0;
}

static oc_update_http_status parse_head(oc_update_response *r)
{
    const char *line;
    const char *end;
    const char *stop;
    int redirect;
    stop = r->head + r->head_length;
    line = r->head;
    end = strstr(line, "\r\n");
    if (end == NULL || end - line < 12 || strncmp(line, "HTTP/1.", 7U) != 0 || line[8] != ' ')
        return OC_UPDATE_HTTP_MALFORMED;
    if (line[9] < '1' || line[9] > '5' || line[10] < '0' || line[10] > '9' || line[11] < '0' || line[11] > '9')
        return OC_UPDATE_HTTP_MALFORMED;
    r->status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + (line[11] - '0');
    r->http11 = line[7] == '1';
    redirect = r->status == 301 || r->status == 302 || r->status == 303 || r->status == 307 || r->status == 308;
    if (r->status != 200 && !redirect) return OC_UPDATE_HTTP_REFUSED;
    for (line = end + 2; line < stop; line = end + 2) {
        const char *value;
        size_t value_length;
        end = strstr(line, "\r\n");
        if (end == NULL || end == line) break;
        if (header(line, (size_t)(end - line), "Location", &value, &value_length)) {
            if (value_length == 0U || value_length >= sizeof(r->location) || r->location[0] != '\0')
                return OC_UPDATE_HTTP_MALFORMED;
            memcpy(r->location, value, value_length);
            r->location[value_length] = '\0';
        } else if (header(line, (size_t)(end - line), "Content-Length", &value, &value_length)) {
            unsigned long n;
            size_t i;
            if (value_length == 0U || value_length > 10U || r->content_length >= 0L) return OC_UPDATE_HTTP_MALFORMED;
            n = 0UL;
            for (i = 0U; i < value_length; i++) {
                if (value[i] < '0' || value[i] > '9') return OC_UPDATE_HTTP_MALFORMED;
                if (n > 400000000UL) return OC_UPDATE_HTTP_TOO_LARGE;
                n = n * 10UL + (unsigned long)(value[i] - '0');
            }
            r->content_length = (long)n;
        } else if (header(line, (size_t)(end - line), "Transfer-Encoding", &value, &value_length)) {
            if (!equals_nocase(value, value_length, "chunked")) return OC_UPDATE_HTTP_REFUSED;
            r->chunked = 1;
        } else if (header(line, (size_t)(end - line), "Content-Encoding", &value, &value_length)) {
            if (!equals_nocase(value, value_length, "identity")) return OC_UPDATE_HTTP_REFUSED;
        } else if (header(line, (size_t)(end - line), "Connection", &value, &value_length)) {
            if (has_token(value, value_length, "close")) r->connection_close = 1;
        }
    }
    if (redirect) {
        if (r->location[0] == '\0') return OC_UPDATE_HTTP_REFUSED;
        /* #128: read a framed redirect body to its end, then REDIRECT. */
        if (r->drain_redirect && !(r->chunked && r->content_length >= 0L) &&
            (r->chunked || (r->content_length > 0L &&
                (unsigned long)r->content_length <= OC_UPDATE_REDIRECT_BODY_MAX))) {
            r->redirect_pending = 1;
            r->sink = NULL;
            r->limit = OC_UPDATE_REDIRECT_BODY_MAX;
            r->head_done = 1;
            return OC_UPDATE_HTTP_MORE;
        }
        /* An empty framed body is read already. */
        if (r->drain_redirect && !r->chunked && r->content_length == 0L) {
            r->redirect_pending = 2;
            r->head_done = 1;
        }
        return OC_UPDATE_HTTP_REDIRECT;
    }
    if (r->chunked && r->content_length >= 0L) return OC_UPDATE_HTTP_MALFORMED;
    if (r->content_length >= 0L && (unsigned long)r->content_length > r->limit) return OC_UPDATE_HTTP_TOO_LARGE;
    r->head_done = 1;
    return OC_UPDATE_HTTP_MORE;
}

static oc_update_http_status body_bytes(oc_update_response *r, const unsigned char *data, size_t length)
{
    if (length == 0U) return OC_UPDATE_HTTP_MORE;
    if ((unsigned long)length > r->limit - r->received) return OC_UPDATE_HTTP_TOO_LARGE;
    if (r->sink != NULL && r->sink(r->sink_user, data, length) != 0) return OC_UPDATE_HTTP_SINK_FAILED;
    r->received += (unsigned long)length;
    return OC_UPDATE_HTTP_MORE;
}

/* Chunked: 0 size line, 1 data, 2 CRLF after data, 3 trailer, 4 done. */
static oc_update_http_status chunk_feed(oc_update_response *r, const unsigned char *data, size_t length)
{
    while (length != 0U) {
        if (r->chunk_state == 1) {
            size_t piece;
            oc_update_http_status status;
            piece = length < r->chunk_left ? length : (size_t)r->chunk_left;
            status = body_bytes(r, data, piece);
            if (status != OC_UPDATE_HTTP_MORE) return status;
            data += piece;
            length -= piece;
            r->chunk_left -= piece;
            if (r->chunk_left == 0UL) r->chunk_state = 2;
            continue;
        }
        if (r->chunk_state == 4) {
            r->excess = 1;
            return OC_UPDATE_HTTP_DONE;
        }
        if (*data == '\n') {
            size_t n;
            n = r->chunk_line_length;
            if (n != 0U && r->chunk_line[n - 1U] == '\r') n--;
            r->chunk_line[n] = '\0';
            r->chunk_line_length = 0U;
            data++;
            length--;
            if (r->chunk_state == 2) {
                if (n != 0U) return OC_UPDATE_HTTP_MALFORMED;
                r->chunk_state = 0;
            } else if (r->chunk_state == 3) {
                if (n == 0U) {
                    r->chunk_state = 4;
                    if (length != 0U) r->excess = 1;
                    return OC_UPDATE_HTTP_DONE;
                }
            } else {
                unsigned long size;
                size_t i;
                size = 0UL;
                for (i = 0U; i < n && r->chunk_line[i] != ';'; i++) {
                    int c;
                    c = lower((unsigned char)r->chunk_line[i]);
                    if (size > 0x0fffffffUL) return OC_UPDATE_HTTP_TOO_LARGE;
                    if (c >= '0' && c <= '9') size = size * 16UL + (unsigned long)(c - '0');
                    else if (c >= 'a' && c <= 'f') size = size * 16UL + (unsigned long)(c - 'a' + 10);
                    else return OC_UPDATE_HTTP_MALFORMED;
                }
                if (i == 0U) return OC_UPDATE_HTTP_MALFORMED;
                if (size > r->limit - r->received) return OC_UPDATE_HTTP_TOO_LARGE;
                if (size == 0UL) r->chunk_state = 3;
                else {
                    r->chunk_left = size;
                    r->chunk_state = 1;
                }
            }
            continue;
        }
        if (r->chunk_line_length + 1U >= sizeof(r->chunk_line)) {
            if (r->chunk_state != 3) return OC_UPDATE_HTTP_MALFORMED;
            r->chunk_line_length = 1U;
        }
        r->chunk_line[r->chunk_line_length++] = (char)*data;
        data++;
        length--;
    }
    return r->chunk_state == 4 ? OC_UPDATE_HTTP_DONE : OC_UPDATE_HTTP_MORE;
}

oc_update_http_status oc_update_response_feed(oc_update_response *response, const unsigned char *data,
    size_t length)
{
    oc_update_response *r;
    oc_update_http_status status;
    r = response;
    while (!r->head_done && length != 0U) {
        if (r->head_length + 1U >= sizeof(r->head)) return OC_UPDATE_HTTP_MALFORMED;
        if (*data == '\0') return OC_UPDATE_HTTP_MALFORMED;
        r->head[r->head_length++] = (char)*data;
        r->head[r->head_length] = '\0';
        data++;
        length--;
        if (r->head_length >= 4U && memcmp(r->head + r->head_length - 4U, "\r\n\r\n", 4U) == 0) {
            status = parse_head(r);
            /* An empty framed redirect: what follows is past its end. */
            if (status == OC_UPDATE_HTTP_REDIRECT && length != 0U) r->excess = 1;
            if (status != OC_UPDATE_HTTP_MORE) return status;
        }
    }
    if (!r->head_done) return OC_UPDATE_HTTP_MORE;
    if (r->redirect_pending) {
        status = r->chunked ? chunk_feed(r, data, length) : OC_UPDATE_HTTP_MORE;
        if (!r->chunked) {
            if ((unsigned long)length > (unsigned long)r->content_length - r->received) {
                length = (size_t)((unsigned long)r->content_length - r->received);
                r->excess = 1;
            }
            status = body_bytes(r, data, length);
            if (status == OC_UPDATE_HTTP_MORE && r->received == (unsigned long)r->content_length)
                status = OC_UPDATE_HTTP_DONE;
        }
        if (status == OC_UPDATE_HTTP_DONE) {
            r->redirect_pending = 2;
            return OC_UPDATE_HTTP_REDIRECT;
        }
        /* Too long a redirect body is no answer to follow either. */
        return status == OC_UPDATE_HTTP_TOO_LARGE ? OC_UPDATE_HTTP_MALFORMED : status;
    }
    if (r->chunked) return chunk_feed(r, data, length);
    if (r->content_length >= 0L && (unsigned long)length > (unsigned long)r->content_length - r->received) {
        length = (size_t)((unsigned long)r->content_length - r->received);
        r->excess = 1;
    }
    status = body_bytes(r, data, length);
    if (status != OC_UPDATE_HTTP_MORE) return status;
    if (r->content_length >= 0L && r->received == (unsigned long)r->content_length) return OC_UPDATE_HTTP_DONE;
    return OC_UPDATE_HTTP_MORE;
}

oc_update_http_status oc_update_response_finish(oc_update_response *response)
{
    if (!response->head_done) return OC_UPDATE_HTTP_MALFORMED;
    /* A redirect whose body was cut short: still a redirect (as without
     * draining), the connection is not reused. */
    if (response->redirect_pending) return OC_UPDATE_HTTP_REDIRECT;
    if (response->chunked) return response->chunk_state == 4 ? OC_UPDATE_HTTP_DONE : OC_UPDATE_HTTP_MALFORMED;
    if (response->content_length >= 0L)
        return response->received == (unsigned long)response->content_length ? OC_UPDATE_HTTP_DONE
            : OC_UPDATE_HTTP_MALFORMED;
    return OC_UPDATE_HTTP_DONE;
}

int oc_update_response_reusable(const oc_update_response *response)
{
    return response != NULL && response->redirect_pending == 2 && response->http11 &&
        !response->connection_close && !response->excess;
}

int oc_update_response_reusable_done(const oc_update_response *response)
{
    const oc_update_response *r;
    r = response;
    if (r == NULL || !r->head_done || r->status != 200 || r->redirect_pending || !r->http11 ||
        r->connection_close || r->excess)
        return 0;
    if (r->chunked) return r->chunk_state == 4;
    return r->content_length >= 0L && r->received == (unsigned long)r->content_length;
}

int oc_update_same_origin(const oc_update_url *a, const oc_update_url *b)
{
    if (a == NULL || b == NULL) return 0;
    return a->secure == b->secure && a->port == b->port && a->host[0] != '\0' && strcmp(a->host, b->host) == 0;
}
