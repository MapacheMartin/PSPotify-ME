#ifndef SPOTIFY_CONNECT_H
#define SPOTIFY_CONNECT_H
/* Spotify Connect: the PSP shows up as a device in the Spotify apps, which
 * can then start playback on it, transfer what they are playing, and pause,
 * skip, seek, shuffle or change the volume. A background thread keeps the
 * dealer websocket open and publishes this device's state to connect-state;
 * the UI thread takes the commands and reports what it plays. */
#include "session.h"
#include "webapi.h"

/* A song of the playing device's queue. uid and provider are Spotify's. */
#define CONNECT_NEXT_MAX 80
/* An entry's name in its list: 16 to 32 characters, 80 for a recommendation. */
#define CONNECT_UID 160
/* Where a song in the queue comes from. */
enum { CONNECT_FROM_LIST, CONNECT_FROM_USER, CONNECT_FROM_SPOTIFY };    /* the last: recommended */
typedef struct {
    spotify_track track;    /* the name may be empty until has_details */
    char uid[CONNECT_UID];
    char provider[12];      /* "queue": added by hand */
    uint8_t has_details, tries;
    short place;            /* how many "next" lead to it, less one */
} connect_next;

typedef enum {
    CONNECT_PLAY,           /* tracks/count/index; position_ms, paused; next */
    CONNECT_PAUSE,
    CONNECT_RESUME,
    CONNECT_NEXT,           /* track.id set: jump to that song; value: its key or -1 */
    CONNECT_ADD,            /* track: plays after this one */
    CONNECT_PREV,
    CONNECT_SEEK,           /* value: ms */
    CONNECT_SHUFFLE,        /* value: 0/1 */
    CONNECT_REPEAT_CONTEXT, /* value: 0/1 */
    CONNECT_REPEAT_TRACK,   /* value: 0/1 */
    CONNECT_VOLUME,         /* value: 0-100 */
    CONNECT_RELEASE         /* another device took over playback */
} connect_command_type;

typedef struct {
    connect_command_type type;
    int value;
    /* CONNECT_PLAY: valid until connect_command_done() */
    const spotify_track *tracks;
    int count, index, position_ms, paused;
    /* Music moved here: what the other device would have played next, in its
     * order. Some or all of it may not be in tracks. */
    const connect_next *next;
    int next_count;         /* -1: not known */
    char uid[CONNECT_UID];  /* the song's in that device's list; may be empty */
    int recommended;        /* the song is one of Spotify's recommendations */
    int shuffle, repeat;    /* -1: leave as is */
    char context_uri[96];
    spotify_track track;    /* CONNECT_NEXT, CONNECT_ADD */
} connect_command;

/* What the UI is playing, sent to the Spotify apps when it changes. */
typedef struct {
    int active;             /* a track is loaded (playing or paused) */
    int playing;
    char track_id[24], uid[CONNECT_UID];
    int from;               /* CONNECT_FROM_ */
    char context_uri[96];
    unsigned int position_ms, duration_ms;
    int shuffle, repeat, volume;
} connect_status;

/* The other way round: the PSP as the remote of another device. */
#define CONNECT_DEVICES 5

typedef struct {
    char id[72];
    char name[44];          /* UTF-8 */
    int volume;             /* 0-100 */
    int can_volume;         /* its volume can be changed from here */
} connect_device;

/* The devices of the account and what they play. The position is right at
 * the system time position_at and moves on while playing. */
typedef struct {
    connect_device devices[CONNECT_DEVICES];    /* the playing one first; not this PSP */
    int device_count;
    int other_active;       /* devices[0] is the one that plays (or is paused) */
    int self_active;        /* this PSP is */
    spotify_track track;    /* id empty: not a song (a podcast), or nothing */
    int has_details;        /* track's cover and album are known */
    char uid[CONNECT_UID];  /* the song's */
    int recommended;        /* the song is one of Spotify's recommendations */
    char revision[24];      /* of its queue: a number, to change it */
    char context_uri[96];
    int playing, shuffle, repeat;
    unsigned int position_ms;
    SceInt64 position_at;
} connect_cluster;

/* A song of this PSP's queue, for the apps. key comes back in CONNECT_NEXT. */
#define CONNECT_UPCOMING 50
typedef struct {
    char id[24], uid[CONNECT_UID];
    int key, from;
} connect_upcoming;

/* This PSP's music for another device: the song that plays and those after
 * it. whole: they are just how context_uri goes on, or recommendations (see
 * build_handover), so Spotify can move it. */
#define CONNECT_LIST_MAX 200
typedef struct {
    char context_uri[96];   /* where they come from; may be empty */
    char ids[CONNECT_LIST_MAX][24];
    int count, position_ms, paused, repeat, whole;
} connect_list;

typedef enum {
    CONNECT_TX_TRANSFER,    /* play on device_id; "" for this PSP */
    CONNECT_TX_PAUSE,
    CONNECT_TX_RESUME,
    CONNECT_TX_NEXT,
    CONNECT_TX_PREV,
    CONNECT_TX_SEEK,        /* value: ms */
    CONNECT_TX_SHUFFLE,     /* value: 0/1 */
    CONNECT_TX_REPEAT,      /* value: 0 off, 1 context, 2 track */
    CONNECT_TX_VOLUME,      /* value: 0-100 */
    /* with connect_send_song: */
    CONNECT_TX_PLAY,        /* a song of a context */
    CONNECT_TX_SKIP_TO,     /* a song of that device's queue */
    CONNECT_TX_ADD,         /* add a song to that device's queue */
    CONNECT_TX_QUEUE,       /* connect_send_list's songs as its whole queue */
    /* with connect_send_list: */
    CONNECT_TX_LIST
} connect_tx_type;

/* UI thread: copies the state when it changed since *seq. Returns 1 then. */
int connect_cluster_state(unsigned int *seq, connect_cluster *out);
/* Now, from position_ms and position_at. */
unsigned int connect_position(const connect_cluster *c);
/* UI thread: sends a command in the background; the state shows the
 * expected result at once. Returns 0 when not online or too many wait. */
int connect_send(connect_tx_type type, const char *device_id, int value);
int connect_send_song(connect_tx_type type, const char *device_id, const char *context_uri,
                      const connect_next *song);
/* Moves this PSP's music, with its queue, to another device. */
int connect_send_list(const char *device_id, const connect_list *list);
/* UI thread: copies what plays next (CONNECT_NEXT_MAX entries) when it
 * changed since *seq. Returns 1 then. */
int connect_next_songs(unsigned int *seq, connect_next *list, int *count);
/* UI thread: once after a command failed, 1; 2 when it was shuffle, which
 * Spotify refuses for its own recommendations. */
int connect_send_failed(void);
/* UI thread: 1 while the PSP is a remote (keeps the song's details current). */
void connect_watch(int on);
/* Asks Spotify for the device list again. */
void connect_refresh(void);

void connect_start(spotify_ctx *ctx, const char *device_name);
void connect_stop(void);
/* The network came back: connect again at once (no effect when stopped). */
void connect_restart(void);
/* 1 while the device is registered and reachable from the apps. */
int connect_online(void);
/* UI thread: takes the next command, if any. */
int connect_poll(connect_command *out);
/* UI thread: a CONNECT_PLAY command's tracks are no longer needed. */
void connect_command_done(void);
/* UI thread, every frame: what is playing now. */
void connect_report(const connect_status *status);
/* UI thread, when it changed: what plays next here. */
void connect_report_next(const connect_upcoming *list, int count);

#endif
