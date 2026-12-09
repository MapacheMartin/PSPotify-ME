#include "connect.h"
#include "config.h"
#include "http.h"
#include "log.h"
#include "proto_util.h"
#include "tls.h"
#include <pspnet_inet.h>
#include <psprtc.h>
#include <pspthreadman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* stb_image's zlib decoder (spotify/stb_image_impl.c), for gzip pushes. */
extern int stbi_zlib_decode_noheader_buffer(char *obuffer, int olen, const char *ibuffer,
                                            int ilen);

#define DEALER_HOST "dealer.spotify.com"
#define PING_US (30ll * 1000 * 1000)
/* Nothing received for this long, not even a pong: the connection is dead. */
#define SILENCE_US (75ll * 1000 * 1000)
#define RX_CAP (96 * 1024)
#define MSG_CAP (128 * 1024)
#define MAX_CONNECT_TRACKS 500

static spotify_ctx *session;
static char device_name[48];
static SceUID thread = -1;
static volatile int quit;
static volatile int online;
/* The network came back: connect again now, not after the back-off. */
static volatile int restart;

static tls_conn *ws;
static int ws_sock = -1;
static char connection_id[256];

/* Command mailbox: one command at a time, taken by the UI thread. */
static connect_command mailbox;
static volatile int mailbox_full, play_tracks_busy;
static spotify_track play_tracks[MAX_CONNECT_TRACKS];

/* Latest status from the UI thread and what was last published. */
static connect_status status_now, status_sent;
static volatile unsigned int status_seq;
static unsigned int status_sent_seq;
static int64_t sent_at_ms, started_playing_at;
static char last_command_device[64];
static unsigned int last_command_id;

/* Who plays, from the newest cluster seen. After another device took over,
 * the PSP reports itself inactive, or its paused song would claim playback
 * back, until it plays again. */
static int we_are_active;
static int64_t cluster_at_ms;
enum { YIELD_NO, YIELD_PAUSING, YIELD_PAUSED };
static int yielded;

/* The account's devices, for using the PSP as a remote. Written by the
 * connect and send threads, read by the UI thread; cluster_lock guards them. */
static connect_cluster cluster_now;
static volatile unsigned int cluster_seq;
static SceUID cluster_lock = -1;
static SceInt64 volume_hold_until;      /* our own volume changes still echo back */
static volatile int watching, refresh_wanted;
/* What plays next there (cluster_lock), and the list being read. */
static connect_next next_now[CONNECT_NEXT_MAX], next_read[CONNECT_NEXT_MAX];
static int next_count, next_read_count, next_read_end, next_read_place;
/* The same songs as Spotify described them (ProvidedTrack), for a jump. */
static volatile unsigned int next_seq;
/* The same from just before the other device stopped being the active one:
 * music moved here may say so before its transfer command comes. */
static connect_next left_next[CONNECT_NEXT_MAX];
static int left_count;
static spotify_track left_track;
static char left_uid[CONNECT_UID];
static SceInt64 left_at;
static unsigned int left_position;
static int left_recommended, play_recommended;
/* What goes with play_tracks in a CONNECT_PLAY. */
static connect_next play_next[CONNECT_NEXT_MAX];
static int play_next_count, play_next_known;
static char play_uid[CONNECT_UID];
/* While music moves to another device, that one's queue is still changing:
 * the UI keeps the one it has, and known_next the names and covers. */
static volatile int moving;
static connect_next known_next[CONNECT_NEXT_MAX];
static int known_count;
/* What plays next here (cluster_lock). */
static connect_upcoming upcoming[CONNECT_UPCOMING];
static int upcoming_count;
static volatile unsigned int upcoming_seq;
static unsigned int upcoming_sent_seq;

/* Commands for other devices, sent by their own thread: Spotify may answer
 * one only after this device replied to it on the websocket. */
#define TX_QUEUE 8
typedef struct {
    connect_tx_type type;
    char device_id[72];
    int value;
    char context_uri[96], track_id[24], uid[CONNECT_UID], provider[12];
} tx_command;
static tx_command tx_queue[TX_QUEUE];
static int tx_count;
static connect_list tx_list;            /* CONNECT_TX_LIST's */
static SceUID tx_thread_id = -1;
static volatile int tx_failed;
/* Moving to this PSP was refused: the connect thread loads it itself. */
static volatile int pull_here;

static void lock_cluster(void)
{
    sceKernelWaitSema(cluster_lock, 1, NULL);
}

static void unlock_cluster(void)
{
    sceKernelSignalSema(cluster_lock, 1);
}

/* ------------------------------------------------------------ helpers */

/* Server time minus the PSP clock, from connect-state replies. The apps
 * extrapolate the position from our timestamps, so a PSP clock a few
 * seconds off made the phone's progress run ahead or behind. */
static int64_t clock_offset_ms;

static int64_t now_ms(void)
{
    /* RTC ticks are microseconds since 0001-01-01 UTC. */
    u64 tick = 0;
    sceRtcGetCurrentTick(&tick);
    return (int64_t)(tick / 1000u) - 62135596800000ll + clock_offset_ms;
}

/* Cluster { server_timestamp_ms 9 } in a connect-state reply. */
static void sync_clock(const uint8_t *cluster, size_t len, int64_t sent_ms)
{
    pb_reader r;
    pb_field f;
    pb_init(&r, cluster, len);
    while (pb_next(&r, &f) == 1)
        if (f.field == 9 && f.wire == 0 && f.varint > 0) {
            /* The server stamped the reply about half a round trip ago. */
            const int64_t now = now_ms();
            const int64_t offset = (int64_t)f.varint - (now - (now - sent_ms) / 2);
            if (offset > 1000 || offset < -1000) {
                clock_offset_ms += offset;
                log_printf("CONNECT: PSP clock corrected by %d ms\n", (int)offset);
            }
            return;
        }
}

static unsigned int next_random(void)
{
    static unsigned int s = 0x2545F491u;
    s ^= (unsigned int)sceKernelGetSystemTimeLow();
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

static void copy_text(char *dst, size_t cap, const char *src, size_t len)
{
    if (len >= cap) len = cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static const char base64_chars[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static size_t base64_encode(const uint8_t *in, size_t len, char *out)
{
    size_t n = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < len) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < len) v |= in[i + 2];
        out[n++] = base64_chars[(v >> 18) & 63];
        out[n++] = base64_chars[(v >> 12) & 63];
        out[n++] = i + 1 < len ? base64_chars[(v >> 6) & 63] : '=';
        out[n++] = i + 2 < len ? base64_chars[v & 63] : '=';
    }
    out[n] = '\0';
    return n;
}

static int base64_value(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

/* Decodes len characters (stops at '=' or a non-base64 character). */
static size_t base64_decode(const char *in, size_t len, uint8_t *out, size_t cap)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (size_t i = 0; i < len; ++i) {
        if (in[i] == '\\') continue;    /* JSON-escaped "\/" */
        int v = base64_value(in[i]);
        if (v < 0) break;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n == cap) return n;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return n;
}

/* gzip member -> raw deflate data -> out. Returns the size or -1. */
static int gunzip(const uint8_t *in, size_t len, uint8_t *out, size_t cap)
{
    if (len < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) {
        log_printf("CONNECT: not a gzip payload\n");
        return -1;
    }
    const uint8_t flags = in[3];
    size_t p = 10;
    if (flags & 4) p += 2 + (size_t)(in[10] | (in[11] << 8));
    if (flags & 8) while (p < len && in[p++]) {}
    if (flags & 16) while (p < len && in[p++]) {}
    if (flags & 2) p += 2;
    if (p >= len) return -1;
    return stbi_zlib_decode_noheader_buffer((char *)out, (int)cap, (const char *)(in + p),
                                            (int)(len - p));
}

/* Base64 payload, maybe gzip-compressed, into a fresh malloc'd buffer
 * (NUL-terminated). Returns the size or -1. */
static int decode_payload(const char *b64, size_t b64_len, uint8_t **out)
{
    size_t raw_cap = b64_len * 3 / 4 + 4;
    uint8_t *raw = malloc(raw_cap);
    if (!raw) return -1;
    size_t raw_len = base64_decode(b64, b64_len, raw, raw_cap);
    if (raw_len >= 2 && raw[0] == 0x1f && raw[1] == 0x8b) {
        size_t cap = raw_len * 12 + 4096;
        if (cap > 512 * 1024) cap = 512 * 1024;
        uint8_t *plain = malloc(cap + 1);
        int n = plain ? gunzip(raw, raw_len, plain, cap) : -1;
        free(raw);
        if (n < 0) {
            log_printf("CONNECT: gzip payload did not inflate (%u bytes)\n", (unsigned int)raw_len);
            free(plain);
            return -1;
        }
        plain[n] = 0;
        *out = plain;
        return n;
    }
    raw[raw_len < raw_cap ? raw_len : raw_cap - 1] = 0;
    *out = raw;
    return (int)raw_len;
}

/* The string value of the first "key" at or after from, unescaped only for
 * \" and \/. Returns its length or -1. */
static int json_str(const char *from, const char *key, char *out, size_t cap)
{
    char pattern[64];
    int n = snprintf(pattern, sizeof pattern, "\"%s\"", key);
    if (n < 0 || (size_t)n >= sizeof pattern) return -1;
    const char *p = strstr(from, pattern);
    if (!p) return -1;
    p += n;
    while (*p == ' ' || *p == ':') ++p;
    if (*p++ != '"') return -1;
    size_t len = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) ++p;
        if (len + 1 < cap) out[len++] = *p;
        ++p;
    }
    out[len] = '\0';
    return (int)len;
}

/* Where the string value of "key" starts, with its length; NULL if absent. */
static const char *json_str_span(const char *from, const char *key, size_t *len)
{
    char pattern[64];
    int n = snprintf(pattern, sizeof pattern, "\"%s\"", key);
    if (n < 0 || (size_t)n >= sizeof pattern) return NULL;
    const char *p = strstr(from, pattern);
    if (!p) return NULL;
    p += n;
    while (*p == ' ' || *p == ':') ++p;
    if (*p++ != '"') return NULL;
    const char *end = strchr(p, '"');
    if (!end) return NULL;
    *len = (size_t)(end - p);
    return p;
}

/* Number or boolean value of "key"; fallback when absent. */
static long long json_num(const char *from, const char *key, long long fallback)
{
    char pattern[64];
    int n = snprintf(pattern, sizeof pattern, "\"%s\"", key);
    if (n < 0 || (size_t)n >= sizeof pattern) return fallback;
    const char *p = strstr(from, pattern);
    if (!p) return fallback;
    p += n;
    while (*p == ' ' || *p == ':' || *p == '"') ++p;
    if (!strncmp(p, "true", 4)) return 1;
    if (!strncmp(p, "false", 5)) return 0;
    if (*p != '-' && (*p < '0' || *p > '9')) return fallback;
    return strtoll(p, NULL, 10);
}

/* ------------------------------------------------------------ protobuf writer */

typedef struct {
    uint8_t *buf;
    size_t len, cap;
    int overflow;
} pbw;

static void pbw_raw(pbw *w, const void *data, size_t len)
{
    if (w->len + len > w->cap) {
        w->overflow = 1;
        return;
    }
    memcpy(w->buf + w->len, data, len);
    w->len += len;
}

static void pbw_varint_raw(pbw *w, uint64_t v)
{
    uint8_t b[10];
    size_t n = 0;
    do {
        b[n] = (uint8_t)(v & 0x7F);
        v >>= 7;
        if (v) b[n] |= 0x80;
        ++n;
    } while (v);
    pbw_raw(w, b, n);
}

static void pbw_uint(pbw *w, unsigned int field, uint64_t v)
{
    if (!v) return;     /* proto3 default */
    pbw_varint_raw(w, (uint64_t)field << 3);
    pbw_varint_raw(w, v);
}

static void pbw_bool(pbw *w, unsigned int field, int v)
{
    pbw_uint(w, field, v ? 1 : 0);
}

static void pbw_bytes(pbw *w, unsigned int field, const void *data, size_t len)
{
    pbw_varint_raw(w, ((uint64_t)field << 3) | 2);
    pbw_varint_raw(w, len);
    pbw_raw(w, data, len);
}

static void pbw_str(pbw *w, unsigned int field, const char *s)
{
    if (s && s[0]) pbw_bytes(w, field, s, strlen(s));
}

static void pbw_double(pbw *w, unsigned int field, double v)
{
    uint64_t bits;
    memcpy(&bits, &v, sizeof bits);
    uint8_t b[8];
    for (int i = 0; i < 8; ++i) b[i] = (uint8_t)(bits >> (8 * i));
    pbw_varint_raw(w, ((uint64_t)field << 3) | 1);
    pbw_raw(w, b, 8);
}

static void pbw_msg(pbw *w, unsigned int field, const pbw *inner)
{
    if (inner->overflow) w->overflow = 1;
    pbw_bytes(w, field, inner->buf, inner->len);
}

/* ------------------------------------------------------------ state */

/* PutStateRequest (connect.proto) for this device and what it plays. */
static void pbw_entry(pbw *w, unsigned int field, const char *key, const char *value)
{
    uint8_t buf[256];
    pbw entry = { buf, 0, sizeof buf, 0 };
    pbw_str(&entry, 1, key);
    pbw_str(&entry, 2, value);
    pbw_msg(w, field, &entry);
}

static void upcoming_uid(const connect_upcoming *u, char uid[CONNECT_UID])
{
    if (u->uid[0]) memcpy(uid, u->uid, CONNECT_UID);
    else snprintf(uid, CONNECT_UID, "psp%d", u->key);
}

/* 1 while the PSP plays recommendations: the song, or the next one after songs
 * added by hand, is one; or the list is one song and they follow it.
 * cluster_lock held. */
static int in_station(const connect_status *s)
{
    if (strncmp(s->context_uri, "spotify:", 8)) return 0;
    if (s->from == CONNECT_FROM_SPOTIFY) return 1;
    if (s->from == CONNECT_FROM_LIST && strncmp(s->context_uri, "spotify:track:", 14)) return 0;
    for (int i = 0; i < upcoming_count; ++i)
        if (upcoming[i].from != CONNECT_FROM_USER) return upcoming[i].from == CONNECT_FROM_SPOTIFY;
    return 0;
}

/* ContextTrack { uri 1, uid 2, metadata 4 } */
static void handover_track(pbw *w, unsigned int field, const char *id, const char *uid, int from,
                           const char *station)
{
    uint8_t buf[640];
    char uri[48];
    pbw t = { buf, 0, sizeof buf, 0 };
    snprintf(uri, sizeof uri, "spotify:track:%.22s", id);
    pbw_str(&t, 1, uri);
    pbw_str(&t, 2, uid);
    if (from == CONNECT_FROM_USER) pbw_entry(&t, 4, "is_queued", "true");
    if (from == CONNECT_FROM_SPOTIFY) pbw_entry(&t, 4, "autoplay.is_autoplay", "true");
    if (station) {
        pbw_entry(&t, 4, "context_uri", station);
        pbw_entry(&t, 4, "entity_uri", station);
    }
    pbw_msg(w, field, &t);
}

/* What a device that takes over gets (TransferState, see handle_transfer).
 * Spotify makes it from the player state, but leaves recommendations out, and
 * the other device then makes up its own: while they play, the PSP says it
 * itself, as the apps do. Their station is the context, with its songs as a
 * page; the list they came after is the main context. cluster_lock held. */
static void build_handover(pbw *out, const connect_status *s, const pbw *options, int64_t now)
{
    static uint8_t page_buf[14336], context_buf[14592], session_buf[15360], queue_buf[4096];
    char station[128], url[160], uid[CONNECT_UID], at_uid[CONNECT_UID] = "";
    const char *rest = s->context_uri + 8;
    if (!strncmp(rest, "station:", 8)) rest += 8;
    snprintf(station, sizeof station, "spotify:station:%s", rest);
    const char *song_uid = s->uid[0] ? s->uid : "pspnow";
    const int by_hand = s->from == CONNECT_FROM_USER;

    pbw page = { page_buf, 0, sizeof page_buf, 0 };
    pbw queue = { queue_buf, 0, sizeof queue_buf, 0 };
    handover_track(by_hand ? &queue : &page, by_hand ? 1 : 4, s->track_id, song_uid, s->from, NULL);
    if (!by_hand) copy_text(at_uid, sizeof at_uid, song_uid, strlen(song_uid));
    for (int i = 0; i < upcoming_count; ++i) {
        const connect_upcoming *u = &upcoming[i];
        const int user = u->from == CONNECT_FROM_USER;
        pbw *to = user ? &queue : &page;
        if (to->len + 700 > to->cap) continue;
        upcoming_uid(u, uid);
        if (!user && !at_uid[0]) memcpy(at_uid, uid, sizeof at_uid);
        handover_track(to, user ? 1 : 4, u->id, uid, u->from, NULL);
    }
    if (by_hand) pbw_bool(&queue, 2, 1);        /* is_playing_queue */

    uint8_t playback_buf[1024], main_buf[320], origin_buf[64];
    pbw playback = { playback_buf, 0, sizeof playback_buf, 0 };
    pbw_uint(&playback, 1, (uint64_t)now);
    /* Some apps add the time since only to a position above 0. */
    pbw_uint(&playback, 2, s->position_ms ? s->position_ms : 1);
    pbw_double(&playback, 3, 1.0);
    pbw_bool(&playback, 4, !s->playing);
    handover_track(&playback, 5, s->track_id, song_uid, s->from, station);

    pbw context = { context_buf, 0, sizeof context_buf, 0 };
    snprintf(url, sizeof url, "context://%s", station);
    pbw_str(&context, 1, station);
    pbw_str(&context, 2, url);
    pbw_msg(&context, 5, &page);
    pbw main_context = { main_buf, 0, sizeof main_buf, 0 };
    snprintf(station, sizeof station, "spotify:%s", rest);
    snprintf(url, sizeof url, "context://%s", station);
    pbw_str(&main_context, 1, station);
    pbw_str(&main_context, 2, url);
    pbw origin = { origin_buf, 0, sizeof origin_buf, 0 };
    pbw_str(&origin, 1, "pspotify");

    pbw session_msg = { session_buf, 0, sizeof session_buf, 0 };
    pbw_msg(&session_msg, 1, &origin);
    pbw_msg(&session_msg, 2, &context);
    pbw_str(&session_msg, 3, at_uid);           /* current_uid */
    pbw_msg(&session_msg, 8, &main_context);

    pbw_msg(out, 1, options);
    pbw_msg(out, 2, &playback);
    pbw_msg(out, 3, &session_msg);
    if (queue.len) pbw_msg(out, 4, &queue);
}

static size_t build_state(uint8_t *out, size_t cap, int reason, const connect_status *s)
{
    static uint8_t caps_buf[256], info_buf[1024], track_buf[384], options_buf[32],
        player_buf[14336], handover_buf[20480], device_buf[36864];
    pbw handover = { handover_buf, 0, sizeof handover_buf, 0 };
    static const char *const providers[] = { "context", "queue", "autoplay" };
    pbw caps = { caps_buf, 0, sizeof caps_buf, 0 };
    pbw_bool(&caps, 2, 1);                      /* can_be_player */
    pbw_bool(&caps, 5, 1);                      /* gaia_eq_connect_id */
    pbw_bool(&caps, 7, 1);                      /* is_observable */
    pbw_uint(&caps, 8, 20);                     /* volume_steps */
    pbw_str(&caps, 9, "audio/track");           /* supported_types */
    pbw_bool(&caps, 10, 1);                     /* command_acks */
    pbw_bool(&caps, 15, 1);                     /* supports_playlist_v2 */
    pbw_bool(&caps, 16, 1);                     /* is_controllable */
    pbw_bool(&caps, 19, 1);                     /* supports_transfer_command */
    pbw_bool(&caps, 20, 1);                     /* supports_command_request */
    pbw_bool(&caps, 25, 1);                     /* supports_set_options_command */

    pbw info = { info_buf, 0, sizeof info_buf, 0 };
    pbw_bool(&info, 1, 1);                      /* can_play */
    pbw_uint(&info, 2, (uint64_t)(s->volume * 65535 / 100));
    pbw_str(&info, 3, device_name);
    pbw_msg(&info, 4, &caps);
    pbw_str(&info, 6, "PSPotify ME");           /* device_software_version */
    pbw_uint(&info, 7, 9);                      /* device_type: GAME_CONSOLE */
    pbw_str(&info, 9, "3.2.6");                 /* spirc_version */
    pbw_str(&info, 10, SPOTIFY_DEVICE_ID);
    pbw_str(&info, 13, SPOTIFY_CLIENT_ID_KEYMASTER);
    pbw_str(&info, 14, "Sony");
    pbw_str(&info, 15, "PlayStation Portable");

    const int64_t now = now_ms();
    pbw player = { player_buf, 0, sizeof player_buf, 0 };
    if (s->active && s->track_id[0]) {
        char uri[48], url[128];
        snprintf(uri, sizeof uri, "spotify:track:%s", s->track_id);
        pbw track = { track_buf, 0, sizeof track_buf, 0 };
        pbw_str(&track, 1, uri);
        /* Where the song is in its list: a device that takes over goes on
         * from there. */
        pbw_str(&track, 2, s->uid);
        if (s->from == CONNECT_FROM_SPOTIFY) pbw_entry(&track, 3, "autoplay.is_autoplay", "true");
        pbw_str(&track, 6, providers[s->from]);
        pbw options = { options_buf, 0, sizeof options_buf, 0 };
        pbw_bool(&options, 1, s->shuffle);
        pbw_bool(&options, 2, s->repeat == 1);
        pbw_bool(&options, 3, s->repeat == 2);

        pbw_uint(&player, 1, (uint64_t)now);
        pbw_str(&player, 2, s->context_uri);
        if (s->context_uri[0]) {
            snprintf(url, sizeof url, "context://%s", s->context_uri);
            pbw_str(&player, 3, url);
        }
        pbw_msg(&player, 7, &track);
        pbw_double(&player, 9, 1.0);            /* playback_speed */
        pbw_uint(&player, 10, s->position_ms);  /* position_as_of_timestamp */
        pbw_uint(&player, 11, s->duration_ms);
        pbw_bool(&player, 12, 1);               /* is_playing (a track is loaded) */
        pbw_bool(&player, 13, !s->playing);     /* is_paused */
        pbw_msg(&player, 16, &options);
        /* next_tracks and queue_revision: the apps' queue view. */
        uint32_t revision = 2166136261u;
        lock_cluster();
        if (in_station(s)) build_handover(&handover, s, &options, now);
        for (int i = 0; i < upcoming_count; ++i) {
            char uid[CONNECT_UID];
            track.len = 0;
            snprintf(uri, sizeof uri, "spotify:track:%.22s", upcoming[i].id);
            upcoming_uid(&upcoming[i], uid);
            pbw_str(&track, 1, uri);
            pbw_str(&track, 2, uid);
            if (upcoming[i].from == CONNECT_FROM_USER) pbw_entry(&track, 3, "is_queued", "true");
            if (upcoming[i].from == CONNECT_FROM_SPOTIFY)
                pbw_entry(&track, 3, "autoplay.is_autoplay", "true");
            pbw_str(&track, 6, providers[upcoming[i].from]);
            pbw_msg(&player, 20, &track);
            for (const char *p = upcoming[i].id; *p; ++p)
                revision = (revision ^ (uint8_t)*p) * 16777619u;
        }
        unlock_cluster();
        char revision_text[16];
        snprintf(revision_text, sizeof revision_text, "%u", (unsigned int)revision);
        pbw_str(&player, 24, revision_text);
        pbw_uint(&player, 25, s->position_ms);
    }

    pbw device = { device_buf, 0, sizeof device_buf, 0 };
    pbw_msg(&device, 1, &info);
    pbw_msg(&device, 2, &player);
    if (handover.overflow) log_printf("CONNECT: the handover does not fit\n");
    else if (handover.len) pbw_msg(&device, 4, &handover);      /* transfer_data */

    pbw req = { out, 0, cap, 0 };
    pbw_msg(&req, 2, &device);
    pbw_uint(&req, 3, 2);                       /* member_type: CONNECT_STATE */
    pbw_bool(&req, 4, s->active);               /* is_active */
    pbw_uint(&req, 5, (uint64_t)reason);
    pbw_str(&req, 7, last_command_device);
    pbw_uint(&req, 8, last_command_id);
    if (s->active && started_playing_at) {
        pbw_uint(&req, 9, (uint64_t)started_playing_at);
        pbw_uint(&req, 11, (uint64_t)(now - started_playing_at));
    }
    pbw_uint(&req, 12, (uint64_t)now);          /* client_side_timestamp */
    return req.overflow ? 0 : req.len;
}

/* Like copy_text, but cuts before a whole UTF-8 character. */
static void copy_utf8(char *dst, size_t cap, const uint8_t *src, size_t len)
{
    if (len >= cap) {
        len = cap - 1;
        while (len > 0 && (src[len] & 0xC0) == 0x80) --len;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

/* Device ids go into request URLs. */
static int id_ok(const uint8_t *id, size_t len)
{
    if (len == 0 || len >= sizeof cluster_now.devices[0].id) return 0;
    for (size_t i = 0; i < len; ++i) {
        const uint8_t c = id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_' || c == '.'))
            return 0;
    }
    return 1;
}

/* map<string, DeviceInfo> entry { key 1, value 2 }. DeviceInfo { can_play 1,
 * volume 2, name 3, capabilities 4 { hidden 12, disable_volume 13,
 * connect_disabled 14 }, is_offline 21 }. Returns 1 for a device to show. */
static int read_device(const uint8_t *entry, size_t len, connect_device *d)
{
    const uint8_t *id, *info;
    size_t id_len, info_len;
    memset(d, 0, sizeof *d);
    d->can_volume = 1;
    if (pb_find_bytes(entry, len, 1, &id, &id_len) < 0 || !id_ok(id, id_len) ||
        pb_find_bytes(entry, len, 2, &info, &info_len) < 0)
        return 0;
    copy_text(d->id, sizeof d->id, (const char *)id, id_len);
    if (!strcmp(d->id, SPOTIFY_DEVICE_ID) || !strncmp(d->id, "hobs_", 5)) return 0;
    int can_play = 0, skip = 0;
    pb_reader r;
    pb_field f;
    pb_init(&r, info, info_len);
    while (pb_next(&r, &f) == 1) {
        if (f.field == 1 && f.wire == 0) {
            can_play = f.varint != 0;
        } else if (f.field == 2 && f.wire == 0) {
            d->volume = (int)((f.varint * 100u + 32767u) / 65535u);
        } else if (f.field == 3 && f.wire == 2) {
            copy_utf8(d->name, sizeof d->name, f.data, f.len);
        } else if (f.field == 21 && f.wire == 0) {
            skip |= f.varint != 0;
        } else if (f.field == 4 && f.wire == 2) {
            pb_reader in;
            pb_field g;
            pb_init(&in, f.data, f.len);
            while (pb_next(&in, &g) == 1) {
                if (g.wire != 0 || !g.varint) continue;
                if (g.field == 12 || g.field == 14) skip = 1;
                if (g.field == 13) d->can_volume = 0;
            }
        }
    }
    if (d->volume > 100) d->volume = 100;
    if (!d->name[0]) copy_text(d->name, sizeof d->name, "Unnamed device", 14);
    return can_play && !skip;
}

/* ProvidedTrack { uri 1, metadata 3 { key 1, value 2 } } */
static void read_track(const uint8_t *data, size_t len, spotify_track *t)
{
    pb_reader r;
    pb_field f;
    pb_init(&r, data, len);
    while (pb_next(&r, &f) == 1) {
        if (f.wire != 2) continue;
        if (f.field == 1 && f.len == 36 && !memcmp(f.data, "spotify:track:", 14)) {
            copy_text(t->id, sizeof t->id, (const char *)f.data + 14, 22);
        } else if (f.field == 3) {
            const uint8_t *k, *v;
            size_t kl, vl;
            if (pb_find_bytes(f.data, f.len, 1, &k, &kl) < 0 ||
                pb_find_bytes(f.data, f.len, 2, &v, &vl) < 0)
                continue;
            if (kl == 5 && !memcmp(k, "title", 5))
                copy_utf8(t->name, sizeof t->name, v, vl);
            else if (kl == 11 && !memcmp(k, "artist_name", 11))
                copy_utf8(t->artist, sizeof t->artist, v, vl);
            else if (kl == 11 && !memcmp(k, "album_title", 11))
                copy_utf8(t->album, sizeof t->album, v, vl);
        }
    }
}

/* Text that goes back into a command as it came: plain characters only. */
static void copy_plain(char *dst, size_t cap, const uint8_t *src, size_t len)
{
    dst[0] = '\0';
    if (len >= cap) return;
    for (size_t i = 0; i < len; ++i)
        if (src[i] <= ' ' || src[i] > '~' || src[i] == '"' || src[i] == '\\') return;
    copy_text(dst, cap, (const char *)src, len);
}

/* One of next_tracks: ProvidedTrack { uri 1, uid 2, metadata 3, provider 6 } */
static void read_next(const uint8_t *data, size_t len)
{
    const uint8_t *v = NULL;
    size_t vl = 0;
    if (next_read_end || next_read_count >= CONNECT_NEXT_MAX) return;
    /* After the delimiter the list starts over. */
    if (pb_find_bytes(data, len, 1, &v, &vl) < 0) return;
    if (vl == 17 && !memcmp(v, "spotify:delimiter", 17)) {
        next_read_end = 1;
        return;
    }
    connect_next *n = &next_read[next_read_count];
    memset(n, 0, sizeof *n);
    read_track(data, len, &n->track);
    n->place = (short)next_read_place;
    if (vl >= 13 && !memcmp(v, "spotify:meta:", 13)) return;    /* a page marker */
    ++next_read_place;
    if (!n->track.id[0]) return;        /* a podcast */
    if (pb_find_bytes(data, len, 2, &v, &vl) == 0) copy_plain(n->uid, sizeof n->uid, v, vl);
    if (pb_find_bytes(data, len, 6, &v, &vl) == 0)
        copy_plain(n->provider, sizeof n->provider, v, vl);
    ++next_read_count;
}

/* PlayerState { timestamp 1, context_uri 2, track 7, position 10,
 * duration 11, is_playing 12, is_paused 13, options 16, next_tracks 20 } */
static void read_player(const uint8_t *data, size_t len, connect_cluster *c)
{
    int64_t timestamp = 0, position = 0;
    int playing = 0, paused = 0;
    pb_reader r;
    pb_field f;
    pb_init(&r, data, len);
    while (pb_next(&r, &f) == 1) {
        if (f.wire == 0) {
            if (f.field == 1) timestamp = (int64_t)f.varint;
            else if (f.field == 10) position = (int64_t)f.varint;
            else if (f.field == 11) c->track.duration_ms = (unsigned int)f.varint;
            else if (f.field == 12) playing = f.varint != 0;
            else if (f.field == 13) paused = f.varint != 0;
        } else if (f.wire == 2) {
            if (f.field == 2) {
                copy_text(c->context_uri, sizeof c->context_uri, (const char *)f.data, f.len);
            } else if (f.field == 7) {
                const uint8_t *uid;
                size_t uid_len;
                read_track(f.data, f.len, &c->track);
                if (pb_find_bytes(f.data, f.len, 2, &uid, &uid_len) == 0)
                    copy_plain(c->uid, sizeof c->uid, uid, uid_len);
                c->recommended = pb_find_bytes(f.data, f.len, 6, &uid, &uid_len) == 0 &&
                                 uid_len == 8 && !memcmp(uid, "autoplay", 8);
            } else if (f.field == 20) {
                read_next(f.data, f.len);
            } else if (f.field == 24) {
                copy_plain(c->revision, sizeof c->revision, f.data, f.len);
            } else if (f.field == 16) {
                int rc = 0, rt = 0;
                pb_reader in;
                pb_field g;
                pb_init(&in, f.data, f.len);
                while (pb_next(&in, &g) == 1) {
                    if (g.wire != 0) continue;
                    if (g.field == 1) c->shuffle = g.varint != 0;
                    if (g.field == 2) rc = g.varint != 0;
                    if (g.field == 3) rt = g.varint != 0;
                }
                c->repeat = rt ? 2 : rc ? 1 : 0;
            }
        }
    }
    c->playing = playing && !paused;
    if (c->playing && timestamp > 0) {
        const int64_t since = now_ms() - timestamp;
        if (since > 0) position += since;
    }
    if (position < 0) position = 0;
    if (c->track.duration_ms && position > (int64_t)c->track.duration_ms)
        position = c->track.duration_ms;
    c->position_ms = (unsigned int)position;
    c->position_at = sceKernelGetSystemTimeWide();
}

/* With repeat on, a device lists its songs over and over: keep one round. A
 * round ends where the playing song, or one listed already, comes again. */
static void trim_rounds(const connect_cluster *c)
{
    if (!c->repeat || !c->track.id[0]) return;
    int by_hand = 0;
    while (by_hand < next_read_count && !strcmp(next_read[by_hand].provider, "queue")) ++by_hand;
    for (int i = by_hand; i < next_read_count; ++i) {
        const connect_next *n = &next_read[i];
        if (!n->uid[0]) continue;
        int again = !strcmp(n->uid, c->uid) && !strcmp(n->track.id, c->track.id);
        for (int k = by_hand; k < i && !again; ++k)
            again = !strcmp(n->uid, next_read[k].uid) && !strcmp(n->track.id, next_read[k].track.id);
        if (again) {
            next_read_count = i;
            return;
        }
    }
    /* Or the places have new names every round: the same songs in the same
     * order at least twice. Song 0 is the playing one. */
    const int total = next_read_count - by_hand + 1;
    for (int round = 1; round * 2 <= total; ++round) {
        int same = 1;
        for (int i = 0; i + round < total && same; ++i) {
            const char *a = i ? next_read[by_hand + i - 1].track.id : c->track.id;
            same = !strcmp(a, next_read[by_hand + i + round - 1].track.id);
        }
        if (same) {
            next_read_count = by_hand + round - 1;
            return;
        }
    }
}

/* Takes the devices and the player out of a Cluster { active_device_id 2,
 * player_state 3, device 4 }. */
static void read_cluster(const uint8_t *data, size_t len)
{
    static connect_cluster c;       /* connect thread only */
    memset(&c, 0, sizeof c);
    next_read_count = next_read_end = next_read_place = 0;
    char active[sizeof c.devices[0].id] = "";
    const uint8_t *id;
    size_t id_len;
    if (pb_find_bytes(data, len, 2, &id, &id_len) == 0 && id_ok(id, id_len))
        copy_text(active, sizeof active, (const char *)id, id_len);
    c.self_active = !strcmp(active, SPOTIFY_DEVICE_ID);
    pb_reader r;
    pb_field f;
    pb_init(&r, data, len);
    while (pb_next(&r, &f) == 1) {
        if (f.wire != 2) continue;
        if (f.field == 3) read_player(f.data, f.len, &c);
        if (f.field != 4) continue;
        connect_device d;
        if (!read_device(f.data, f.len, &d)) continue;
        if (active[0] && !strcmp(d.id, active)) {
            /* The playing one goes first, even when the list is full. */
            const int keep = c.device_count < CONNECT_DEVICES ? c.device_count : CONNECT_DEVICES - 1;
            memmove(&c.devices[1], &c.devices[0], sizeof c.devices[0] * (size_t)keep);
            c.devices[0] = d;
            c.device_count = keep + 1;
            c.other_active = 1;
        } else if (c.device_count < CONNECT_DEVICES) {
            c.devices[c.device_count++] = d;
        }
    }
    trim_rounds(&c);
    lock_cluster();
    if (cluster_now.other_active && !c.other_active && cluster_now.track.id[0]) {
        memcpy(left_next, next_now, sizeof next_now[0] * (size_t)next_count);
        left_count = next_count;
        left_track = cluster_now.track;
        memcpy(left_uid, cluster_now.uid, sizeof left_uid);
        left_position = connect_position(&cluster_now);
        left_recommended = cluster_now.recommended;
        left_at = sceKernelGetSystemTimeWide();
    }
    if (c.device_count != cluster_now.device_count)
        log_printf("CONNECT: %d other devices\n", c.device_count);
    const int same = c.track.id[0] && !strcmp(c.track.id, cluster_now.track.id);
    if (same && cluster_now.has_details) {
        const unsigned int duration = c.track.duration_ms;
        c.track = cluster_now.track;
        if (duration) c.track.duration_ms = duration;
        c.has_details = 1;
    }
    /* Names and covers known from before: the song that was next, and the
     * songs still in the queue. */
    for (int i = 0; i < next_count && !c.has_details && c.track.id[0]; ++i)
        if (next_now[i].has_details && !strcmp(next_now[i].track.id, c.track.id)) {
            c.track = next_now[i].track;
            c.has_details = 1;
        }
    int changed = next_read_count != next_count;
    for (int i = 0; i < next_read_count; ++i) {
        connect_next *n = &next_read[i];
        if (!changed && (strcmp(n->track.id, next_now[i].track.id) ||
                         strcmp(n->uid, next_now[i].uid)))
            changed = 1;
        for (int k = 0; k < next_count; ++k)
            if (!strcmp(n->track.id, next_now[k].track.id)) {
                if (next_now[k].has_details) n->track = next_now[k].track;
                n->has_details = next_now[k].has_details;
                n->tries = next_now[k].tries;
                break;
            }
        for (int k = 0; k < known_count && !n->has_details; ++k)
            if (known_next[k].has_details && !strcmp(n->track.id, known_next[k].track.id)) {
                n->track = known_next[k].track;
                n->has_details = 1;
            }
    }
    if (changed) {
        memcpy(next_now, next_read, sizeof next_now[0] * (size_t)next_read_count);
        next_count = next_read_count;
        ++next_seq;
        if (c.other_active) log_printf("CONNECT: %d songs next there\n", next_count);
    }
    if (c.other_active && cluster_now.other_active &&
        sceKernelGetSystemTimeWide() < volume_hold_until &&
        !strcmp(c.devices[0].id, cluster_now.devices[0].id))
        c.devices[0].volume = cluster_now.devices[0].volume;
    cluster_now = c;
    ++cluster_seq;
    unlock_cluster();
}

/* Cluster { active_device_id 2, server_timestamp_ms 9 }. Returns 1 when
 * playback just moved from this device to another. */
static int note_cluster(const uint8_t *cluster, size_t len)
{
    const uint8_t *active = NULL;
    size_t active_len = 0;
    int64_t at = 0;
    pb_reader r;
    pb_field f;
    pb_init(&r, cluster, len);
    while (pb_next(&r, &f) == 1) {
        if (f.field == 2 && f.wire == 2) {
            active = f.data;
            active_len = f.len;
        } else if (f.field == 9 && f.wire == 0) {
            at = (int64_t)f.varint;
        }
    }
    /* A push from before the newest reply says nothing new. */
    if (at > 0 && at < cluster_at_ms) return 0;
    if (at > 0) cluster_at_ms = at;
    read_cluster(cluster, len);
    if (!active || active_len == 0) return 0;
    const int us = active_len == strlen(SPOTIFY_DEVICE_ID) &&
                   !memcmp(active, SPOTIFY_DEVICE_ID, active_len);
    const int lost = we_are_active && !us;
    we_are_active = us;
    return lost;
}

/* What the apps are told: the UI's status, inactive after a take-over. */
static connect_status current_status(void)
{
    connect_status s = status_now;
    if (yielded == YIELD_PAUSING && !s.playing) yielded = YIELD_PAUSED;
    else if (yielded == YIELD_PAUSED && s.playing) yielded = YIELD_NO;
    if (yielded != YIELD_NO) s.active = 0;
    return s;
}

static void take_over(void);

/* Publishes the state; NEW_DEVICE once per connection, then
 * PLAYER_STATE_CHANGED. Returns the HTTP status. */
static int put_state(int reason)
{
    /* The reply holds the other device's whole queue before the devices. */
    static uint8_t body[40960], cluster[160 * 1024];
    connect_status s = current_status();
    if (reason == 4 && !s.active && status_sent.active) reason = 7;     /* BECAME_INACTIVE */
    if (s.active && !status_sent.active) started_playing_at = now_ms();
    const unsigned int list_seq = upcoming_seq;
    size_t len = build_state(body, sizeof body, reason, &s);
    if (!len) return -1;
    size_t reply_len = 0;
    const int64_t sent = now_ms();
    int st = spotify_sp_put_state(session->client_token, session->access_token,
                                  SPOTIFY_DEVICE_ID, connection_id, body, len, cluster,
                                  sizeof cluster, &reply_len);
    if (st == 200) {
        sync_clock(cluster, reply_len, sent);
        status_sent = s;
        upcoming_sent_seq = list_seq;
        sent_at_ms = now_ms();
        if (note_cluster(cluster, reply_len)) take_over();
    } else {
        log_printf("CONNECT: state update HTTP %d\n", st);
    }
    return st;
}

/* True when the state changed enough for the apps to need an update. */
static int status_changed(void)
{
    const connect_status now = current_status();
    const connect_status *a = &now, *b = &status_sent;
    if (a->active != b->active || a->playing != b->playing || a->shuffle != b->shuffle ||
        a->repeat != b->repeat || strcmp(a->track_id, b->track_id) ||
        strcmp(a->context_uri, b->context_uri))
        return 1;
    if (a->volume / 5 != b->volume / 5) return 1;
    if (a->active && upcoming_seq != upcoming_sent_seq) return 1;
    /* A seek: the position moved away from where playing would put it. */
    long long expected = (long long)b->position_ms +
                         (b->playing ? now_ms() - sent_at_ms : 0);
    long long drift = (long long)a->position_ms - expected;
    return a->active && (drift > 3000 || drift < -3000);
}

/* ------------------------------------------------------------ commands */

static void post(const connect_command *c)
{
    while (mailbox_full && !quit) sceKernelDelayThread(10000);
    mailbox = *c;
    mailbox_full = 1;
}

/* Another device plays now: pause, and stop claiming playback. */
static void take_over(void)
{
    if (yielded != YIELD_NO || !status_now.active) return;
    log_printf("CONNECT: another device took over\n");
    yielded = YIELD_PAUSING;
    connect_command c;
    memset(&c, 0, sizeof c);
    c.type = CONNECT_RELEASE;
    post(&c);
}

/* Loads a context's songs (with names) for CONNECT_PLAY. */
static int load_context(const char *uri)
{
    memset(play_tracks, 0, sizeof play_tracks);
    int n;
    size_t len = strlen(uri);
    if (len > 11 && !strcmp(uri + len - 11, ":collection"))
        n = spotify_sp_tracks(session->client_token, session->access_token,
                              session->cfg.username, "", play_tracks, MAX_CONNECT_TRACKS);
    else if (!strncmp(uri, "spotify:playlist:", 17))
        n = spotify_sp_tracks(session->client_token, session->access_token,
                              session->cfg.username, uri + 17, play_tracks, MAX_CONNECT_TRACKS);
    else
        n = spotify_sp_context(session->client_token, session->access_token, uri, NULL, 0,
                               play_tracks, MAX_CONNECT_TRACKS);
    if (n < 0) n = 0;
    for (int i = 0; i < n && !quit; i += SPOTIFY_DETAILS_BATCH) {
        int batch = n - i < SPOTIFY_DETAILS_BATCH ? n - i : SPOTIFY_DETAILS_BATCH;
        spotify_sp_track_details(session->client_token, session->access_token, &play_tracks[i],
                                 batch);
    }
    return n;
}

static int index_of(const char *track_uri, int count)
{
    if (strncmp(track_uri, "spotify:track:", 14)) return -1;
    for (int i = 0; i < count; ++i)
        if (!strcmp(play_tracks[i].id, track_uri + 14)) return i;
    return -1;
}

/* Music moves here: the song (id may be empty: what the other device plays)
 * and, in play_next, what that device had next. */
static void take_queue(const char *id, spotify_track *cur)
{
    memset(cur, 0, sizeof *cur);
    copy_text(cur->id, sizeof cur->id, id, strlen(id));
    lock_cluster();
    const connect_next *list = NULL;
    const spotify_track *playing = NULL;
    const char *uid = "";
    int count = 0, from = 0, recommended = 0;
    if (cluster_now.other_active && cluster_now.track.id[0]) {
        recommended = cluster_now.recommended;
        list = next_now;
        count = next_count;
        playing = &cluster_now.track;
        uid = cluster_now.uid;
    } else if (left_at && sceKernelGetSystemTimeWide() - left_at < 30ll * 1000 * 1000) {
        recommended = left_recommended;
        list = left_next;
        count = left_count;
        playing = &left_track;
        uid = left_uid;
    }
    if (playing && (!cur->id[0] || !strcmp(cur->id, playing->id))) {
        play_next_known = 1;
        play_recommended = recommended;
        *cur = *playing;
        copy_text(play_uid, sizeof play_uid, uid, strlen(uid));
    } else if (playing) {
        /* It went on since: the songs after that one. */
        while (from < count && strcmp(list[from].track.id, cur->id)) ++from;
        if (from < count) {
            play_next_known = 1;
            play_recommended = !strcmp(list[from].provider, "autoplay");
            memcpy(play_uid, list[from].uid, sizeof play_uid);
            *cur = list[from++].track;
        }
    }
    for (; from < count; ++from) play_next[play_next_count++] = list[from];
    unlock_cluster();

    /* Names and covers still missing, for the song itself too. */
    static spotify_track batch[CONNECT_NEXT_MAX + 1];
    int n = 0;
    if (cur->id[0] && !cur->has_cover) {
        memset(&batch[n], 0, sizeof batch[n]);
        memcpy(batch[n++].id, cur->id, sizeof cur->id);
    }
    for (int i = 0; i < play_next_count; ++i) {
        if (play_next[i].has_details) continue;
        memset(&batch[n], 0, sizeof batch[n]);
        memcpy(batch[n++].id, play_next[i].track.id, sizeof batch[0].id);
    }
    if (n == 0) return;
    spotify_sp_track_details(session->client_token, session->access_token, batch, n);
    for (int k = 0; k < n; ++k) {
        if (!strcmp(batch[k].name, batch[k].id)) continue;      /* no answer */
        if (!strcmp(batch[k].id, cur->id)) *cur = batch[k];
        for (int i = 0; i < play_next_count; ++i)
            if (!play_next[i].has_details && !strcmp(batch[k].id, play_next[i].track.id)) {
                play_next[i].track = batch[k];
                play_next[i].has_details = 1;
            }
    }
}

/* moved: the music comes from another device, with its queue. */
static void start_context(const char *context_uri, const char *track_uri, int fallback_index,
                          int position_ms, int paused, int shuffle, int repeat, int moved)
{
    while (play_tracks_busy && !quit) sceKernelDelayThread(10000);
    spotify_track cur;
    char uri[48];
    cur.id[0] = '\0';
    play_uid[0] = '\0';
    play_next_count = play_next_known = play_recommended = 0;
    /* A station of recommendations: the list it follows is the context, as
     * before they were handed over, and its songs are recommendations. */
    char main_uri[96];
    const int station = moved && !strncmp(context_uri, "spotify:station:", 16);
    if (station) {
        snprintf(main_uri, sizeof main_uri, "spotify:%.80s", context_uri + 16);
        context_uri = main_uri;
    }
    if (moved) {
        take_queue(!strncmp(track_uri, "spotify:track:", 14) ? track_uri + 14 : "", &cur);
        if (cur.id[0]) {
            snprintf(uri, sizeof uri, "spotify:track:%.22s", cur.id);
            track_uri = uri;
        }
    }
    if (station) {
        play_recommended = strcmp(context_uri, track_uri) != 0;
        for (int i = 0; i < play_next_count; ++i)
            if (strcmp(play_next[i].provider, "queue")) strcpy(play_next[i].provider, "autoplay");
    }
    /* A song from a search is its own list: nothing to load. */
    int n = cur.id[0] && !strncmp(context_uri, "spotify:track:", 14) ? 0 : load_context(context_uri);
    int idx = index_of(track_uri, n);
    if (idx < 0 && cur.id[0]) {
        /* Not in its list: added by hand, or autoplay after the list ended.
         * The list stays only when the other device was going back to it. */
        int keep = play_next_count == 0;
        for (int i = 0; i < play_next_count && !keep; ++i)
            for (int k = 0; k < n && !keep; ++k)
                keep = !strcmp(play_tracks[k].id, play_next[i].track.id);
        if (!keep) n = 0;
        if (n == MAX_CONNECT_TRACKS) --n;
        memmove(&play_tracks[1], &play_tracks[0], sizeof play_tracks[0] * (size_t)n);
        play_tracks[0] = cur;
        ++n;
        idx = 0;
    }
    if (n <= 0) {
        log_printf("CONNECT: context has no playable songs\n");
        return;
    }
    if (idx < 0) idx = fallback_index >= 0 && fallback_index < n ? fallback_index : 0;
    connect_command c;
    memset(&c, 0, sizeof c);
    c.type = CONNECT_PLAY;
    c.tracks = play_tracks;
    c.count = n;
    c.index = idx;
    c.position_ms = position_ms;
    c.paused = paused;
    c.shuffle = shuffle;
    c.repeat = repeat;
    c.next = play_next;
    c.next_count = play_next_known ? play_next_count : -1;
    memcpy(c.uid, play_uid, sizeof c.uid);
    c.recommended = play_recommended;
    copy_text(c.context_uri, sizeof c.context_uri, context_uri, strlen(context_uri));
    play_tracks_busy = 1;
    post(&c);
    log_printf("CONNECT: playing %d songs from index %d at %d s, %d next from the other device\n",
               n, idx, position_ms / 1000, play_next_count);
}

/* A 16-byte track id as the 22 characters of its URI. */
static void gid_to_id(const uint8_t *gid, char out[24])
{
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    uint8_t n[16];
    memcpy(n, gid, sizeof n);
    for (int i = 21; i >= 0; --i) {
        unsigned int rest = 0;
        for (int k = 0; k < 16; ++k) {
            const unsigned int v = (rest << 8) | n[k];
            n[k] = (uint8_t)(v / 62u);
            rest = v % 62u;
        }
        out[i] = digits[rest];
    }
    out[22] = '\0';
}

/* ContextTrack { uri 1, gid 3 }: the official apps may send only the gid. */
static void read_context_track(const uint8_t *data, size_t len, char *uri, size_t cap)
{
    const uint8_t *v;
    size_t vl;
    if (pb_find_bytes(data, len, 1, &v, &vl) == 0 && vl > 0) {
        copy_text(uri, cap, (const char *)v, vl);
    } else if (pb_find_bytes(data, len, 3, &v, &vl) == 0 && vl == 16) {
        char id[24];
        gid_to_id(v, id);
        snprintf(uri, cap, "spotify:track:%s", id);
    }
}

/* TransferState (transfer_state.proto): options 1, playback 2, session 3,
 * queue 4. */
static void handle_transfer(const uint8_t *data, size_t len)
{
    char context_uri[96] = "", track_uri[64] = "", queue_uri[64] = "";
    int64_t timestamp = 0, position = 0;
    int paused = 0, shuffle = -1, repeat = -1, from_queue = 0;
    pb_reader r;
    pb_field f;
    pb_init(&r, data, len);
    while (pb_next(&r, &f) == 1) {
        if (f.wire != 2) continue;
        pb_reader in;
        pb_field g;
        pb_init(&in, f.data, f.len);
        if (f.field == 1) {             /* ContextPlayerOptions */
            int rc = 0, rt = 0;
            shuffle = 0;
            while (pb_next(&in, &g) == 1) {
                if (g.field == 1 && g.wire == 0) shuffle = g.varint != 0;
                if (g.field == 2 && g.wire == 0) rc = g.varint != 0;
                if (g.field == 3 && g.wire == 0) rt = g.varint != 0;
            }
            repeat = rt ? 2 : rc ? 1 : 0;
        } else if (f.field == 2) {      /* Playback */
            while (pb_next(&in, &g) == 1) {
                if (g.field == 1 && g.wire == 0) timestamp = (int64_t)g.varint;
                if (g.field == 2 && g.wire == 0) position = (int32_t)g.varint;
                if (g.field == 4 && g.wire == 0) paused = g.varint != 0;
                if (g.field == 5 && g.wire == 2)
                    read_context_track(g.data, g.len, track_uri, sizeof track_uri);
            }
        } else if (f.field == 4) {      /* Queue { tracks 1, is_playing_queue 2 } */
            while (pb_next(&in, &g) == 1) {
                if (g.field == 1 && g.wire == 2 && !queue_uri[0])
                    read_context_track(g.data, g.len, queue_uri, sizeof queue_uri);
                if (g.field == 2 && g.wire == 0) from_queue = g.varint != 0;
            }
        } else if (f.field == 3) {      /* Session: context 2 { uri 1 } */
            const uint8_t *ctx_msg, *uri;
            size_t ctx_len, uri_len;
            if (pb_find_bytes(f.data, f.len, 2, &ctx_msg, &ctx_len) == 0 &&
                pb_find_bytes(ctx_msg, ctx_len, 1, &uri, &uri_len) == 0)
                copy_text(context_uri, sizeof context_uri, (const char *)uri, uri_len);
        }
    }
    /* A song added by hand plays: it is the queue's first. */
    if (from_queue && queue_uri[0]) memcpy(track_uri, queue_uri, sizeof track_uri);
    /* A song that played from its start is still "at 0" as of when it
     * started. The state of the device that had it says the same, checked
     * against the song's length: use that when it is this song. */
    if (!paused && timestamp > 0 && now_ms() > timestamp) position += now_ms() - timestamp;
    const int64_t told = position;
    lock_cluster();
    const char *id = !strncmp(track_uri, "spotify:track:", 14) ? track_uri + 14 : "";
    if (cluster_now.other_active && cluster_now.track.id[0] &&
        (!id[0] || !strcmp(id, cluster_now.track.id)))
        position = connect_position(&cluster_now);
    else if (!cluster_now.other_active && left_at && left_track.id[0] &&
             sceKernelGetSystemTimeWide() - left_at < 30ll * 1000 * 1000 &&
             (!id[0] || !strcmp(id, left_track.id)))
        position = left_position;
    unlock_cluster();
    if (position < 0) position = 0;
    if (told - position > 3000 || position - told > 3000)
        log_printf("CONNECT: the transfer says %d s, its device %d s\n", (int)(told / 1000),
                   (int)(position / 1000));
    log_printf("CONNECT: transfer (%s, %s at %d s%s)\n", context_uri[0] ? context_uri : "no context",
               track_uri[0] ? track_uri : "no song", (int)(position / 1000), paused ? ", paused" : "");
    if (!context_uri[0] || !strcmp(context_uri, "-")) {
        if (!track_uri[0]) return;
        copy_text(context_uri, sizeof context_uri, track_uri, strlen(track_uri));
    }
    start_context(context_uri, track_uri, 0, (int)position, paused, shuffle, repeat, 1);
}

static void handle_play(const char *json)
{
    char context_uri[96] = "", track_uri[64] = "";
    const char *ctx = strstr(json, "\"context\"");
    if (ctx) json_str(ctx, "uri", context_uri, sizeof context_uri);
    json_str(json, "track_uri", track_uri, sizeof track_uri);
    int index = (int)json_num(json, "track_index", -1);
    int seek = (int)json_num(json, "seek_to", 0);
    if (!context_uri[0] && track_uri[0])
        copy_text(context_uri, sizeof context_uri, track_uri, strlen(track_uri));
    if (!context_uri[0]) return;
    start_context(context_uri, track_uri, index, seek, 0, -1, -1, 0);
}

/* A player command; returns 1 when handled. */
static int handle_command(const char *json)
{
    char endpoint[48];
    if (json_str(json, "endpoint", endpoint, sizeof endpoint) < 0) return 0;
    json_str(json, "sent_by_device_id", last_command_device, sizeof last_command_device);
    last_command_id = (unsigned int)json_num(json, "message_id", 0);
    log_printf("CONNECT: command %s\n", endpoint);
    /* The apps want this device to play: it is the active one again. */
    if (!strcmp(endpoint, "transfer") || !strcmp(endpoint, "play") || !strcmp(endpoint, "resume"))
        yielded = YIELD_NO;

    connect_command c;
    memset(&c, 0, sizeof c);
    c.shuffle = c.repeat = -1;
    if (!strcmp(endpoint, "transfer")) {
        size_t len;
        const char *data = json_str_span(json, "data", &len);
        if (!data) return 0;
        uint8_t *raw = malloc(len * 3 / 4 + 4);
        if (!raw) return 0;
        size_t n = base64_decode(data, len, raw, len * 3 / 4 + 4);
        handle_transfer(raw, n);
        free(raw);
        return 1;
    }
    if (!strcmp(endpoint, "play")) {
        handle_play(json);
        return 1;
    }
    /* A song picked in the apps' view of our queue, or added to it. */
    if (!strcmp(endpoint, "skip_next") || !strcmp(endpoint, "add_to_queue")) {
        const int add = endpoint[0] == 'a';
        char uri[64] = "", uid[CONNECT_UID] = "";
        const char *track = strstr(json, "\"track\"");
        if (track) {
            json_str(track, "uri", uri, sizeof uri);
            json_str(track, "uid", uid, sizeof uid);
        }
        c.type = add ? CONNECT_ADD : CONNECT_NEXT;
        c.value = !strncmp(uid, "psp", 3) ? atoi(uid + 3) : -1;
        if (strlen(uri) == 36 && !strncmp(uri, "spotify:track:", 14))
            copy_text(c.track.id, sizeof c.track.id, uri + 14, 22);
        if (add) {
            if (!c.track.id[0]) return 0;
            spotify_sp_track_details(session->client_token, session->access_token, &c.track, 1);
        }
        post(&c);
        return 1;
    }
    if (!strcmp(endpoint, "pause")) c.type = CONNECT_PAUSE;
    else if (!strcmp(endpoint, "resume")) c.type = CONNECT_RESUME;
    else if (!strcmp(endpoint, "skip_prev")) c.type = CONNECT_PREV;
    else if (!strcmp(endpoint, "seek_to")) {
        c.type = CONNECT_SEEK;
        c.value = (int)json_num(json, "value", 0);
    } else if (!strcmp(endpoint, "set_shuffling_context")) {
        c.type = CONNECT_SHUFFLE;
        c.value = (int)json_num(json, "value", 0);
    } else if (!strcmp(endpoint, "set_repeating_context")) {
        c.type = CONNECT_REPEAT_CONTEXT;
        c.value = (int)json_num(json, "value", 0);
    } else if (!strcmp(endpoint, "set_repeating_track")) {
        c.type = CONNECT_REPEAT_TRACK;
        c.value = (int)json_num(json, "value", 0);
    } else if (!strcmp(endpoint, "set_options")) {
        long long v = json_num(json, "shuffling_context", -1);
        if (v >= 0) {
            c.type = CONNECT_SHUFFLE;
            c.value = (int)v;
            post(&c);
        }
        v = json_num(json, "repeating_track", -1);
        if (v > 0) {
            c.type = CONNECT_REPEAT_TRACK;
            c.value = 1;
            post(&c);
            return 1;
        }
        v = json_num(json, "repeating_context", -1);
        if (v >= 0) {
            c.type = CONNECT_REPEAT_CONTEXT;
            c.value = (int)v;
            post(&c);
        }
        return 1;
    } else {
        return 0;
    }
    post(&c);
    return 1;
}

/* ------------------------------------------------------------ the PSP as a remote */

/* The song of the other device's queue c names, or -1. cluster_lock held. */
static int find_next(const tx_command *c)
{
    int by_id = -1;
    for (int i = 0; i < next_count; ++i) {
        if (strcmp(next_now[i].track.id, c->track_id)) continue;
        if (!strcmp(next_now[i].uid, c->uid)) return i;
        if (by_id < 0) by_id = i;
    }
    return by_id;
}

/* A song picked in the other device's queue, as the desktop app asks for it:
 * the device has the rest of the entry. */
static void jump_command(const tx_command *c, char *out, size_t cap)
{
    snprintf(out, cap, "\"endpoint\":\"next_track\",\"options\":{\"override_restrictions\":false,"
             "\"only_for_local_device\":false,\"system_initiated\":false},"
             "\"track\":{\"uri\":\"spotify:track:%s\"%s%s%s,\"metadata\":{}}", c->track_id,
             /* An empty uid is one the device does not find; without it, it
              * looks for the song. */
             c->uid[0] ? ",\"uid\":\"" : "", c->uid, c->uid[0] ? "\"" : "");
    log_printf("CONNECT: jump to %s (uid %s, provider %s)\n", c->track_id,
               c->uid[0] ? c->uid : "-", c->provider[0] ? c->provider : "-");
}

/* This PSP's music for another device, from the song that plays. alone: only
 * the song, the way a song from a search is played there. */
static void list_command(int alone, char *out, size_t cap)
{
    lock_cluster();
    const connect_list *l = &tx_list;
    char uri[96];
    if (l->context_uri[0] && !alone) copy_text(uri, sizeof uri, l->context_uri, strlen(l->context_uri));
    else snprintf(uri, sizeof uri, "spotify:track:%.22s", l->ids[0]);
    const int songs = !alone && l->count > 1;
    const char *paused = l->paused ? "true" : "false";
    const char *round = l->repeat == 1 ? "true" : "false", *one = l->repeat == 2 ? "true" : "false";
    size_t at = (size_t)snprintf(out, cap, "\"endpoint\":\"play\",\"context\":{%s%s%s\"uri\":\"%s\","
                                 "\"url\":\"context://%s\",\"metadata\":{}",
                                 songs ? "\"entity_uri\":\"" : "", songs ? uri : "", songs ? "\"," : "",
                                 uri, uri);
    if (songs) {
        /* As the desktop app sends a list in its own order: the list's uri
         * (without one the other device ends up with nothing at all), its
         * songs as one page, and the options split in two. */
        at += (size_t)snprintf(out + at, cap - at,
                               ",\"pages\":[{\"page_url\":\"\",\"next_page_url\":\"\",\"tracks\":[");
        for (int i = 0; i < l->count && at + 1400 < cap; ++i)
            at += (size_t)snprintf(out + at, cap - at,
                                   "%s{\"uri\":\"spotify:track:%s\",\"uid\":\"\",\"metadata\":{}}",
                                   i ? "," : "", l->ids[i]);
        char id[24];
        static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
        for (int i = 0; i < 22; ++i) id[i] = digits[next_random() % 62u];
        id[22] = '\0';
        snprintf(out + at, cap - at,
                 "],\"metadata\":{}}]},\"play_origin\":{\"device_identifier\":\"\","
                 "\"feature_identifier\":\"harmony\",\"feature_version\":\"harmony\",\"view_uri\":\"\","
                 "\"external_referrer\":\"\",\"referrer_identifier\":\"harmony\","
                 "\"feature_classes\":[],\"restriction_identifier\":\"\"},"
                 "\"prepare_play_options\":{\"always_play_something\":false,"
                 "\"skip_to\":{\"track_uri\":\"spotify:track:%s\",\"track_index\":0},\"seek_to\":%d,"
                 "\"initially_paused\":%s,\"system_initiated\":false,"
                 "\"player_options_override\":{\"shuffling_context\":false,\"repeating_context\":%s,"
                 "\"repeating_track\":%s,\"modes\":{\"context_enhancement\":\"NONE\"}},"
                 "\"session_id\":\"%s\",\"license\":\"premium\",\"suppressions\":{\"providers\":[]},"
                 "\"prefetch_level\":\"none\",\"audio_stream\":\"default\","
                 "\"configuration_override\":{}},"
                 "\"play_options\":{\"reason\":\"interactive\",\"operation\":\"replace\","
                 "\"trigger\":\"immediately\",\"override_restrictions\":false,"
                 "\"only_for_local_device\":false,\"system_initiated\":false}",
                 l->ids[0], l->position_ms, paused, round, one, id);
    } else {
        snprintf(out + at, cap - at,
                 "},\"play_origin\":{\"feature_identifier\":\"pspotify\","
                 "\"referrer_identifier\":\"pspotify\"},\"options\":{\"initially_paused\":%s,"
                 "\"seek_to\":%d,\"skip_to\":{\"track_uri\":\"spotify:track:%s\"},"
                 "\"player_options_override\":{\"shuffling_context\":false,"
                 "\"repeating_context\":%s,\"repeating_track\":%s}}",
                 paused, l->position_ms, l->ids[0], round, one);
    }
    log_printf("CONNECT: moving %s there, %s, at %d s\n", uri,
               songs ? "with its songs" : alone ? "the song alone" : "as it is", l->position_ms / 1000);
    unlock_cluster();
}

/* The songs after the first as the other device's whole queue. */
static void queue_command(char *out, size_t cap)
{
    lock_cluster();
    const connect_list *l = &tx_list;
    size_t at = (size_t)snprintf(out, cap, "\"endpoint\":\"set_queue\",\"queue_revision\":%s,"
                                 "\"prev_tracks\":[],\"next_tracks\":[", cluster_now.revision);
    int n = 0;
    for (; n + 1 < l->count && n < CONNECT_NEXT_MAX && at + 400 < cap; ++n)
        at += (size_t)snprintf(out + at, cap - at,
                               "%s{\"uri\":\"spotify:track:%s\",\"uid\":\"\","
                               "\"metadata\":{\"is_queued\":\"true\"},\"provider\":\"queue\","
                               "\"removed\":[],\"blocked\":[]}", n ? "," : "", l->ids[n + 1]);
    snprintf(out + at, cap - at, "],\"options\":{\"override_restrictions\":false,"
             "\"only_for_local_device\":false,\"system_initiated\":false}");
    log_printf("CONNECT: %d songs as its queue (revision %s)\n", n, cluster_now.revision);
    unlock_cluster();
}

static int tx_request(const tx_command *c)
{
    static char command[24 * 1024], json[24 * 1024 + 256];      /* send thread only */
    char path[200], id[40], intent[40];
    const char *method = "POST", *kind = "player/command";
    const char *to = c->device_id[0] ? c->device_id : SPOTIFY_DEVICE_ID;
    snprintf(id, sizeof id, "%08x%08x%08x%08x", next_random(), next_random(), next_random(),
             next_random());
    snprintf(intent, sizeof intent, "%08x%08x%08x%08x", next_random(), next_random(), next_random(),
             next_random());
    command[0] = '\0';
    switch (c->type) {
    case CONNECT_TX_TRANSFER:
        kind = "connect/transfer";
        break;
    case CONNECT_TX_VOLUME:
        kind = "connect/volume";
        method = "PUT";
        break;
    case CONNECT_TX_PAUSE:
        snprintf(command, sizeof command, "\"endpoint\":\"pause\"");
        break;
    case CONNECT_TX_RESUME:
        snprintf(command, sizeof command, "\"endpoint\":\"resume\"");
        break;
    case CONNECT_TX_NEXT:
        snprintf(command, sizeof command, "\"endpoint\":\"skip_next\"");
        break;
    case CONNECT_TX_PREV:
        snprintf(command, sizeof command, "\"endpoint\":\"skip_prev\"");
        break;
    case CONNECT_TX_SEEK:
        snprintf(command, sizeof command,
                 "\"endpoint\":\"seek_to\",\"value\":%d,\"position\":%d,\"relative\":\"beginning\"",
                 c->value, c->value);
        break;
    case CONNECT_TX_SHUFFLE:
        snprintf(command, sizeof command, "\"endpoint\":\"set_shuffling_context\",\"value\":%s",
                 c->value ? "true" : "false");
        break;
    case CONNECT_TX_REPEAT:
        snprintf(command, sizeof command,
                 "\"endpoint\":\"set_options\",\"repeating_context\":%s,\"repeating_track\":%s",
                 c->value == 1 ? "true" : "false", c->value == 2 ? "true" : "false");
        break;
    case CONNECT_TX_PLAY:
        snprintf(command, sizeof command,
                 "\"endpoint\":\"play\",\"context\":{\"uri\":\"%s\",\"url\":\"context://%s\","
                 "\"metadata\":{}},\"play_origin\":{\"feature_identifier\":\"pspotify\","
                 "\"referrer_identifier\":\"pspotify\"},\"options\":{\"initially_paused\":false,"
                 "\"seek_to\":0,\"skip_to\":{\"track_uri\":\"spotify:track:%s\"}}",
                 c->context_uri, c->context_uri, c->track_id);
        break;
    case CONNECT_TX_SKIP_TO:
        jump_command(c, command, sizeof command);
        break;
    case CONNECT_TX_LIST:
        list_command(c->value, command, sizeof command);
        break;
    case CONNECT_TX_QUEUE:
        queue_command(command, sizeof command);
        break;
    case CONNECT_TX_ADD:
        snprintf(command, sizeof command,
                 "\"endpoint\":\"add_to_queue\",\"track\":{\"uri\":\"spotify:track:%s\","
                 "\"provider\":\"queue\",\"metadata\":{\"is_queued\":\"true\"}}", c->track_id);
        break;
    }
    if (c->type == CONNECT_TX_TRANSFER)
        snprintf(json, sizeof json,
                 "{\"options\":{\"restore_paused\":\"restore\",\"restore_position\":\"extrapolate\","
                 "\"restore_track\":\"only_current\",\"license\":\"premium\"},"
                 "\"transfer_intent_id\":\"%s\",\"command_id\":\"%s\"}", intent, id);
    else if (c->type == CONNECT_TX_VOLUME)
        snprintf(json, sizeof json, "{\"volume\":%d}", c->value * 65535 / 100);
    else
        snprintf(json, sizeof json,
                 "{\"command\":{%s,\"logging_params\":{\"page_instance_ids\":[],"
                 "\"interaction_ids\":[],\"command_id\":\"%s\"}},\"connection_type\":\"wlan\","
                 "\"intent_id\":\"%s\"}", command, id, intent);
    snprintf(path, sizeof path, "%s/from/" SPOTIFY_DEVICE_ID "/to/%s", kind, to);
    const int st = spotify_sp_connect_send(session->client_token, session->access_token,
                                           connection_id, method, path, json);
    log_printf("CONNECT: sent %s %.40s: HTTP %d\n", kind, command, st);
    return st >= 200 && st < 300;
}

/* Names and covers for the other device's queue. Returns 1 when it asked. */
static int fill_next(void)
{
    static spotify_track batch[CONNECT_NEXT_MAX];
    static SceInt64 pause_until;
    const SceInt64 now = sceKernelGetSystemTimeWide();
    if (now < pause_until) return 0;
    int n = 0;
    lock_cluster();
    for (int i = 0; i < next_count; ++i) {
        if (next_now[i].has_details || next_now[i].tries >= 3) continue;
        ++next_now[i].tries;
        memset(&batch[n], 0, sizeof batch[n]);
        strcpy(batch[n++].id, next_now[i].track.id);
    }
    unlock_cluster();
    if (n == 0) return 0;
    const int filled = spotify_sp_track_details(session->client_token, session->access_token,
                                                batch, n);
    if (filled <= 0) {
        pause_until = now + 5000000;
        return 1;
    }
    lock_cluster();
    for (int i = 0; i < next_count; ++i) {
        connect_next *q = &next_now[i];
        for (int k = 0; k < n && !q->has_details; ++k)
            /* Without an answer the name is still the id. */
            if (!strcmp(batch[k].id, q->track.id) && strcmp(batch[k].name, batch[k].id)) {
                q->track = batch[k];
                q->has_details = 1;
            }
    }
    ++next_seq;
    unlock_cluster();
    return 1;
}

/* The jump was refused: its list from that song. Where that would change what
 * comes after (shuffle, recommendations): the song added to the queue, then
 * one "next", and the songs in between stay ahead. "next" until it plays only
 * behind songs added by hand, which would come first. */
#define JUMP_STEPS 12
static int jump_other_way(tx_command *c)
{
    lock_cluster();
    const int i = find_next(c);
    const int steps = i >= 0 ? next_now[i].place + 1 : 0;
    const int shuffled = cluster_now.shuffle;
    const int by_hand = next_count > 0 && !strcmp(next_now[0].provider, "queue");
    copy_text(c->context_uri, sizeof c->context_uri, cluster_now.context_uri,
              strlen(cluster_now.context_uri));
    unlock_cluster();
    const int listed = !strcmp(c->provider, "context") && !strncmp(c->context_uri, "spotify:", 8) &&
                       strncmp(c->context_uri, "spotify:track:", 14) &&
                       strncmp(c->context_uri, "spotify:station:", 16);
    log_printf("CONNECT: jump refused; the song is %d ahead in %s%s\n", steps,
               c->context_uri[0] ? c->context_uri : "no list", shuffled ? ", shuffled" : "");
    if (listed && !shuffled) {
        c->type = CONNECT_TX_PLAY;
        return tx_request(c);
    }
    if (steps != 1 && !by_hand) {
        c->type = CONNECT_TX_ADD;
        if (!tx_request(c)) return 0;
        c->type = CONNECT_TX_NEXT;
        return tx_request(c);
    }
    if (steps < 1 || steps > JUMP_STEPS) return 0;
    c->type = CONNECT_TX_NEXT;
    for (int k = 0; k < steps; ++k)
        if (quit || !online || !tx_request(c)) return 0;
    return 1;
}

/* 1 once the other device has had a song for a moment (its id may differ: the
 * same song from another release). An answer of 200 is not enough: it may
 * have taken the command and loaded nothing. */
static int list_arrived(int ms)
{
    int held = 0;
    for (int waited = 0; waited < ms && !quit && online; waited += 100) {
        lock_cluster();
        const int there = cluster_now.other_active && cluster_now.track.id[0];
        unlock_cluster();
        held = there ? held + 1 : 0;
        if (held >= 15) return 1;
        if (waited == 3000) refresh_wanted = 1;
        sceKernelDelayThread(100000);
    }
    return 0;
}

/* Where the moved song should be by now. */
static int moved_position(SceInt64 since)
{
    return tx_list.position_ms +
           (tx_list.paused ? 0 : (int)((sceKernelGetSystemTimeWide() - since) / 1000));
}

/* 1 when the other device goes on as this PSP would have: the song, and one
 * of the next three after it (one may be another release there). Its queue
 * may come a moment after the song. */
static int list_matches(int ms)
{
    int ok = 0;
    for (int waited = 0; !ok && !quit && online; waited += 100) {
        lock_cluster();
        const int user = tx_count > 0;          /* already used again: leave it */
        int song = -1;
        for (int i = 0; i < tx_list.count && i < 4 && song < 0; ++i)
            if (!strcmp(cluster_now.track.id, tx_list.ids[i])) song = i;
        ok = user || song > 0;
        if (song == 0) {
            ok = tx_list.count == 1 || tx_list.repeat == 2;
            for (int i = 1; i < tx_list.count && i < 4 && next_count > 0 && !ok; ++i)
                ok = !strcmp(next_now[0].track.id, tx_list.ids[i]);
        }
        if (!ok && waited >= ms)
            log_printf("CONNECT: there plays %s, then %s (%d); here %s, then %s (%d)\n",
                       cluster_now.track.id, next_count > 0 ? next_now[0].track.id : "-", next_count,
                       tx_list.ids[0], tx_list.count > 1 ? tx_list.ids[1] : "-", tx_list.count - 1);
        unlock_cluster();
        if (!ok && waited >= ms) break;
        if (!ok) sceKernelDelayThread(100000);
    }
    return ok;
}

/* The song is there but not where it was here. */
static void fix_position(const tx_command *c, SceInt64 since)
{
    lock_cluster();
    const int want = moved_position(since);
    const int there = (int)connect_position(&cluster_now);
    const int same = !tx_count && !strcmp(cluster_now.track.id, tx_list.ids[0]);
    unlock_cluster();
    log_printf("CONNECT: the song is at %d s there, %d s here\n", there / 1000, want / 1000);
    if (!same || (want - there < 4000 && there - want < 4000)) return;
    tx_command seek = *c;
    seek.type = CONNECT_TX_SEEK;
    seek.value = want;
    tx_request(&seek);
}

/* The songs after the first as the other device's queue: at once, or one by
 * one when it does not take that. */
#define MOVE_ADDS 20
static void move_queue(tx_command *c)
{
    for (int tries = 0; tries < 2 && tx_list.count > 1 && !quit && online; ++tries) {
        lock_cluster();
        const size_t len = strlen(cluster_now.revision);
        const int known = len > 0 && strspn(cluster_now.revision, "0123456789") == len;
        unlock_cluster();
        c->type = CONNECT_TX_QUEUE;
        if (known && tx_request(c)) {
            list_matches(4000);
            return;
        }
        /* Its queue changed meanwhile: the next state has the new revision. */
        if (tries == 0) sceKernelDelayThread(1000000);
    }
    c->type = CONNECT_TX_ADD;
    for (int i = 1; i <= MOVE_ADDS && !quit && online; ++i) {
        lock_cluster();
        const int more = i < tx_list.count;
        if (more) memcpy(c->track_id, tx_list.ids[i], sizeof c->track_id);
        unlock_cluster();
        if (!more || !tx_request(c)) break;
    }
}

/* Moves this PSP's music to another device, with what plays next: Spotify
 * moves a list that goes on as it is; else the list is sent with its songs;
 * else the song alone, then its queue. Without a list only the last one: a
 * device makes up its own recommendations for a song. */
static int move_list(tx_command *c)
{
    const SceInt64 since = sceKernelGetSystemTimeWide();
    const int start = tx_list.position_ms;
    int arrived = 0;
    for (int way = tx_list.whole ? 0 : tx_list.context_uri[0] ? 1 : 2; way < 3 && !quit && online;
         ++way) {
        if (way == 1 && !tx_list.context_uri[0]) continue;
        c->type = way == 0 ? CONNECT_TX_TRANSFER : CONNECT_TX_LIST;
        c->value = way == 2;
        lock_cluster();
        const int want = moved_position(since);
        tx_list.position_ms = want;
        unlock_cluster();
        const int sent = tx_request(c);
        lock_cluster();
        tx_list.position_ms = start;
        unlock_cluster();
        if (!sent || !list_arrived(7000)) continue;
        arrived = 1;
        if (way < 2 && !list_matches(4000)) continue;
        fix_position(c, since);
        /* For the same song, its recommendations may be the same too. */
        if (way < 2 || list_matches(2000)) return 1;
        move_queue(c);
    }
    c->type = CONNECT_TX_LIST;
    return arrived;
}

static int tx_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    char tried[24] = "";
    SceInt64 tried_at = 0;
    while (!quit) {
        tx_command c;
        int have = 0;
        char id[24];
        lock_cluster();
        if (tx_count > 0) {
            c = tx_queue[0];
            --tx_count;
            memmove(&tx_queue[0], &tx_queue[1], sizeof tx_queue[0] * (size_t)tx_count);
            have = 1;
        }
        copy_text(id, sizeof id, cluster_now.track.id, strlen(cluster_now.track.id));
        const int details = watching && id[0] && !cluster_now.has_details;
        unlock_cluster();
        if (have) {
            int ok = online && (c.type == CONNECT_TX_LIST ? move_list(&c) : tx_request(&c));
            if (!ok && online && c.type == CONNECT_TX_SKIP_TO) {
                ok = jump_other_way(&c);
            } else if (!ok && online && c.type == CONNECT_TX_LIST) {
                /* Let Spotify move it: the queue may not come along. */
                c.type = CONNECT_TX_TRANSFER;
                ok = tx_request(&c);
            }
            if (moving) {
                lock_cluster();
                /* Another move may wait already. */
                int more = 0;
                for (int i = 0; i < tx_count; ++i) more |= tx_queue[i].type == CONNECT_TX_LIST;
                if (!more) {
                    moving = 0;
                    ++next_seq;
                }
                unlock_cluster();
            }
            if (!ok) {
                if (c.type == CONNECT_TX_TRANSFER && !c.device_id[0] && online) pull_here = 1;
                else tx_failed = c.type == CONNECT_TX_SHUFFLE ? 2 : 1;
                refresh_wanted = 1;     /* show what really plays */
            }
            continue;
        }
        const SceInt64 now = sceKernelGetSystemTimeWide();
        if (details && online && (strcmp(tried, id) || now - tried_at > 10ll * 1000 * 1000)) {
            copy_text(tried, sizeof tried, id, strlen(id));
            tried_at = now;
            spotify_track t;
            memset(&t, 0, sizeof t);
            copy_text(t.id, sizeof t.id, id, strlen(id));
            spotify_sp_track_details(session->client_token, session->access_token, &t, 1);
            if (t.name[0] && strcmp(t.name, t.id)) {
                lock_cluster();
                if (!strcmp(cluster_now.track.id, t.id)) {
                    if (!t.duration_ms) t.duration_ms = cluster_now.track.duration_ms;
                    cluster_now.track = t;
                    cluster_now.has_details = 1;
                    ++cluster_seq;
                }
                unlock_cluster();
            }
            continue;
        }
        if (watching && online && fill_next()) continue;
        sceKernelDelayThread(30000);
    }
    return 0;
}

/* Loads here what another device plays, when Spotify did not hand it over. */
static void pull_playback(void)
{
    char context[96], track[48] = "";
    lock_cluster();
    const connect_cluster c = cluster_now;
    unlock_cluster();
    if (c.track.id[0]) snprintf(track, sizeof track, "spotify:track:%s", c.track.id);
    copy_text(context, sizeof context, c.context_uri, strlen(c.context_uri));
    if (!context[0] || !strcmp(context, "-"))
        copy_text(context, sizeof context, track, strlen(track));
    if (!context[0]) {
        tx_failed = 1;
        return;
    }
    log_printf("CONNECT: loading the other device's song here\n");
    yielded = YIELD_NO;
    start_context(context, track, 0, (int)connect_position(&c), !c.playing, c.shuffle, c.repeat, 1);
}

/* ------------------------------------------------------------ websocket */

static int ws_send(int opcode, const void *data, size_t len)
{
    static uint8_t frame[4096];
    if (len + 14 > sizeof frame) return -1;
    size_t h = 0;
    frame[h++] = (uint8_t)(0x80 | opcode);
    if (len < 126) {
        frame[h++] = (uint8_t)(0x80 | len);
    } else {
        frame[h++] = 0x80 | 126;
        frame[h++] = (uint8_t)(len >> 8);
        frame[h++] = (uint8_t)len;
    }
    const unsigned int mask = next_random();
    uint8_t m[4] = { (uint8_t)(mask >> 24), (uint8_t)(mask >> 16), (uint8_t)(mask >> 8),
                     (uint8_t)mask };
    memcpy(frame + h, m, 4);
    h += 4;
    const uint8_t *in = data;
    for (size_t i = 0; i < len; ++i) frame[h + i] = in[i] ^ m[i & 3];
    return tls_write_all(ws, frame, h + len);
}

static void reply(const char *key, int success)
{
    char msg[384];
    int n = snprintf(msg, sizeof msg,
                     "{\"type\":\"reply\",\"key\":\"%s\",\"payload\":{\"success\":%s}}", key,
                     success ? "true" : "false");
    if (n > 0 && (size_t)n < sizeof msg) ws_send(1, msg, (size_t)n);
}

/* ClusterUpdate { cluster 1 } */
static void handle_cluster(const uint8_t *data, size_t len)
{
    const uint8_t *cluster;
    size_t cluster_len;
    if (pb_find_bytes(data, len, 1, &cluster, &cluster_len) < 0) return;
    if (note_cluster(cluster, cluster_len)) take_over();
}

static void handle_message(char *json)
{
    char type[16];
    if (json_str(json, "type", type, sizeof type) < 0) return;
    if (!strcmp(type, "request")) {
        char key[256], ident[96] = "";
        json_str(json, "key", key, sizeof key);
        json_str(json, "message_ident", ident, sizeof ident);
        size_t len = 0;
        const char *b64 = json_str_span(json, "compressed", &len);
        uint8_t *payload = NULL;
        const char *command = NULL;
        if (b64) {
            if (decode_payload(b64, len, &payload) > 0) command = (const char *)payload;
        } else {
            /* Without gzip support the command comes as plain JSON:
             * "payload":{"message_id":..,"command":{"endpoint":..}}. */
            command = strstr(json, "\"payload\"");
        }
        /* Acknowledge at once: the dealer drops the connection when a reply
         * takes seconds, and loading a context for "play" does. */
        char endpoint[48] = "";
        if (command) json_str(command, "endpoint", endpoint, sizeof endpoint);
        static const char *const known[] = {
            "transfer", "play", "pause", "resume", "skip_next", "skip_prev", "seek_to",
            "set_shuffling_context", "set_repeating_context", "set_repeating_track",
            "set_options", "add_to_queue",
        };
        int ok = 0;
        for (size_t i = 0; i < sizeof known / sizeof known[0]; ++i)
            ok |= !strcmp(endpoint, known[i]);
        reply(key, ok);
        log_printf("CONNECT: request %s %s, reply %s\n", ident, endpoint[0] ? endpoint : "?",
                   ok ? "ok" : "failed");
        if (ok) handle_command(command);
        else if (command) log_printf("CONNECT: unhandled request: %.160s\n", command);
        else log_printf("CONNECT: request without payload: %.200s\n", json);
        free(payload);
        return;
    }
    char uri[160] = "";
    json_str(json, "uri", uri, sizeof uri);
    if (strcmp(type, "message") != 0) {
        if (strcmp(type, "pong") != 0)
            log_printf("CONNECT: dealer %s %s (%u bytes)\n", type, uri,
                       (unsigned int)strlen(json));
        return;
    }
    log_printf("CONNECT: message %s (%u bytes)\n", uri, (unsigned int)strlen(json));
    if (!strncmp(uri, "hm://pusher/v1/connections/", 27)) {
        if (json_str(json, "Spotify-Connection-Id", connection_id, sizeof connection_id) > 0) {
            /* Another device may have started meanwhile (the PSP slept, the
             * network was gone): a paused song does not take it back. */
            if (status_now.active && !status_now.playing) yielded = YIELD_PAUSED;
            int st = put_state(3);      /* NEW_DEVICE */
            online = st == 200;
            log_printf("CONNECT: %s as \"%s\"\n", online ? "online" : "registration failed",
                       device_name);
        }
        return;
    }
    const char *payloads = strstr(json, "\"payloads\"");
    if (!payloads) return;
    /* The first string in the "payloads" array. */
    const char *b64 = strchr(payloads + 10, '[');
    b64 = b64 ? strchr(b64, '"') : NULL;
    if (!b64) return;
    ++b64;
    const char *end = strchr(b64, '"');
    if (!end) return;
    uint8_t *payload = NULL;
    int n = decode_payload(b64, (size_t)(end - b64), &payload);
    if (n <= 0) return;
    if (!strncmp(uri, "hm://connect-state/v1/cluster", 29)) {
        handle_cluster(payload, (size_t)n);
    } else if (!strncmp(uri, "hm://connect-state/v1/connect/volume", 36)) {
        /* SetVolumeCommand { volume 1 } in 0..65535 */
        pb_reader r;
        pb_field f;
        pb_init(&r, payload, (size_t)n);
        while (pb_next(&r, &f) == 1)
            if (f.field == 1 && f.wire == 0) {
                connect_command c;
                memset(&c, 0, sizeof c);
                c.type = CONNECT_VOLUME;
                c.value = (int)(f.varint * 100u / 65535u);
                post(&c);
            }
    }
    free(payload);
}

/* One dealer connection, until it drops or the app quits. */
static void run_dealer(void)
{
    static uint8_t rx[RX_CAP];
    static char msg[MSG_CAP + 1];
    online = 0;
    connection_id[0] = '\0';
    ws_sock = http_connect(DEALER_HOST, 443);
    if (ws_sock < 0) return;
    ws = tls_open(ws_sock, DEALER_HOST);
    if (!ws) {
        sceNetInetClose(ws_sock);
        return;
    }
    uint8_t nonce[16];
    for (int i = 0; i < 16; ++i) nonce[i] = (uint8_t)next_random();
    char key[32];
    base64_encode(nonce, sizeof nonce, key);
    static char request[1536];
    int n = snprintf(request, sizeof request,
                     "GET /?access_token=%s HTTP/1.1\r\nHost: " DEALER_HOST "\r\n"
                     "Upgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\n\r\n",
                     session->access_token, key);
    size_t rx_len = 0;
    if (n <= 0 || (size_t)n >= sizeof request || tls_write_all(ws, request, (size_t)n) < 0)
        goto done;
    /* Upgrade response headers. */
    for (int waited = 0; waited < 50; ) {
        int r = tls_read_wait(ws, rx + rx_len, sizeof rx - rx_len - 1, 200);
        if (r < 0) goto done;
        if (r == 0) { ++waited; continue; }
        rx_len += (size_t)r;
        rx[rx_len] = 0;
        char *end = strstr((char *)rx, "\r\n\r\n");
        if (!end) continue;
        if (strncmp((char *)rx, "HTTP/1.1 101", 12) != 0) {
            log_printf("CONNECT: dealer refused the websocket\n");
            goto done;
        }
        size_t used = (size_t)(end + 4 - (char *)rx);
        memmove(rx, rx + used, rx_len - used);
        rx_len -= used;
        break;
    }

    SceInt64 last_ping = sceKernelGetSystemTimeWide(), last_rx = last_ping, last_refresh = 0;
    size_t msg_len = 0, skip = 0;
    while (!quit && !restart) {
        int r = tls_read_wait(ws, rx + rx_len, sizeof rx - rx_len, 200);
        if (r < 0) break;
        if (r > 0) last_rx = sceKernelGetSystemTimeWide();
        rx_len += (size_t)r;
        /* Frames that do not fit are skipped (huge cluster pushes). */
        if (skip) {
            size_t k = skip < rx_len ? skip : rx_len;
            memmove(rx, rx + k, rx_len - k);
            rx_len -= k;
            skip -= k;
        }
        while (!skip && rx_len >= 2) {
            const int fin = rx[0] & 0x80, op = rx[0] & 0x0F;
            uint64_t plen = rx[1] & 0x7F;
            size_t pos = 2;
            if (plen == 126) {
                if (rx_len < 4) break;
                plen = ((uint64_t)rx[2] << 8) | rx[3];
                pos = 4;
            } else if (plen == 127) {
                if (rx_len < 10) break;
                plen = 0;
                for (int i = 0; i < 8; ++i) plen = (plen << 8) | rx[2 + i];
                pos = 10;
            }
            if (rx[1] & 0x80) pos += 4;
            if (plen > RX_CAP - 16 || msg_len + plen > MSG_CAP) {
                log_printf("CONNECT: skipping a %u-byte frame\n", (unsigned int)plen);
                if (watching) refresh_wanted = 1;   /* a reply over HTTP can be larger */
                /* Drop this frame (and the message it belongs to). */
                skip = (size_t)plen + pos;
                msg_len = 0;
                size_t k = skip < rx_len ? skip : rx_len;
                memmove(rx, rx + k, rx_len - k);
                rx_len -= k;
                skip -= k;
                continue;
            }
            if (rx_len < pos + plen) break;
            const uint8_t *payload = rx + pos;
            if (op == 0 || op == 1 || op == 2) {
                memcpy(msg + msg_len, payload, (size_t)plen);
                msg_len += (size_t)plen;
                if (fin) {
                    msg[msg_len] = '\0';
                    handle_message(msg);
                    msg_len = 0;
                }
            } else if (op == 8) {
                goto done;      /* close: the thread reconnects */
            } else if (op == 9) {
                ws_send(10, payload, (size_t)plen);
            }
            const size_t used = pos + (size_t)plen;
            memmove(rx, rx + used, rx_len - used);
            rx_len -= used;
        }
        SceInt64 now = sceKernelGetSystemTimeWide();
        if (now - last_rx > SILENCE_US) {
            log_printf("CONNECT: the dealer went silent\n");
            break;
        }
        if (now - last_ping > PING_US) {
            if (ws_send(9, NULL, 0) < 0) break;
            last_ping = now;
        }
        if (pull_here) {
            pull_here = 0;
            pull_playback();
        }
        /* The devices again, at most every 3 s. */
        if (online && refresh_wanted && now - last_refresh > 3ll * 1000 * 1000) {
            refresh_wanted = 0;
            last_refresh = now;
            put_state(6);       /* PICKER_OPENED */
        }
        /* Publish what the UI plays, at most twice a second. */
        if (online && status_seq != status_sent_seq && now_ms() - sent_at_ms > 500) {
            status_sent_seq = status_seq;
            if (status_changed()) put_state(4);     /* PLAYER_STATE_CHANGED */
        }
    }
done:
    online = 0;
    tls_close(ws);
    ws = NULL;
    sceNetInetClose(ws_sock);
    ws_sock = -1;
}

static int connect_thread(SceSize args, void *argp)
{
    (void)args;
    (void)argp;
    int backoff = 2;
    while (!quit) {
        restart = 0;
        SceInt64 started = sceKernelGetSystemTimeWide();
        run_dealer();
        if (quit) break;
        /* A connection that lasted a while is a normal drop: retry soon. */
        if (sceKernelGetSystemTimeWide() - started > 60ll * 1000 * 1000) backoff = 2;
        if (!restart) log_printf("CONNECT: dealer connection closed, retrying in %d s\n", backoff);
        for (int i = 0; i < backoff * 10 && !quit && !restart; ++i) sceKernelDelayThread(100000);
        if (restart) {
            log_printf("CONNECT: the network is back; connecting again\n");
            backoff = 2;
        } else if (backoff < 60) {
            backoff *= 2;
        }
    }
    return 0;
}

/* ------------------------------------------------------------ public */

void connect_start(spotify_ctx *ctx, const char *name)
{
    if (thread >= 0) return;
    session = ctx;
    copy_text(device_name, sizeof device_name, name, strlen(name));
    quit = 0;
    we_are_active = 0;
    cluster_at_ms = 0;
    yielded = YIELD_NO;
    memset(&status_sent, 0, sizeof status_sent);
    if (cluster_lock < 0) cluster_lock = sceKernelCreateSema("cluster", 0, 1, 1, NULL);
    memset(&cluster_now, 0, sizeof cluster_now);
    ++cluster_seq;
    next_count = 0;
    ++next_seq;
    left_at = 0;
    tx_count = 0;
    tx_failed = pull_here = refresh_wanted = moving = known_count = 0;
    volume_hold_until = 0;
    tx_thread_id = sceKernelCreateThread("connect_tx", tx_thread, 0x30, 0x10000, 0, NULL);
    if (tx_thread_id >= 0) sceKernelStartThread(tx_thread_id, 0, NULL);
    thread = sceKernelCreateThread("connect", connect_thread, 0x30, 0x10000, 0, NULL);
    if (thread >= 0) sceKernelStartThread(thread, 0, NULL);
}

void connect_stop(void)
{
    if (thread < 0) return;
    quit = 1;
    mailbox_full = 0;
    play_tracks_busy = 0;
    /* Long enough for a request to end: it holds the Web API's lock. */
    SceUInt timeout = 20u * 1000u * 1000u;
    if (sceKernelWaitThreadEnd(thread, &timeout) < 0) sceKernelTerminateThread(thread);
    sceKernelDeleteThread(thread);
    thread = -1;
    if (tx_thread_id >= 0) {
        timeout = 20u * 1000u * 1000u;
        if (sceKernelWaitThreadEnd(tx_thread_id, &timeout) < 0) sceKernelTerminateThread(tx_thread_id);
        sceKernelDeleteThread(tx_thread_id);
        tx_thread_id = -1;
    }
    online = 0;
}

int connect_cluster_state(unsigned int *seq, connect_cluster *out)
{
    if (cluster_lock < 0 || *seq == cluster_seq) return 0;
    lock_cluster();
    *out = cluster_now;
    *seq = cluster_seq;
    unlock_cluster();
    return 1;
}

unsigned int connect_position(const connect_cluster *c)
{
    SceInt64 pos = c->position_ms;
    if (c->playing) pos += ((SceInt64)sceKernelGetSystemTimeWide() - c->position_at) / 1000;
    if (c->track.duration_ms && pos > (SceInt64)c->track.duration_ms) pos = c->track.duration_ms;
    return pos < 0 ? 0 : (unsigned int)pos;
}

int connect_next_songs(unsigned int *seq, connect_next *list, int *count)
{
    if (cluster_lock < 0 || *seq == next_seq || moving) return 0;
    lock_cluster();
    memcpy(list, next_now, sizeof next_now[0] * (size_t)next_count);
    *count = next_count;
    *seq = next_seq;
    unlock_cluster();
    return 1;
}

int connect_send_song(connect_tx_type type, const char *device_id, const char *context_uri,
                      const connect_next *song)
{
    if (thread < 0 || !online || strlen(song->track.id) != 22) return 0;
    tx_command c;
    memset(&c, 0, sizeof c);
    c.type = type;
    copy_text(c.device_id, sizeof c.device_id, device_id, strlen(device_id));
    copy_text(c.track_id, sizeof c.track_id, song->track.id, 22);
    copy_text(c.uid, sizeof c.uid, song->uid, strlen(song->uid));
    copy_text(c.provider, sizeof c.provider, song->provider, strlen(song->provider));
    copy_plain(c.context_uri, sizeof c.context_uri, (const uint8_t *)context_uri,
               strlen(context_uri));
    /* A song without a list is its own context. */
    if (!c.context_uri[0])
        snprintf(c.context_uri, sizeof c.context_uri, "spotify:track:%s", c.track_id);
    lock_cluster();
    const int room = tx_count < TX_QUEUE;
    if (room) {
        tx_queue[tx_count++] = c;
        if (type != CONNECT_TX_ADD) {
            cluster_now.track = song->track;
            cluster_now.has_details = song->has_details;
            memcpy(cluster_now.uid, c.uid, sizeof cluster_now.uid);
            cluster_now.position_ms = 0;
            cluster_now.position_at = sceKernelGetSystemTimeWide();
            cluster_now.playing = 1;
            ++cluster_seq;
        }
    }
    unlock_cluster();
    return room;
}

int connect_send_list(const char *device_id, const connect_list *list)
{
    if (thread < 0 || !online || list->count < 1) return 0;
    lock_cluster();
    const int room = tx_count < TX_QUEUE;
    if (room) {
        tx_command *c = &tx_queue[tx_count++];
        memset(c, 0, sizeof *c);
        c->type = CONNECT_TX_LIST;
        copy_text(c->device_id, sizeof c->device_id, device_id, strlen(device_id));
        tx_list = *list;
        memcpy(known_next, next_now, sizeof next_now[0] * (size_t)next_count);
        known_count = next_count;
        moving = 1;
    }
    unlock_cluster();
    return room;
}

int connect_send(connect_tx_type type, const char *device_id, int value)
{
    if (thread < 0 || !online) return 0;
    lock_cluster();
    tx_command *c = NULL;
    /* Only the last of several volume steps or seeks matters. */
    if (tx_count > 0 && (type == CONNECT_TX_VOLUME || type == CONNECT_TX_SEEK) &&
        tx_queue[tx_count - 1].type == type)
        c = &tx_queue[tx_count - 1];
    else if (tx_count < TX_QUEUE)
        c = &tx_queue[tx_count++];
    if (c) {
        connect_cluster *now = &cluster_now;
        memset(c, 0, sizeof *c);
        c->type = type;
        copy_text(c->device_id, sizeof c->device_id, device_id, strlen(device_id));
        c->value = value;
        switch (type) {
        case CONNECT_TX_PAUSE:
        case CONNECT_TX_RESUME:
            now->position_ms = connect_position(now);
            now->position_at = sceKernelGetSystemTimeWide();
            now->playing = type == CONNECT_TX_RESUME;
            break;
        case CONNECT_TX_SEEK:
            now->position_ms = (unsigned int)value;
            now->position_at = sceKernelGetSystemTimeWide();
            break;
        case CONNECT_TX_SHUFFLE:
            now->shuffle = value;
            break;
        case CONNECT_TX_REPEAT:
            now->repeat = value;
            break;
        case CONNECT_TX_VOLUME:
            for (int i = 0; i < now->device_count; ++i)
                if (!strcmp(now->devices[i].id, device_id)) now->devices[i].volume = value;
            volume_hold_until = sceKernelGetSystemTimeWide() + 2000000;
            break;
        default:
            break;
        }
        ++cluster_seq;
    }
    unlock_cluster();
    return c != NULL;
}

int connect_send_failed(void)
{
    const int failed = tx_failed;
    if (failed) tx_failed = 0;
    return failed;
}

void connect_watch(int on)
{
    watching = on;
}

void connect_refresh(void)
{
    refresh_wanted = 1;
}

void connect_restart(void)
{
    restart = 1;
}

int connect_online(void)
{
    return online;
}

int connect_poll(connect_command *out)
{
    if (!mailbox_full) return 0;
    *out = mailbox;
    mailbox_full = 0;
    return 1;
}

void connect_command_done(void)
{
    play_tracks_busy = 0;
}

void connect_report_next(const connect_upcoming *list, int count)
{
    if (cluster_lock < 0) cluster_lock = sceKernelCreateSema("cluster", 0, 1, 1, NULL);
    if (count > CONNECT_UPCOMING) count = CONNECT_UPCOMING;
    lock_cluster();
    memcpy(upcoming, list, sizeof upcoming[0] * (size_t)count);
    upcoming_count = count;
    ++upcoming_seq;
    unlock_cluster();
    ++status_seq;
}

void connect_report(const connect_status *s)
{
    if (memcmp(&status_now, s, sizeof *s) == 0) return;
    status_now = *s;
    ++status_seq;
}
