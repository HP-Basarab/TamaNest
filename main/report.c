/* Reports for bug reports (see report.h). 2026-12-28. */
#include "report.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_app_desc.h"
#include "esp_private/panic_internal.h"
#include "esp_debug_helpers.h"
#include "esp_memory_utils.h"
#include "esp_cpu_utils.h"
#if __XTENSA__
#include "xtensa_context.h"
#endif

#define RING_MAGIC  0x544e4c47u          /* "TNLG" */
#define CRASH_MAGIC 0x544e4352u          /* "TNCR" */
#define RING 3072
#define NBT 16

typedef struct { uint32_t magic, head, full; char buf[RING]; } LogRing;
typedef struct {
    uint32_t magic;
    int32_t core, exc;
    uint32_t pc, nbt, bt[NBT], uptime_s;
    char reason[112], task[16], game[48];
} CrashInfo;

/* RTC memory that is not cleared at a restart (only when the power goes) */
static RTC_NOINIT_ATTR LogRing s_ring;
static RTC_NOINIT_ATTR CrashInfo s_crash;
static RTC_NOINIT_ATTR char s_game[48];

static SemaphoreHandle_t s_mtx;
static vprintf_like_t s_prev;
static EXT_RAM_BSS_ATTR char s_line[320];  /* (PSRAM: only used under the mutex) */

/* what the last run left behind (taken at report_boot, written once the SD card is there) */
static esp_reset_reason_t s_reason;
static bool s_had_crash;                 /* the last run ended in a crash restart */
static EXT_RAM_BSS_ATTR CrashInfo s_ci; static bool s_ci_ok;
static char *s_old_log;                  /* its last log lines, in order */

static void ring_put(const char *s, int n)
{
    for (int i = 0; i < n; i++) {
        char c = s[i];
        if (c == 27) {                   /* colour codes: ESC [ ... m */
            while (i < n && s[i] != 'm') i++;
            continue;
        }
        if (c == '\r') continue;
        s_ring.buf[s_ring.head++] = c;
        if (s_ring.head >= RING) { s_ring.head = 0; s_ring.full = 1; }
    }
}

static int report_vprintf(const char *fmt, va_list ap)
{
    if (s_mtx && !xPortInIsrContext() && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && xSemaphoreTake(s_mtx, 0) == pdTRUE) {
        va_list c; va_copy(c, ap);
        int n = vsnprintf(s_line, sizeof s_line, fmt, c);
        va_end(c);
        if (n > 0) {
            if (n >= (int)sizeof s_line) { ring_put(s_line, sizeof s_line - 1); ring_put("..\n", 3); }
            else ring_put(s_line, n);
        }
        xSemaphoreGive(s_mtx);
    }
    return s_prev ? s_prev(fmt, ap) : vprintf(fmt, ap);
}

/* the ring in order, from the first whole line; caller frees */
static char *ring_copy(void)
{
    char *o = heap_caps_malloc(RING + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!o) o = malloc(RING + 1);
    if (!o) return NULL;
    uint32_t n = 0, head = s_ring.head < RING ? s_ring.head : 0;
    if (s_ring.full) {
        uint32_t i = head;
        while (i < RING && s_ring.buf[i] != '\n') i++;   /* skip the cut-off first line */
        for (i++; i < RING; i++) o[n++] = s_ring.buf[i];
    }
    for (uint32_t i = 0; i < head; i++) o[n++] = s_ring.buf[i];
    o[n] = 0;
    return o;
}

void report_boot(void)
{
    s_reason = esp_reset_reason();
    s_had_crash = s_reason == ESP_RST_PANIC || s_reason == ESP_RST_INT_WDT || s_reason == ESP_RST_TASK_WDT ||
                  s_reason == ESP_RST_WDT || s_reason == ESP_RST_BROWNOUT;
    const bool ring_ok = s_ring.magic == RING_MAGIC && s_ring.head < RING && s_ring.full <= 1;
    if (s_had_crash) {
        if (s_crash.magic == CRASH_MAGIC) {
            s_ci = s_crash; s_ci_ok = true;
            s_ci.reason[sizeof s_ci.reason - 1] = 0; s_ci.task[sizeof s_ci.task - 1] = 0; s_ci.game[sizeof s_ci.game - 1] = 0;
            if (s_ci.nbt > NBT) s_ci.nbt = NBT;
        }
        if (ring_ok) s_old_log = ring_copy();
        if (!s_ci_ok) {                  /* no crash details (a hang the watchdog ended, power dip): the game at least */
            memset(&s_ci, 0, sizeof s_ci);
            s_game[sizeof s_game - 1] = 0;
            if (ring_ok) snprintf(s_ci.game, sizeof s_ci.game, "%s", s_game);
        }
    }
    s_crash.magic = 0;
    s_ring.magic = RING_MAGIC; s_ring.head = 0; s_ring.full = 0;
    s_game[0] = 0;
    s_mtx = xSemaphoreCreateMutex();
    s_prev = esp_log_set_vprintf(report_vprintf);
}

void report_set_game(const char *file)
{
    snprintf(s_game, sizeof s_game, "%s", file ? file : "");
}

static void put_str(char *d, size_t n, const char *a, const char *b)
{
    size_t k = 0;
    for (const char *p = a; p && *p && k + 1 < n; p++) d[k++] = *p;
    if (a && b && k + 3 < n) { d[k++] = '.'; d[k++] = ' '; }
    for (const char *p = b; p && *p && k + 1 < n; p++) d[k++] = *p;
    d[k] = 0;
}

/* called by ESP-IDF's crash handler (linked in with --wrap): note what we can, then carry on as normal */
extern void __real_esp_panic_handler(panic_info_t *info);
extern bool g_panic_abort;
extern char *g_panic_abort_details;
void __wrap_esp_panic_handler(panic_info_t *info)
{
    CrashInfo *c = &s_crash;
    c->core = info->core; c->exc = info->exception; c->pc = (uint32_t)info->addr;
    c->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    if (g_panic_abort) put_str(c->reason, sizeof c->reason, g_panic_abort_details ? g_panic_abort_details : "abort() was called", NULL);
    else put_str(c->reason, sizeof c->reason, info->reason, info->description);
    c->task[0] = 0;
    TaskHandle_t t = xTaskGetCurrentTaskHandleForCore(info->core);
    if (t) put_str(c->task, sizeof c->task, pcTaskGetName(t), NULL);
    memcpy(c->game, s_game, sizeof c->game); c->game[sizeof c->game - 1] = 0;
    c->nbt = 0;
#if __XTENSA__
    const XtExcFrame *xf = (const XtExcFrame *)info->frame;
    if (xf) {
        esp_backtrace_frame_t f = { .pc = xf->pc, .sp = xf->a1, .next_pc = xf->a0, .exc_frame = xf };
        c->bt[c->nbt++] = esp_cpu_process_stack_pc(f.pc);
        while (c->nbt < NBT && f.next_pc && esp_stack_ptr_is_sane(f.sp)) {
            if (!esp_backtrace_get_next_frame(&f)) { c->bt[c->nbt++] = esp_cpu_process_stack_pc(f.pc); break; }
            c->bt[c->nbt++] = esp_cpu_process_stack_pc(f.pc);
        }
    }
#endif
    c->magic = CRASH_MAGIC;
    __real_esp_panic_handler(info);
}

static const char *reason_text(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_PANIC: return "CRASH (the program stopped with an error)";
    case ESP_RST_INT_WDT: return "FROZE (interrupt watchdog)";
    case ESP_RST_TASK_WDT: return "FROZE (task watchdog)";
    case ESP_RST_WDT: return "FROZE (watchdog)";
    case ESP_RST_BROWNOUT: return "POWER DIP (the battery may have been nearly empty)";
    default: return "restart";
    }
}

static FILE *logs_open(const char *name, const char *mode)
{
    char p[64]; snprintf(p, sizeof p, "/sdcard/logs/%s", name);
    FILE *f = fopen(p, mode);
    if (!f) { mkdir("/sdcard/logs", 0777); f = fopen(p, mode); }
    return f;
}

void report_write_crash(const char *head)
{
    if (!s_had_crash) return;
    s_had_crash = false;
    /* crash.txt keeps the latest crashes; when it grows past 48 KB the older ones move to crash_old.txt */
    FILE *f = logs_open("crash.txt", "rb");
    if (f) {
        fseek(f, 0, SEEK_END); long sz = ftell(f); fclose(f);
        if (sz > 48 * 1024) { remove("/sdcard/logs/crash_old.txt"); rename("/sdcard/logs/crash.txt", "/sdcard/logs/crash_old.txt"); }
    }
    f = logs_open("crash.txt", "a");
    if (!f) { ESP_LOGW("TamaNest", "Crash report: could not write SD:/logs/crash.txt"); goto done; }
    const esp_app_desc_t *d = esp_app_get_description();
    char sha[12] = {0}; esp_app_get_elf_sha256(sha, sizeof sha);
    fprintf(f, "==== TamaNest crash report ====\n%s\n", head ? head : "");
    fprintf(f, "Version %s (build %s %s, elf %s)\n", d->version, d->date, d->time, sha);
    fprintf(f, "What happened: %s\n", reason_text(s_reason));
    fprintf(f, "Game: %s\n", s_ci.game[0] ? s_ci.game : "(menus)");
    if (s_ci_ok) {
        fprintf(f, "Error: %s\n", s_ci.reason[0] ? s_ci.reason : "?");
        fprintf(f, "Core %ld, task %s, %lu s after start, code address 0x%08lx\n", (long)s_ci.core, s_ci.task[0] ? s_ci.task : "?",
                (unsigned long)s_ci.uptime_s, (unsigned long)s_ci.pc);
        fprintf(f, "Backtrace:");
        for (uint32_t i = 0; i < s_ci.nbt; i++) fprintf(f, " 0x%08lx", (unsigned long)s_ci.bt[i]);
        fprintf(f, "\n");
    }
    fprintf(f, "---- last log lines before it ----\n%s\n", s_old_log ? s_old_log : "(none kept)");
    fclose(f);
    ESP_LOGW("TamaNest", "Crash report written to SD:/logs/crash.txt (%s, game %s)", reason_text(s_reason), s_ci.game[0] ? s_ci.game : "-");
done:
    free(s_old_log); s_old_log = NULL;
}

void report_dump_log(const char *why, const char *head)
{
    if (!s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    char *r = ring_copy();
    xSemaphoreGive(s_mtx);
    if (!r) return;
    FILE *f = logs_open("last_log.txt", "w");
    if (f) {
        const esp_app_desc_t *d = esp_app_get_description();
        fprintf(f, "==== TamaNest log ====\n%s\nVersion %s\nWhy: %s\nGame: %s\n---- last log lines ----\n%s\n",
                head ? head : "", d->version, why ? why : "-", s_game[0] ? s_game : "(menus)", r);
        fclose(f);
        ESP_LOGI("TamaNest", "Log written to SD:/logs/last_log.txt (%s)", why ? why : "-");
    }
    free(r);
}
