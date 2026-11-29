#ifndef PP_BT_DOWNLOAD_H
#define PP_BT_DOWNLOAD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char name[256];
    int status;        /* 0=idle 1=downloading 2=ready 3=playing 4=finished 5=error */
    int progress;      /* 0-100 */
    int peers_connected;
    int pieces_done;
    int pieces_total;
    int ready_percent; /* percentuale contigua dall'inizio */
    float down_speed_kbps;
    char stream_path[512];
    char error_msg[256];
    char last_log[200];  /* ultimo evento motore (diagnostica live) */
    int  paused;       /* 1 = download in pausa (stato conservato) */
    int  await_pick;   /* Torrent & DL: paused until its files are chosen */
    int  seq;          /* pieces in order */
} pp_bt_dl_status;

int  pp_bt_dl_start_magnet(const char *magnet, const char *download_dir);
int  pp_bt_dl_start_torrent_file(const char *torrent_path, const char *download_dir);
void pp_bt_dl_stop(void);
void pp_bt_dl_pause(int on);          /* 1=pausa 0=riprendi (stato in RAM) */
int  pp_bt_dl_is_paused(void);
/* sessione persistente: magnet dell'ultimo download (sopravvive al riavvio) */
void pp_bt_dl_save_session(const char *magnet, const char *name);
int  pp_bt_dl_saved_session(char *magnet, size_t msz, char *name, size_t nsz);
void pp_bt_dl_clear_saved_session(void);
void pp_bt_dl_poll(pp_bt_dl_status *out);

int  pp_bt_dl_file_count(void);
void pp_bt_dl_file_name(int idx, char *out, size_t out_len);
uint64_t pp_bt_dl_file_size(int idx);
int  pp_bt_dl_select_file(int idx);  /* -1 = auto (piu grande video) */
const char *pp_bt_dl_stream_path(void);
/* v3: API multi-slot (download contemporanei) */
int  pp_bt_dl_slots_active(void);
int  pp_bt_dl_slot_status(int slot, pp_bt_dl_status *st);
void pp_bt_dl_slot_pause(int slot, int on);
void pp_bt_dl_slot_stop(int slot);
const char *pp_bt_dl_slot_stream_path(int slot);
void pp_bt_dl_set_stream_pos(int slot, long long byte_pos); /* v8.05: posizione del player */
void pp_bt_dl_seed_pause(int on); /* v8.06: upload fermo mentre si guarda */
void pp_bt_dl_last_error(char *out, size_t cap); /* b47: why the last start failed ("" if it did not) */
int pp_bt_dl_range_ready(int slot, long long off, long long len); /* v8.11 */
int  pp_bt_dl_slot_dest_dir(int slot, char *out, size_t cap);

/* What a torrent's detail panel shows (Torrent & DL): sizes, upload, ratio, the pieces as a map, the fastest peers
 * and the files. Filled with the slot's status by the poller; read from the copy, never from libtransmission. */
#define PP_BT_SLOTS 5       /* torrents at once (Torrent & DL; was 3) */
#define PP_BT_MAP_CELLS 600 /* the piece map: one cell per piece, or per run of pieces past 600 */
#define PP_BT_DET_PEERS 5
#define PP_BT_DET_FILES 8
typedef struct {
    long long size, have;     /* bytes wanted / verified + unchecked */
    float up_kbps;
    int ratio_x100;           /* -1 = none yet */
    int eta_s;                /* < 0 = unknown */
    int peers_conn, peers_send;
    int has_meta;             /* 0 = a magnet still fetching the torrent's details */
    int elapsed_s;            /* time spent downloading it (libtransmission's, kept in its resume file) */
    int pieces, piece_kb;
    char map[PP_BT_MAP_CELLS + 1]; /* '2' have, '1' part of it, '0' none; as many cells as min(pieces, 600) */
    int npeers;
    struct { char addr[48]; char client[48]; float kbps; int pct; } peer[PP_BT_DET_PEERS];
    int nfiles, files_total;  /* shown / all (padding files of hybrid torrents left out of both) */
    struct { char name[200]; long long size; int pct; int wanted; } file[PP_BT_DET_FILES];
} pp_bt_dl_detail;
int  pp_bt_dl_slot_detail(int slot, pp_bt_dl_detail *d); /* 0 = filled, -1 = no torrent in the slot */
/* Torrent & DL: start again the torrents the service had when it stopped (its list, or the first time the torrents
 * libtransmission saved progress for in the last two days). Call once when the service starts. Returns how many. */
int  pp_bt_dl_restore(void);
/* Torrent & DL: how a new torrent starts (pieces in order; wait for its files to be chosen) */
void pp_bt_dl_set_defaults(int seq, int pick);
/* every file of a torrent, to choose them: index (libtransmission's), wanted, priority (-1 low, 0 normal, 1 high) */
typedef struct { int index; char name[200]; long long size; int pct; int wanted; int priority; } pp_bt_dl_file;
int  pp_bt_dl_slot_files(int slot, pp_bt_dl_file *out, int max);   /* how many, -1 = no torrent in the slot */
void pp_bt_dl_slot_file_set(int slot, int idx, int mode);         /* mode 0 skip, 1 low, 2 normal, 3 high; idx -1 = all */
void pp_bt_dl_slot_seq(int slot, int on);

#ifdef __cplusplus
}
#endif

#endif

