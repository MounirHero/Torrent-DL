#ifndef PP_SPONSORBLOCK_H
#define PP_SPONSORBLOCK_H
typedef struct { double start_sec; double end_sec; char category[32]; } sponsor_segment_t;
int sponsorblock_get_segments(const char *video_id, sponsor_segment_t **segments, int *count);
int sponsorblock_should_skip(const sponsor_segment_t *segments, int count, double current_sec, double *skip_to);
void sponsorblock_free_segments(sponsor_segment_t *segments);

/* v101.99: integrazione player + toggle WebUI */
extern int g_sb_enabled;
void pp_sb_prime(const char *url);
int  pp_sb_poll(double pos_sec, double *skip_to);
#endif
