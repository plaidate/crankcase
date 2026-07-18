// run.c — simulator launch/stop and the native folder-picker dialog
// Simulator launch uses the SDK-3.0.6-safe form: open <Simulator.app> --args <pdx>
#include "crankcase.h"
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// newest .pdx in the project root
static bool find_pdx(char *out, size_t cap)
{
    CcProject *p = &app.project;
    char best[CC_PATH_MAX] = "";
    time_t bestTime = 0;

    DIR *d = opendir(p->root);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            size_t len = strlen(de->d_name);
            if (len < 5 || strcasecmp(de->d_name + len - 4, ".pdx") != 0) continue;
            char full[CC_PATH_MAX];
            snprintf(full, sizeof full, "%s/%s", p->root, de->d_name);
            struct stat st;
            if (stat(full, &st) == 0 && st.st_mtime >= bestTime) {
                bestTime = st.st_mtime;
                strncpy(best, full, sizeof best - 1);
            }
        }
        closedir(d);
    }
    if (!best[0]) return false;
    strncpy(out, best, cap - 1);
    out[cap - 1] = '\0';
    return true;
}

void cc_run_simulator(void)
{
    if (!app.project.open) {
        cc_console_log("no project open");
        return;
    }
    char pdx[CC_PATH_MAX];
    if (!find_pdx(pdx, sizeof pdx)) {
        cc_console_log("no .pdx found in project root — build first");
        return;
    }
    char abspdx[PATH_MAX];
    if (!realpath(pdx, abspdx)) strncpy(abspdx, pdx, sizeof abspdx - 1);

    char cmd[CC_PATH_MAX * 3];
    snprintf(cmd, sizeof cmd, "open \"%s/bin/Playdate Simulator.app\" --args \"%s\"",
             app.sdkPath, abspdx);
    cc_console_log("$ %s", cmd);
    int rc = system(cmd);
    if (rc != 0) cc_console_log("simulator launch FAILED (exit %d)", rc);
}

void cc_stop_simulator(void)
{
    // pkill -x matches the kernel's 16-char-truncated proc name, so the full
    // "Playdate Simulator" never matches; quit gracefully via AppleScript and
    // fall back to pkill -f on the bundle binary path (won't hit crashpad_handler)
    cc_console_log("stopping Playdate Simulator");
    system("(osascript -e 'quit app \"Playdate Simulator\"' 2>/dev/null"
           " || pkill -f \"MacOS/Playdate Simulator\" 2>/dev/null) &");
}

// --- folder picker: osascript in a worker thread so the UI keeps rendering ---

static pthread_mutex_t dlgMx = PTHREAD_MUTEX_INITIALIZER;
static char dlgResult[CC_PATH_MAX];
static bool dlgReady = false;
static bool dlgRunning = false;

static void *dialog_main(void *arg)
{
    (void)arg;
    FILE *p = popen("osascript -e 'POSIX path of (choose folder with prompt "
                    "\"Open Playdate project\")' 2>/dev/null", "r");
    char buf[CC_PATH_MAX] = "";
    if (p) {
        if (fgets(buf, sizeof buf, p)) {
            char *nl = strpbrk(buf, "\r\n");
            if (nl) *nl = '\0';
        }
        pclose(p);
    }
    pthread_mutex_lock(&dlgMx);
    strncpy(dlgResult, buf, sizeof dlgResult - 1);
    dlgReady = true;
    dlgRunning = false;
    pthread_mutex_unlock(&dlgMx);
    return NULL;
}

void cc_open_dialog_start(void)
{
    pthread_mutex_lock(&dlgMx);
    bool busy = dlgRunning;
    if (!busy) { dlgRunning = true; dlgReady = false; }
    pthread_mutex_unlock(&dlgMx);
    if (busy) return;

    pthread_t th;
    pthread_create(&th, NULL, dialog_main, NULL);
    pthread_detach(th);
}

bool cc_open_dialog_poll(char *out, size_t cap)
{
    bool got = false;
    pthread_mutex_lock(&dlgMx);
    if (dlgReady) {
        dlgReady = false;
        if (dlgResult[0]) {
            strncpy(out, dlgResult, cap - 1);
            out[cap - 1] = '\0';
            got = true;
        }
    }
    pthread_mutex_unlock(&dlgMx);
    return got;
}

// --- device: mount a connected Playdate's data disk and copy the pdx over ------

// find the Playdate serial port (/dev/cu.usbmodemPDU*); false if none present
static bool find_device_port(char *out, size_t cap)
{
    DIR *d = opendir("/dev");
    if (!d) return false;
    char found[CC_PATH_MAX] = "";
    struct dirent *de;
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, "cu.usbmodemPDU", 14) == 0) {
            snprintf(found, sizeof found, "/dev/%s", de->d_name);
            break;
        }
    }
    closedir(d);
    if (!found[0]) return false;
    strncpy(out, found, cap - 1);
    out[cap - 1] = '\0';
    return true;
}

// worker: pdutil datadisk -> wait for the mount -> copy the pdx into Games/.
// The user ejects the PLAYDATE disk to leave data mode and launch the game
// (auto-eject + run is deliberately not automated: it is fragile and untested).
static void *deploy_main(void *arg)
{
    char *pdx = arg;    // heap-duped absolute path, freed here
    char port[CC_PATH_MAX];
    if (!find_device_port(port, sizeof port)) {
        cc_console_log("no Playdate found — connect it via USB and unlock it,");
        cc_console_log("  then press Device again (looking for /dev/cu.usbmodemPDU*)");
        free(pdx);
        return NULL;
    }
    cc_console_log("Playdate on %s", port);
    char cmd[CC_PATH_MAX * 4];
    snprintf(cmd, sizeof cmd,
        "\"%s/bin/pdutil\" \"%s\" datadisk 2>&1 && "
        "for i in $(seq 1 20); do [ -d /Volumes/PLAYDATE/Games ] && break; sleep 0.5; done && "
        "cp \"%s\" /Volumes/PLAYDATE/Games/ 2>&1 && "
        "echo 'copied to device — eject the PLAYDATE disk to launch it'",
        app.sdkPath, port, pdx);
    cc_console_log("$ %s", cmd);
    FILE *pipe = popen(cmd, "r");
    if (pipe) {
        char line[CC_CON_COLS];
        while (fgets(line, sizeof line, pipe)) cc_console_log("%s", line);
        if (pclose(pipe) != 0) cc_console_log("device deploy did not complete cleanly");
    } else {
        cc_console_log("device deploy FAILED: cannot spawn shell");
    }
    free(pdx);
    return NULL;
}

void cc_device_deploy(void)
{
    if (!app.project.open) { cc_console_log("no project open"); return; }
    char pdx[CC_PATH_MAX];
    if (!find_pdx(pdx, sizeof pdx)) {
        cc_console_log("no .pdx found in project root — build first");
        return;
    }
    char abspdx[PATH_MAX];
    if (!realpath(pdx, abspdx)) strncpy(abspdx, pdx, sizeof abspdx - 1);
    char *dup = strdup(abspdx);
    if (!dup) return;
    pthread_t th;
    pthread_create(&th, NULL, deploy_main, dup);
    pthread_detach(th);
}
