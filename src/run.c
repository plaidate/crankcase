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
