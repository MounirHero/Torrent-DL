/* pp_game_patch_apply.h - PS Play v1.005: one XML game patch entry -> writes for the cheat engine (.pct records).
 * Same rules as ps5upload's xml_apply (payload/src/cheats.c, GPL-3.0-or-later): address = pattern match + Offset, or
 * the entry's offset from the module's load address; mask/bytes write the value; call writes at the call's target
 * (E8/E9 required); jump32 writes the cave (value + jmp back) first, then the hook; every write must lie inside the
 * module, and one failing line refuses the whole entry. Difference: patterns are searched in the game's eboot FILE
 * (decrypted dumps / fake-signed SELFs keep their segments in clear), streamed in 1 MB chunks, not in its memory. */
#ifndef PP_GAME_PATCH_APPLY_H
#define PP_GAME_PATCH_APPLY_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { uint64_t off; int len; uint8_t v[1024 + 5]; } pp_gp_rec;   /* off: from the module's load address */
/* Can this entry be used for this game (version and executable, eboot only)? 1 yes, 0 no + why. */
int pp_gp_applicable(const char *xml, int entry, const char *content_ver, const char *app_ver, char *why, size_t cap);
/* Resolve entry `entry` of the XML text (comments already stripped) against the eboot. Returns the record count
 * (> 0, *out malloc'd), or -1 with err: nothing must be written then. */
int pp_gp_resolve(const char *xml, int entry, const char *eboot_path, const char *content_ver, const char *app_ver,
                  pp_gp_rec **out, char *err, size_t cap);
#ifdef __cplusplus
}
#endif
#endif
