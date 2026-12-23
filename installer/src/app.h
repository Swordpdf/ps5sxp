/* PS5SXP Installer: facts about the installed PS5SXP app. */
#pragma once

#include <stddef.h>
#include <sys/types.h>
#include <time.h>

/* 1 = PS5SXP is running (pid from /data/PS5SXP/pid.txt), 0 = not, -1 = can't tell. */
int app_running(pid_t *pid_out, time_t *pid_mtime_out);

/* The build tag inside the installed eboot.bin ("[boot] build=<tag>"); 0 if found. */
int app_installed_tag(char *tag, size_t size);

/* <0, 0, >0 like strcmp for tags of the form <prefix>-<number> with the same prefix; 2 when not comparable. */
int tag_compare(const char *a, const char *b);
