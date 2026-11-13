/* webkit_launcher.c - WebKit ProcessLauncher adapter for PS5
 *
 * Manages spawn of NKWebProcess.self (WebKit's child renderer process) via:
 *  1. socketpair() -- create IPC socket pair (UIProcess ↔ WebProcess)
 *  2. external-loader launch -- send NKWebProcess.self to elfldr, launch as process
 *  3. descriptor passing -- send connected socket fd via dup, fallback SCM_RIGHTS
 *  4. run loop integration -- pump sony_run_loop_cycle between events
 *
 * Architecture modeled on Pegasus DL+ browser (PPSA99998):
 *  "The project-owned ELF transport and ProcessLauncher adapter follow the qualified
 *   external-loader route. They retain separate logical WebKit IDs and authenticated
 *   OS PIDs; only owned control connections govern child lifetime."
 *
 * Status: SKELETON -- socketpair/dup/SCM_RIGHTS plumbing only
 * Next: integrate with WebKit's ProcessLauncher and IPC::Connection
 */

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define LOGP "/data/webkit/launcher.log"
static FILE *g_log;
static void lg(const char *fmt, ...)
{
    if (!g_log) return;
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log); fsync(fileno(g_log));
}

/* ===== STEP 1: socketpair() to create IPC channel ===== */
typedef struct {
    int ui_fd;      /* UIProcess (WebKit) side */
    int web_fd;     /* WebProcess side - to be passed to child */
} WebKitSocketPair;

static int webkit_socketpair_create(WebKitSocketPair *pair)
{
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) < 0) {
        lg("socketpair() failed: errno=%d", errno);
        return 0;
    }
    pair->ui_fd = fds[0];
    pair->web_fd = fds[1];
    lg("socketpair() OK: ui_fd=%d web_fd=%d", pair->ui_fd, pair->web_fd);
    return 1;
}

/* ===== STEP 2: Descriptor passing (dup + SCM_RIGHTS fallback) ===== */
typedef struct {
    uint8_t cmsg_buf[CMSG_SPACE(sizeof(int))];
} SCMRightsMsg;

/* Send fd to WebProcess via SCM_RIGHTS (fallback when dup fails) */
static int webkit_send_fd_scm_rights(int send_sock, int fd_to_send)
{
    struct iovec iov;
    char buf[1] = {0};
    iov.iov_base = buf;
    iov.iov_len = 1;

    struct msghdr msg;
    memset(&msg, 0, sizeof msg);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;

    SCMRightsMsg scm;
    msg.msg_control = scm.cmsg_buf;
    msg.msg_controllen = sizeof(scm.cmsg_buf);

    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &fd_to_send, sizeof(int));

    if (sendmsg(send_sock, &msg, 0) < 0) {
        lg("sendmsg(SCM_RIGHTS) failed: errno=%d", errno);
        return 0;
    }
    lg("sendmsg(SCM_RIGHTS) OK: fd=%d sent to socket %d", fd_to_send, send_sock);
    return 1;
}

/* Receive fd from UIProcess via SCM_RIGHTS */
static int webkit_recv_fd_scm_rights(int recv_sock)
{
    struct iovec iov;
    char buf[1];
    iov.iov_base = buf;
    iov.iov_len = 1;

    SCMRightsMsg scm;
    struct msghdr msg;
    memset(&msg, 0, sizeof msg);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = scm.cmsg_buf;
    msg.msg_controllen = sizeof(scm.cmsg_buf);

    if (recvmsg(recv_sock, &msg, 0) < 0) {
        lg("recvmsg(SCM_RIGHTS) failed: errno=%d", errno);
        return -1;
    }

    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
    if (!cmsg || cmsg->cmsg_type != SCM_RIGHTS) {
        lg("recvmsg: no SCM_RIGHTS data");
        return -1;
    }

    int fd = -1;
    memcpy(&fd, CMSG_DATA(cmsg), sizeof(int));
    lg("recvmsg(SCM_RIGHTS) OK: fd=%d received from socket %d", fd, recv_sock);
    return fd;
}

/* Pass descriptor via dup (primary), fallback to SCM_RIGHTS */
static int webkit_pass_fd_to_child(int parent_fd, int fd_to_pass)
{
    /* Try primary route: dup the fd (requires elevated perms) */
    int dup_fd = dup(fd_to_pass);
    if (dup_fd >= 0) {
        lg("dup(fd=%d) OK -> %d", fd_to_pass, dup_fd);
        return dup_fd;  /* Child gets this number */
    }

    if (errno == EPERM || errno == ENOSYS) {
        lg("dup failed (EPERM/ENOSYS), falling back to SCM_RIGHTS");
        return webkit_send_fd_scm_rights(parent_fd, fd_to_pass) ? 0 : -1;
    }

    lg("dup(fd=%d) failed: errno=%d", fd_to_pass, errno);
    return -1;
}

/* Set socket options: non-blocking, close-on-exec */
static int webkit_socket_config(int fd)
{
    int on = 1;
    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0) {
        lg("fcntl(FD_CLOEXEC) failed: errno=%d", errno);
        return 0;
    }
    if (ioctl(fd, FIONBIO, &on) < 0) {
        lg("ioctl(FIONBIO) failed: errno=%d (but continuing)", errno);
        /* Not fatal -- continue anyway */
    }
    lg("socket config OK: close-on-exec set, NBIO set");
    return 1;
}

/* ===== STEP 3: Launch NKWebProcess via external-loader (SKELETON) ===== */
/* In real impl, this sends NKWebProcess.self to elfldr (9021) and waits for process */
static int webkit_launch_webprocess_elf_transport(const char *web_process_path,
                                                   int ipc_fd)
{
    lg("webkit_launch_webprocess_elf_transport:");
    lg("  web_process_path=%s", web_process_path);
    lg("  ipc_fd=%d", ipc_fd);

    /* SKELETON: just log the intent
     * Real impl:
     *  1. Open socket to elfldr (127.0.0.1:9021 or similar)
     *  2. Send WebProcess.self binary + IPC fd + launch params
     *  3. elfldr spawns it, returns child PID
     *  4. UIProcess gets PID, connects IPC::Connection
     */

    lg("  [SKELETON] would send NKWebProcess.self to elfldr 9021 with ipc_fd=%d",
       ipc_fd);
    lg("  [SKELETON] elfldr would spawn process and return PID");
    lg("  [SKELETON] UIProcess would establish IPC::Connection on ipc_fd");

    /* For now, return dummy PID (won't actually work) */
    return -1;  /* Fail intentionally -- skeleton only */
}

/* ===== STEP 4: Integrate with WebKit's event loop ===== */

/* Stub: sony_run_loop_cycle will be provided by WebKit integration
 * This skeleton cannot link WebKit yet, so we stub it.
 */
int sony_run_loop_cycle(void)
{
    return 0;  /* Skeleton: no-op */
}

int webkit_launcher_pump_cycle(void)
{
    /* Called repeatedly from main event loop to:
     *  1. Process IPC messages on the connected WebProcess sockets
     *  2. Pump WebKit's run loop (sony_run_loop_cycle)
     *  3. Handle process lifetime (detect crashes, cleanup)
     */

    int rc = sony_run_loop_cycle();
    /* lg("run_loop_cycle: rc=%08x", rc); */  /* Too chatty for every frame */
    return rc;
}

/* ===== PUBLIC API ===== */

/* Called once at app startup to establish WebProcess */
int webkit_launcher_spawn(const char *web_process_path)
{
    mkdir("/data/webkit", 0777);
    g_log = fopen(LOGP, "w");

    lg("webkit_launcher_spawn: starting");
    lg("  web_process_path=%s", web_process_path);

    /* Step 1: Create IPC socket pair */
    WebKitSocketPair pair;
    if (!webkit_socketpair_create(&pair)) {
        lg("FAIL: socketpair");
        return 0;
    }

    /* Step 2: Configure sockets (NBIO, close-on-exec) */
    if (!webkit_socket_config(pair.ui_fd) || !webkit_socket_config(pair.web_fd)) {
        lg("WARN: socket config had issues, continuing");
    }

    /* Step 3: Pass WebProcess's fd via descriptor passing (dup / SCM_RIGHTS) */
    int child_fd = webkit_pass_fd_to_child(pair.ui_fd, pair.web_fd);
    if (child_fd < 0) {
        lg("FAIL: descriptor passing");
        close(pair.ui_fd);
        close(pair.web_fd);
        return 0;
    }

    /* Step 4: Launch WebProcess via external-loader (elfldr) */
    int pid = webkit_launch_webprocess_elf_transport(web_process_path, pair.web_fd);
    if (pid <= 0) {
        lg("FAIL: launch via ELF transport (this is expected in skeleton)");
        lg("NEXT: integrate real elfldr launch + IPC::Connection binding");
        /* For now, just log and return fail */
        close(pair.ui_fd);
        close(pair.web_fd);
        return 0;
    }

    /* Success: UIProcess holds pair.ui_fd for IPC::Connection */
    lg("webkit_launcher_spawn: SUCCESS - WebProcess pid=%d, ui_ipc_fd=%d", pid,
       pair.ui_fd);
    lg("  WebProcess will receive fd=%d for its socket", child_fd);

    return pid;
}

/* Called repeatedly in the main event loop */
int webkit_launcher_pump(void)
{
    return webkit_launcher_pump_cycle();
}
