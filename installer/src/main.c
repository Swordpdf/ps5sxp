/* PS5SXP Installer: a payload ELF, separate from the PS5SXP Helper.
 *
 * Sent by hand (the launch block empty), it installs the latest release from GitHub when it is newer than what is installed
 * (install.c), then leaves. Sent by PS5SXP for an update (INSTALLER_LAUNCH_RELAUNCH in launch.h), it first waits until PS5SXP is
 * gone, and starts it again when the install went through or there was nothing to install.
 * Sent by PS5SXP at its start (INSTALLER_LAUNCH_LOGGER) it installs nothing: it stays running as the logger, and sends each
 * session's report when PS5SXP closes (logger.c). A copy sent by hand becomes the logger too, once it has installed.
 * Switches (empty files in /data/PS5SXP-Installer): no-install, reinstall (used once), no-log-upload (no logger: the menu's
 * "Session logs" writes it), send-shelf-logs. */
#include "config.h"
#include "fsx.h"
#include "install.h"
#include "launch.h"
#include "log.h"
#include "logger.h"
#include "paths.h"
#include "plat.h"
#include "tls.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Filled in by PS5SXP in the ELF it sends (launch.h); all zeros but the marker in the file. In .data, never optimized
 * away, and read through volatile: the compiler can't know its bytes change before the program starts. */
__attribute__((used, aligned(16))) volatile installer_launch g_launch = {INSTALLER_LAUNCH_MARKER, 0, 0, 0, 0, "", ""};

static void printable(char *s, size_t size) {
  s[size - 1] = '\0';
  for (char *p = s; *p; p++)
    if ((unsigned char)*p < 0x20 || (unsigned char)*p >= 0x7f)
      *p = '?';
}

/* 1 when PS5SXP filled the block in (a copy in *out), 0 when it is the file's own. */
static int read_launch(installer_launch *out) {
  memset(out, 0, sizeof(*out));
  const volatile unsigned char *src = (const volatile unsigned char *)&g_launch;
  unsigned char *dst = (unsigned char *)out;
  for (size_t i = 0; i < sizeof(*out); i++)
    dst[i] = src[i];
  if (out->magic != INSTALLER_LAUNCH_MAGIC)
    return 0;
  if (out->size != sizeof(installer_launch)) {
    log_line("launch block: size %u, this installer knows %zu: ignored", (unsigned)out->size, sizeof(installer_launch));
    return 0;
  }
  printable(out->app_tag, sizeof(out->app_tag));
  printable(out->expect_tag, sizeof(out->expect_tag));
  return 1;
}

/* PS5SXP started the installer and closes itself: waits until its process is gone and the shell no longer has it
 * as the running app. 0 when it is gone, -1 when it is still there after the time allowed. */
static int wait_for_app(pid_t pid) {
  const char *t = plat_test_env("PS5SXP_TEST_EXIT_WAIT");
  const uint64_t limit_ms = (uint64_t)(t ? strtol(t, NULL, 10) : APP_EXIT_WAIT_SECONDS) * 1000u;
  const uint64_t start = mono_ms();
  int told = 0;
  for (;;) {
    const int alive = plat_pid_alive(pid);
    const int shell = plat_app_running();
    if (alive != 1 && shell != 1) {
      log_line("PS5SXP (pid %d) has closed after %.1f s (process %s, shell %s)", (int)pid,
               (double)(mono_ms() - start) / 1000.0, alive == 0 ? "gone" : "unknown",
               shell == 0 ? "has another app or none" : "can't be asked");
      return 0;
    }
    const uint64_t waited = mono_ms() - start;
    if (waited >= limit_ms)
      return -1;
    if (!told && waited >= 3000) {
      told = 1;
      notify("PS5SXP Installer: waiting for PS5SXP to close...");
    }
    sleep_ms(500);
  }
}

int main(int argc, char **argv) {
  (void)argc;
  (void)argv;
  plat_init();
  if (paths_init() != 0) {
    plat_notify_text("PS5SXP Installer can't start: a path is too long");
    return 1;
  }
  if (fs_mkdirs(g_p.work, 0777) != 0) {
    char msg[600];
    snprintf(msg, sizeof(msg), "PS5SXP Installer can't write to /data (%s)", err_get());
    plat_notify_text(msg);
    return 1;
  }
  /* Our folders must be real folders: a link would send our writes and clean-ups somewhere else. */
  {
    const char *const own[] = {g_p.work, g_p.download, g_p.staging, g_p.backup, g_p.rollback, g_p.notes, g_p.outbox};
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); i++) {
      struct stat st;
      if (lstat(own[i], &st) == 0 && !S_ISDIR(st.st_mode)) {
        char msg[PATH_LEN + 160];
        snprintf(msg, sizeof(msg),
                 "PS5SXP Installer: %s is a link or a file, not a folder. Remove it, then send the installer again.",
                 own[i]);
        plat_notify_text(msg);
        return 1;
      }
    }
  }
  log_line("---- %s %s%s started (pid %d)", INSTALLER_NAME, INSTALLER_VERSION, INSTALLER_VARIANT, (int)getpid());

  installer_launch launch;
  const int from_app = read_launch(&launch);
  const int logger_only = from_app && (launch.flags & INSTALLER_LAUNCH_LOGGER);
  const int relaunch = from_app && !logger_only && (launch.flags & INSTALLER_LAUNCH_RELAUNCH);
  if (from_app)
    log_line("started by PS5SXP %s (pid %d) %s%s%s", launch.app_tag[0] ? launch.app_tag : "(no tag)",
             (int)launch.app_pid, logger_only ? "as its session logger" : "for an update",
             launch.expect_tag[0] ? "; the shelf showed " : "", launch.expect_tag);

  if (logger_only && fs_exists(g_p.no_log_upload)) {
    log_line("---- done (the logger is switched off: %s)", g_p.no_log_upload);
    return 0;
  }

  int rc = INSTALL_NOTHING;
  const int tls_ok = tls_global_init() == 0;
  if (!tls_ok) {
    notify("PS5SXP Installer: %s", err_get());
    rc = INSTALL_FAILED;
  } else if (logger_only) {
    log_line("install: not this time (PS5SXP sent this copy as its session logger)");
  } else if (from_app && launch.app_pid > 0 && wait_for_app((pid_t)launch.app_pid) != 0) {
    notify("PS5SXP didn't close, so nothing was installed: close it, then try the update again");
    log_line("PS5SXP (pid %d) still runs after the time allowed: no install", (int)launch.app_pid);
    rc = INSTALL_FAILED;
  } else {
    rc = install_run();
  }

  if (relaunch && (rc == INSTALL_DONE || rc == INSTALL_NOTHING)) {
    notify("Starting PS5SXP...");
    char why[200];
    const int lr = plat_launch_app(why, sizeof(why));
    log_line("start PS5SXP: %s%s", why, lr == 0 ? "" : " (failed)");
    if (lr != 0)
      notify("PS5SXP Installer: PS5SXP couldn't be started (%s): start it from the home screen", why);
  } else if (relaunch) {
    log_line("PS5SXP is not started again: the update didn't go through (see above)");
  }

  if (plat_test_env("PS5SXP_TEST_NO_LOGGER")) {
    log_line("---- done (host test: no logger)");
    if (tls_ok)
      tls_global_free();
    return 0;
  }
  int lfd = -1;
  const int lk = fs_lock(g_p.logger_lock, &lfd);
  if (lk == 0) {
    logger_run();
    fs_unlock(lfd);
  } else if (lk == 1) {
    log_line("logger: another copy is already running");
  } else {
    log_line("logger: %s", err_get());
  }
  log_line("---- done");
  if (tls_ok)
    tls_global_free();
  return 0;
}
