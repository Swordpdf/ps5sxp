/* PS5SXP Installer: the report of one PS5SXP session. */
#pragma once

#include "util.h"

#include <sys/types.h>
#include <time.h>

typedef struct {
  pid_t pid;
  time_t started;      /* pid.txt's time */
  int watched;         /* 1 = the logger saw it end; 0 = found afterwards */
  const char *suffix;  /* "" = the log of the last session; ".1" = the one before */
  /* filled in by report_build: */
  char label[160];     /* the same as build */
  char build[80];      /* "sxp-0-2" */
  char game[256];      /* the last game started: "ULUS10041 : Grand Theft Auto: Liberty City Stories" */
  char end[48];        /* ok, crash, gpu-hang, no-start, no-game; no-logs: its log wasn't found */
  char end_line[400];
  int logs_found;      /* 1 = its boot log was found */
  int problem;         /* 1 = its boot log shows something wrong */
  unsigned shelf_skipped; /* in: shelf-only sessions not sent since the last report (the header says so) */
} session_info;

/* Builds the report, with addresses and names removed; 0 on success, -1 (nothing to send) if that couldn't be done. */
int report_build(session_info *s, sbuf *out);

/* 1 = the session only showed the shelf and ended normally. These aren't sent (the send-shelf-logs switch does). */
int report_quiet_shelf(const session_info *s);

/* Masks IPv4/IPv6/MAC addresses in place; -1 if it couldn't. */
int report_redact(sbuf *text);
