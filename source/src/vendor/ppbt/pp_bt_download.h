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

#ifdef __cplusplus
}
#endif

#endif

