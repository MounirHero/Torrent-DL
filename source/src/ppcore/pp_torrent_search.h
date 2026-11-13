#ifndef PP_TORRENT_SEARCH_H
#define PP_TORRENT_SEARCH_H

typedef struct {
    char name[256];
    char magnet[512];
    char size[32];
    int seeds;
    int leech;
} pp_ts_result;

#define PP_TS_MAX_RESULTS 50

int pp_torrent_search(const char *query, pp_ts_result *out, int max_out);
/* v101.102: 1 se nell'ultima ricerca NESSUN provider ha risposto
 * (rete/DNS bloccati), 0 se almeno uno ha risposto. */
int pp_torrent_search_netfail(void);

#endif
