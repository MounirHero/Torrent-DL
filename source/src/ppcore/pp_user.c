/* v8.99: the user the app acts for. PS Play opened by the relaunch service (after a game) is started by a process, not
 * by a person: sceUserServiceGetInitialUser then gives no user (an earlier log had "user 0xffffffff"), so the pad, the
 * on-screen keyboard and the microphone were opened for nobody - the app drew but ignored the controller.
 * Order: initial user, foreground user, first logged-in user. *source tells which one ("initial", "foreground",
 * "login" or "none"). */
#include <stdint.h>
#include <string.h>

int sceUserServiceGetInitialUser(int32_t *user);
int sceUserServiceGetForegroundUser(int32_t *user);
int sceUserServiceGetLoginUserIdList(int32_t *users);

static int pp_user_valid(int32_t u) { return u != -1 && u != 0 && u != 0xFF && u != 0xFE; }

int pp_user_id(const char **source)
{
    int32_t u = -1;
    if (sceUserServiceGetInitialUser(&u) == 0 && pp_user_valid(u)) { if (source) *source = "initial"; return u; }
    u = -1;
    if (sceUserServiceGetForegroundUser(&u) == 0 && pp_user_valid(u)) { if (source) *source = "foreground"; return u; }
    int32_t list[8];
    memset(list, 0xFF, sizeof list);
    if (sceUserServiceGetLoginUserIdList(list) == 0)
        for (int i = 0; i < 4; i++)
            if (pp_user_valid(list[i])) { if (source) *source = "login"; return list[i]; }
    if (source) *source = "none";
    return -1;
}
