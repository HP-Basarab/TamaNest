/* Reports for bug reports (2026-12-28, owner: "bug reports should help us more, without costing performance").
 * crash.txt     - written at the start after a crash: what went wrong, where (code addresses), which game, and the
 *                 last log lines before it.
 * last_log.txt  - the recent log lines, written when something went wrong without a crash (a save failed, NOT SAVED).
 * Both go to SD:/logs/. The recent log lines are kept in a small ring in RTC memory, which keeps its contents through
 * a crash restart; nothing is done while things go well except copying each log line into that ring. */
#pragma once
#include <stdbool.h>

void report_boot(void);                    /* very early in app_main: look for a crash, start keeping log lines */
void report_set_game(const char *file);    /* the game now running (NULL or "" = menus) */
/* once the SD card is mounted: writes crash.txt if the last run ended in a crash. head = a line with date/time and version */
void report_write_crash(const char *head);
/* the recent log lines to last_log.txt (replaced each time), with why + head at the top */
void report_dump_log(const char *why, const char *head);
