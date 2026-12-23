/* PS5SXP Installer: the report of one PS5SXP session (PS5SX2's report.c, for PS5SXP's files).
 *
 * What is in it: the session's boot.log, the settings that change how games run (ppsspp.ini and the last game's own, see
 * SECTIONS and PRIVATE), and the last install. Never in it: the list of games, play times, names, passwords, the network
 * settings, saves. IP and MAC addresses are masked, and so are the names in the settings, wherever they appear.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "report.h"

#include "config.h"
#include "fsx.h"
#include "paths.h"
#include "util.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char *line_end(const char *p, const char *end) {
  const char *nl = memchr(p, '\n', (size_t)(end - p));
  return nl ? nl + 1 : end;
}

static int line_has(const char *p, const char *e, const char *needle) {
  return mem_find(p, (size_t)(e - p), needle, strlen(needle)) != NULL;
}

static void copy_after(char *dst, size_t size, const char *p, const char *e, const char *key, const char *stop) {
  const char *k = mem_find(p, (size_t)(e - p), key, strlen(key));
  dst[0] = '\0';
  if (!k)
    return;
  k += strlen(key);
  const char *s = stop ? mem_find(k, (size_t)(e - k), stop, strlen(stop)) : NULL;
  const char *end = s ? s : e;
  while (end > k && (end[-1] == '\n' || end[-1] == '\r'))
    end--;
  size_t n = (size_t)(end - k);
  if (n >= size)
    n = size - 1;
  memcpy(dst, k, n);
  dst[n] = '\0';
}

static void add_file(sbuf *out, const char *path, const char *name, const char *what, size_t cap, size_t head,
                     time_t newer_than) {
  sbuf text;
  sb_init(&text);
  int64_t size = 0;
  time_t mtime = 0;
  if (fs_read_capped(path, cap, head, &text, &size, &mtime) != 0) {
    sb_printf(out, "\n===== %s (%s): not there =====\n", name, what);
    sb_free(&text);
    return;
  }
  if (newer_than && mtime + 5 < newer_than) {
    sb_printf(out, "\n===== %s (%s): from an earlier session, left out =====\n", name, what);
    sb_free(&text);
    return;
  }
  char when[32], hs[32];
  fmt_utc(when, sizeof(when), mtime);
  human_bytes(hs, sizeof(hs), (uint64_t)size);
  sb_printf(out, "\n===== %s (%s): %s, last written %s =====\n", name, what, hs, when);
  if (text.len)
    sb_append(out, text.data, text.len);
  if (!text.len || text.data[text.len - 1] != '\n')
    sb_puts(out, "\n");
  sb_printf(out, "===== end of %s =====\n", name);
  sb_free(&text);
}

static int is_ip_char(char c) { return isdigit((unsigned char)c) || c == '.'; }
static int is_hex_colon(char c) { return isxdigit((unsigned char)c) || c == ':'; }

/* An IPv6 address or a MAC address starting at s: a run of hex digits and colons with "::", or at least 5
 * colons, or at least 3 colons and a letter a-f. Times ("20:04:24") don't qualify. Returns its length or 0. */
static size_t v6_len(const char *s, const char *end) {
  const char *p = s;
  int colons = 0, letters = 0, dbl = 0, group = 0;
  while (p < end && is_hex_colon(*p)) {
    if (*p == ':') {
      colons++;
      if (p + 1 < end && p[1] == ':')
        dbl = 1;
      group = 0;
    } else {
      if (++group > 4)
        return 0;
      if (isalpha((unsigned char)*p))
        letters = 1;
    }
    p++;
  }
  if (p < end && (isalnum((unsigned char)*p) || *p == '_'))
    return 0;
  if (colons < 2 || p - s < 3)
    return 0;
  if (dbl || colons >= 5 || (colons >= 3 && letters))
    return (size_t)(p - s);
  return 0;
}

int report_redact(sbuf *text) {
  if (!text->data)
    return 0;
  sbuf o;
  sb_init(&o);
  if (sb_reserve(&o, text->len + 64) != 0)
    return -1;
  const char *s = text->data, *end = text->data + text->len;
  int rc = 0;
  while (s < end && rc == 0) {
    const int boundary = s == text->data || !(isalnum((unsigned char)s[-1]) || s[-1] == ':' || s[-1] == '.');
    if (boundary && is_hex_colon(*s)) {
      const size_t n = v6_len(s, end);
      if (n) {
        rc = sb_puts(&o, "x:x:x:x");
        s += n;
        continue;
      }
    }
    if (isdigit((unsigned char)*s) && (s == text->data || !is_ip_char(s[-1]))) {
      /* d{1,3}.d{1,3}.d{1,3}.d{1,3}, not part of a longer dotted number */
      const char *p = s;
      int parts = 0, ok = 1;
      while (parts < 4) {
        int digits = 0, v = 0;
        while (p < end && isdigit((unsigned char)*p) && digits < 4) {
          v = v * 10 + (*p - '0');
          p++;
          digits++;
        }
        if (digits == 0 || digits > 3 || v > 255) {
          ok = 0;
          break;
        }
        parts++;
        if (parts < 4) {
          if (p < end && *p == '.' && p + 1 < end && isdigit((unsigned char)p[1]))
            p++;
          else {
            ok = 0;
            break;
          }
        }
      }
      if (ok && parts == 4 &&
          (p == end || !is_ip_char(*p) || (*p == '.' && (p + 1 == end || !isdigit((unsigned char)p[1]))))) {
        rc = sb_puts(&o, "x.x.x.x");
        s = p;
        continue;
      }
      /* not an address: copy the whole run of digits and dots */
      const char *q = s;
      while (q < end && is_ip_char(*q))
        q++;
      rc = sb_append(&o, s, (size_t)(q - s));
      s = q;
      continue;
    }
    rc = sb_append(&o, s, 1);
    s++;
  }
  if (rc != 0) {
    sb_free(&o);
    err_set("out of memory while removing addresses from the report");
    return -1;
  }
  sb_free(text);
  *text = o;
  return 0;
}

/* ---- the settings ---- */

/* The sections of an ini that are sent, */
static const char *const SECTIONS[] = {"General", "CPU", "Graphics", "Sound", "SystemParam", "Theme", "DisplayLayout.Landscape"};
/* and what a key may not have in its name: such lines are left out. */
static const char *const PRIVATE[] = {"user", "nick", "mac", "pass", "token", "server", "host", "dns", "dir", "path",
                                      "fuse", "recent", "pinned", "url", "remote"};
/* The names these keys hold are taken out of the whole report. */
static const char *const NAMES[] = {"NickName", "InfrastructureUsername", "AchievementsUserName", "XmbLockPassword"};
#define MAX_NAMES 8

typedef struct {
  char name[MAX_NAMES][128];
  int count;
} name_list;

static int has_nocase(const char *text, const char *part) {
  const size_t n = strlen(part);
  for (; *text; text++)
    if (!strncasecmp(text, part, n))
      return 1;
  return 0;
}

static void add_settings(sbuf *out, const char *path, const char *name, name_list *names) {
  sbuf text;
  sb_init(&text);
  if (fs_read_file(path, 512u << 10, &text) != 0 || !text.data) {
    sb_printf(out, "\n===== %s: not there =====\n", name);
    sb_free(&text);
    return;
  }
  sb_printf(out, "\n===== %s (names, network and folders left out) =====\n", name);
  int wanted = 0;
  char *next = text.data;
  while (next && *next) {
    char *line = next;
    next = strchr(line, '\n');
    if (next)
      *next++ = '\0';
    line = str_trim(line);
    if (line[0] == '[') {
      wanted = 0;
      const size_t n = strcspn(line + 1, "]");
      for (size_t i = 0; i < sizeof(SECTIONS) / sizeof(SECTIONS[0]); i++)
        wanted |= n == strlen(SECTIONS[i]) && !strncmp(line + 1, SECTIONS[i], n);
      if (wanted)
        sb_printf(out, "%s\n", line);
      continue;
    }
    char *eq = strchr(line, '=');
    if (!eq)
      continue;
    char key[128];
    snprintf(key, sizeof(key), "%.*s", (int)(eq - line), line);
    char *k = str_trim(key);
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
      const char *value = str_trim(eq + 1);
      /* not our own default, and nothing so short that it would hit half the log */
      if (!strcmp(k, NAMES[i]) && names->count < MAX_NAMES && strlen(value) >= 3 && strcmp(value, "PS5SXP") &&
          strcmp(value, "PPSSPP") && strcmp(value, "0000"))
        str_copy(names->name[names->count++], sizeof(names->name[0]), value);
      eq = strchr(line, '=');
    }
    int secret = 0;
    for (size_t i = 0; i < sizeof(PRIVATE) / sizeof(PRIVATE[0]); i++)
      secret |= has_nocase(k, PRIVATE[i]);
    if (wanted && !secret)
      sb_printf(out, "%s\n", line);
  }
  sb_printf(out, "===== end of %s =====\n", name);
  sb_free(&text);
}

static int remove_name(sbuf *text, const char *name) {
  sbuf o;
  sb_init(&o);
  const size_t n = strlen(name);
  const char *s = text->data, *end = text->data + text->len;
  int rc = 0;
  while (s < end && rc == 0) {
    const char *hit = mem_find(s, (size_t)(end - s), name, n);
    rc = sb_append(&o, s, (size_t)((hit ? hit : end) - s));
    if (!hit)
      break;
    if (rc == 0)
      rc = sb_puts(&o, "<name>");
    s = hit + n;
  }
  if (rc != 0) {
    sb_free(&o);
    err_set("out of memory while removing names from the report");
    return -1;
  }
  sb_free(text);
  *text = o;
  return 0;
}

/* ---- the report ---- */

/* 1 = this boot log is the session's: "[boot] pid=N". */
static int log_is_of(const sbuf *log, pid_t pid) {
  char line[40];
  const int n = snprintf(line, sizeof(line), "[boot] pid=%d\n", (int)pid);
  return log->data && mem_find(log->data, log->len, line, (size_t)n) != NULL;
}

static void one_line(char *dst, size_t size, const char *p, const char *e) {
  copy_after(dst, size, p, e, "", NULL);
}

int report_build(session_info *s, sbuf *out) {
  sb_clear(out);
  s->label[0] = s->build[0] = s->game[0] = s->end_line[0] = '\0';
  str_copy(s->end, sizeof(s->end), "ok");
  s->problem = 0;

  /* the session's log: where the logger expects it, or the other one */
  const char *order[3] = {s->suffix ? s->suffix : "", "", ".1"};
  const char *sfx = NULL;
  char path[PATH_LEN], name[32];
  sbuf log;
  sb_init(&log);
  for (int i = 0; i < 3 && !sfx; i++) {
    snprintf(name, sizeof(name), "boot%s.log", order[i]);
    if (path_join(path, sizeof(path), g_p.data_dir, name) != 0)
      return -1;
    sb_clear(&log);
    int64_t size = 0;
    time_t mtime = 0;
    if (fs_read_capped(path, 2u << 20, 64u << 10, &log, &size, &mtime) == 0 && log_is_of(&log, s->pid))
      sfx = order[i];
  }
  s->logs_found = sfx != NULL;

  int closed = 0;
  if (sfx) {
    static const struct {
      const char *mark, *end;
      int rank;
    } ends[] = {{"[crash] signal", "crash", 4},
                {"GPU hang", "gpu-hang", 3},
                {"[main] FAILED", "no-start", 2},
                {"[game] FAILED", "no-game", 1}};
    int best = 0;
    const char *e = log.data + log.len;
    for (const char *l = log.data; l < e; l = line_end(l, e)) {
      const char *le = line_end(l, e);
      if (line_has(l, le, "[boot] build="))
        copy_after(s->build, sizeof(s->build), l, le, "[boot] build=", NULL);
      if (line_has(l, le, "[game] start: "))
        copy_after(s->game, sizeof(s->game), l, le, "[game] start: ", NULL);
      if (line_has(l, le, "[main] closing ("))
        closed = 1;
      for (size_t i = 0; i < sizeof(ends) / sizeof(ends[0]); i++)
        if (ends[i].rank > best && line_has(l, le, ends[i].mark)) {
          best = ends[i].rank;
          str_copy(s->end, sizeof(s->end), ends[i].end);
          one_line(s->end_line, sizeof(s->end_line), l, le);
        }
    }
    s->problem = best > 0;
  } else {
    str_copy(s->end, sizeof(s->end), "no-logs");
  }
  if (!s->build[0])
    str_copy(s->build, sizeof(s->build), "unknown");
  str_copy(s->label, sizeof(s->label), s->build);

  char tester[64] = "", cid[40] = "", started[32];
  {
    sbuf t;
    sb_init(&t);
    if (fs_read_file(g_p.tester_name, 256, &t) == 0 && t.data)
      str_ascii(tester, sizeof(tester), str_trim(t.data));
    if (fs_read_file(g_p.console_id, 64, &t) == 0 && t.data)
      str_ascii(cid, sizeof(cid), str_trim(t.data));
    sb_free(&t);
  }
  fmt_utc(started, sizeof(started), s->started);
  sb_printf(out, "PS5SXP session report\n");
  sb_printf(out, "Sent by: %s %s, automatically after PS5SXP closed%s\n", INSTALLER_NAME, INSTALLER_VERSION,
            s->watched ? "" : " (this session ended before the logger was running: the PS5 may have restarted)");
  sb_printf(out, "Build: %s\n", s->build);
  sb_printf(out, "Ended: %s%s%s%s\n", s->end, s->end_line[0] ? " - " : "", s->end_line,
            !sfx || s->problem || closed ? "" : " (closed from outside: the PS5's menu, a power-off, or a hang)");
  sb_printf(out, "Game: %s\n", s->game[0] ? s->game : sfx ? "none (the shelf only)" : "unknown (this session's log wasn't found)");
  sb_printf(out, "Session: pid %d, started %s\n", (int)s->pid, started);
  sb_printf(out, "Tester: %s  Console ID: %s\n", tester[0] ? tester : "(no tester-name.txt)", cid[0] ? cid : "-");
  if (s->shelf_skipped)
    sb_printf(out, "Not sent since the last report: %u session(s) that only showed the shelf and ended normally\n",
              s->shelf_skipped);
  sb_printf(out, "Addresses and names in this report are masked. No list of games, no saves, no network settings.\n");

  if (sfx) {
    snprintf(name, sizeof(name), "boot%s.log", sfx);
    path_join(path, sizeof(path), g_p.data_dir, name);
    add_file(out, path, name, "this session", 2u << 20, 64u << 10, 0);
  }
  sb_free(&log);

  name_list names;
  memset(&names, 0, sizeof(names));
  path_join(path, sizeof(path), g_p.data_dir, "PSP/SYSTEM/ppsspp.ini");
  add_settings(out, path, "ppsspp.ini", &names);
  /* the game's own: ULUS10041_ppsspp.ini */
  size_t n = 0;
  while (isalnum((unsigned char)s->game[n]))
    n++;
  if (n == 9) {
    char file[64], rel[96];
    snprintf(file, sizeof(file), "%.9s_ppsspp.ini", s->game);
    snprintf(rel, sizeof(rel), "PSP/SYSTEM/%s", file);
    path_join(path, sizeof(path), g_p.data_dir, rel);
    add_settings(out, path, file, &names);
  }
  add_file(out, g_p.installed, "installed.txt", "the last install by the installer", 4096, 0, 0);
  sb_puts(out, "\n===== end of the report =====\n");

  for (int i = 0; i < names.count; i++)
    if (remove_name(out, names.name[i]) != 0)
      return -1;
  if (report_redact(out) != 0)
    return -1;
  if (out->len > REPORT_MAX_BYTES) {
    out->len = REPORT_MAX_BYTES - 64;
    out->data[out->len] = '\0';
    sb_puts(out, "\n[... the report was cut at 8 MB ...]\n");
  }
  return out->data ? 0 : -1;
}

int report_quiet_shelf(const session_info *s) { return s->logs_found && !s->game[0] && !s->problem; }
