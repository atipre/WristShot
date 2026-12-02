#include "sd_log.h"
#include "sd_spi.h"
#include "ff.h"
#include <stdio.h>
#include <string.h>

static const char *slots[2] = {"0:/WRIST/HIST0.BIN", "0:/WRIST/HIST1.BIN"};
static FATFS filesystem;
static FIL file;
static history_t history, candidate;
static uint8_t encoded[HISTORY_BYTES];
static sd_log_view_t view;
static bool ready;
static int active_slot;

const sd_log_view_t *sd_log_view(void) { return &view; }
const char *sd_log_state_text(sd_log_state_t state) {
    switch (state) {
        case SD_LOG_STARTING: return "SD STARTING";
        case SD_LOG_READY: return "SD READY";
        case SD_LOG_SAVING: return "SD SAVING";
        case SD_LOG_SAVED: return "SD SAVED";
        case SD_LOG_UNAVAILABLE: return "SD UNAVAILABLE";
        default: return "SD SAVE FAILED";
    }
}
static const char *fs_error(FRESULT r) {
    switch (r) {
        case FR_DISK_ERR: return sd_spi_error();
        case FR_NOT_READY: return "card unavailable";
        case FR_NO_FILESYSTEM: return "requires FAT12/16/32";
        case FR_WRITE_PROTECTED: return "card is write protected";
        case FR_DENIED: return "card full or file access denied";
        case FR_INT_ERR: return "filesystem inconsistency";
        default: return "filesystem operation failed";
    }
}
static bool fail(sd_log_state_t state, const char *message) {
    ready = false; view.state = state;
    snprintf(view.detail, sizeof(view.detail), "%s", message);
    return false;
}
// Missing file=0, valid=1, invalid snapshot=2, filesystem/I/O failure=-1.
static int load_slot(unsigned slot) {
    FRESULT r = f_open(&file, slots[slot], FA_READ);
    if (r == FR_NO_FILE || r == FR_NO_PATH) return 0;
    if (r != FR_OK) { fail(SD_LOG_ERROR, fs_error(r)); return -1; }
    UINT got = 0;
    bool size_ok = f_size(&file) == HISTORY_BYTES;
    if (size_ok) r = f_read(&file, encoded, sizeof(encoded), &got);
    FRESULT closed = f_close(&file);
    if (r != FR_OK || closed != FR_OK) {
        fail(SD_LOG_ERROR, fs_error(r != FR_OK ? r : closed)); return -1;
    }
    if (!size_ok || got != sizeof(encoded) || !history_decode(&candidate, encoded, sizeof(encoded))) return 2;
    if (active_slot < 0 || (int32_t)(candidate.revision-history.revision) > 0) {
        history = candidate; active_slot = (int)slot;
    }
    return 1;
}
static bool write_all(const void *data, UINT size) {
    UINT written;
    return f_write(&file, data, size, &written) == FR_OK && written == size;
}
static bool export_csv(void) {
    FRESULT r = f_open(&file, "0:/WRIST/SHOTS.CSV", FA_WRITE | FA_CREATE_ALWAYS);
    if (r != FR_OK) return false;
    static const char header[] = "session,shot,session_ms,duration_ms,peak_at_ms,peak_speed_dps,peak_accel_g,peak_x_dps,peak_y_dps,peak_z_dps,samples,missing,gaps,max_gap_ms,flex_min,flex_max,range_limit\r\n";
    bool ok = write_all(header, sizeof(header)-1);
    char line[256];
    for (unsigned i = 0; ok && i < history.count; ++i) {
        const history_record_t *v = &history.records[i];
        int n = snprintf(line, sizeof(line), "%lu,%lu,%lu,%lu,%lu,%.3f,%.4f,%.3f,%.3f,%.3f,%lu,%lu,%lu,%lu,%u,%u,%u\r\n",
            (unsigned long)v->session, (unsigned long)v->shot, (unsigned long)v->session_ms,
            (unsigned long)v->duration_ms, (unsigned long)v->time_to_peak_ms,
            (double)v->peak_speed_dps, (double)v->peak_accel_g,
            (double)v->peak_axis_dps[0], (double)v->peak_axis_dps[1], (double)v->peak_axis_dps[2],
            (unsigned long)v->samples, (unsigned long)v->missing,
            (unsigned long)v->gaps, (unsigned long)v->max_gap_ms,
            (unsigned)v->flex_min, (unsigned)v->flex_max, v->near_range_limit ? 1u : 0u);
        ok = n > 0 && (size_t)n < sizeof(line) && write_all(line, (UINT)n);
    }
    // Closing flushes file data and metadata through FatFs CTRL_SYNC.
    FRESULT closed = f_close(&file);
    return ok && closed == FR_OK;
}

bool sd_log_init(void) {
    ready = false; active_slot = -1;
    memset(&view, 0, sizeof(view)); memset(&history, 0, sizeof(history));
    view.state = SD_LOG_STARTING; view.session = 1;
    f_mount(NULL, "0:", 0);
    FRESULT r = f_mount(&filesystem, "0:", 1);
    view.capacity_bytes = sd_spi_capacity_bytes();
    snprintf(view.card_type, sizeof(view.card_type), "%s", sd_spi_type());
    if (r != FR_OK) return fail(SD_LOG_UNAVAILABLE, fs_error(r));
    view.fat_bits = filesystem.fs_type == FS_FAT12 ? 12 : (filesystem.fs_type == FS_FAT16 ? 16 : 32);
    int first = load_slot(0);
    if (first < 0) return false;
    int second = load_slot(1);
    if (second < 0) return false;
    if (active_slot < 0 && (first || second))
        return fail(SD_LOG_ERROR, "history damaged; files left unchanged");
    view.recovered = first == 2 || second == 2;
    history_stats(&history, &view.stats);
    if (history.count) {
        uint32_t previous = history.records[history.count-1].session;
        if (previous == UINT32_MAX) return fail(SD_LOG_ERROR, "session ID limit reached");
        view.session = previous + 1;
    }
    r = f_mkdir("0:/WRIST");
    if (r != FR_OK && r != FR_EXIST) return fail(SD_LOG_UNAVAILABLE, fs_error(r));
    ready = true; view.state = SD_LOG_READY;
    view.csv_ok = export_csv();
    snprintf(view.detail, sizeof(view.detail), "%s", !view.csv_ok ? "history loaded; CSV export failed" :
             (view.recovered ? "recovered previous valid snapshot" : "latest 20 shot summaries"));
    return true;
}

bool sd_log_append(const shot_view_t *shot, uint32_t now) {
    if (!history_add(&history, shot, view.session, now)) return false;
    history_stats(&history, &view.stats);
    if (!ready) {
        if (view.unsaved < HISTORY_LIMIT) ++view.unsaved;
        return false;
    }
    view.state = SD_LOG_SAVING;
    if (!history_encode(&history, encoded, sizeof(encoded)))
        return fail(SD_LOG_ERROR, "invalid history; not written");
    int next_slot = active_slot == 0 ? 1 : 0;
    FRESULT r = f_open(&file, slots[next_slot], FA_WRITE | FA_CREATE_ALWAYS);
    bool ok = false;
    if (r == FR_OK) {
        ok = write_all(encoded, sizeof(encoded));
        FRESULT closed = f_close(&file);
        ok = ok && closed == FR_OK;
    }
    if (!ok) {
        if (view.unsaved < HISTORY_LIMIT) ++view.unsaved;
        return fail(SD_LOG_ERROR, r == FR_OK ? "history write failed; RAM only" : fs_error(r));
    }
    active_slot = next_slot; view.state = SD_LOG_SAVED; view.unsaved = 0;
    view.csv_ok = export_csv();
    snprintf(view.detail, sizeof(view.detail), "%s", view.csv_ok ? "saved latest 20 shot summaries" : "history saved; CSV export failed");
    return true;
}
