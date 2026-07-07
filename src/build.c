// build.c — threaded project build: make if a Makefile exists, else pdc
#include "crankcase.h"
#include "editor.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>

static void *build_main(void *arg)
{
    (void)arg;
    CcProject *p = &app.project;
    char cmd[CC_PATH_MAX * 3];

    if (p->hasMakefile) {
        snprintf(cmd, sizeof cmd, "cd \"%s\" && make 2>&1", p->root);
    } else {
        snprintf(cmd, sizeof cmd, "cd \"%s\" && \"%s/bin/pdc\" source \"%s.pdx\" 2>&1",
                 p->root, app.sdkPath, p->name);
    }

    cc_console_log("$ %s", cmd);
    FILE *pipe = popen(cmd, "r");
    if (!pipe) {
        cc_console_log("build FAILED: cannot spawn shell");
        app.buildState = BUILD_FAIL;
        return NULL;
    }

    char line[CC_CON_COLS];
    while (fgets(line, sizeof line, pipe)) cc_console_log("%s", line);

    int rc = pclose(pipe);
    bool ok = (rc != -1) && WIFEXITED(rc) && (WEXITSTATUS(rc) == 0);
    if (ok) cc_console_log("build succeeded");
    else cc_console_log("build FAILED (exit %d)", (rc != -1 && WIFEXITED(rc)) ? WEXITSTATUS(rc) : rc);
    app.buildState = ok ? BUILD_OK : BUILD_FAIL;
    return NULL;
}

void cc_build_start(void)
{
    if (app.buildState == BUILD_RUNNING) return;
    if (!app.project.open) {
        cc_console_log("no project open");
        return;
    }
    if (!app.project.hasMakefile && !app.project.hasSource) {
        cc_console_log("nothing to build: no Makefile and no source/ directory");
        app.buildState = BUILD_FAIL;
        return;
    }

    cc_tabs_save_all();   // main thread; save any dirty editors before building

    app.buildState = BUILD_RUNNING;
    pthread_t th;
    pthread_create(&th, NULL, build_main, NULL);
    pthread_detach(th);
}
