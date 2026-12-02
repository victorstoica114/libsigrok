/* Real libsigrok public API, real native worker, private fake SDK. */
#include <libsigrok/libsigrok.h>
#include "fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned headers, ends, nonzero;
static uint64_t bytes;
static char *capture_status;
static void receive(const struct sr_dev_inst *sdi,
        const struct sr_datafeed_packet *packet, void *unused)
{
    (void)sdi; (void)unused;
    if (packet->type == SR_DF_HEADER) headers++;
    if (packet->type == SR_DF_END) ends++;
    if (packet->type == SR_DF_META) {
        const struct sr_datafeed_meta *meta = packet->payload;
        for (GSList *l = meta->config; l; l = l->next) {
            const struct sr_config *c = l->data;
            if (c->key == SR_CONF_CAPTURE_STATUS) {
                g_free(capture_status);
                capture_status = g_strdup(g_variant_get_string(c->data, NULL));
            }
        }
    }
    if (packet->type == SR_DF_LOGIC) {
        const struct sr_datafeed_logic *logic = packet->payload;
        const unsigned char *p = logic->data;
        bytes += logic->length;
        for (uint64_t i = 0; i < logic->length; i++)
            nonzero += p[i] != 0;
    }
}
static int configure(struct sr_dev_inst *sdi, uint32_t key, GVariant *value)
{
    value = g_variant_ref_sink(value);
    int ret = sr_config_set(sdi, NULL, key, value);
    g_variant_unref(value);
    return ret;
}
#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "precondition line%d\n", __LINE__); return 20; } } while (0)
int main(int argc, char **argv)
{
    REQUIRE(argc == 2 && (!strcmp(argv[1], "control") ||
            !strcmp(argv[1], "idle-open") || !strcmp(argv[1], "live-open")));
    const char *wanted = getenv("DLA_EXPECTED_LIBSIGROK_DLL");
    const char *sdk = getenv("FNIRSI_WCH_DLL");
    char actual[MAX_PATH], expected[MAX_PATH];
    REQUIRE(wanted && sdk);
    HMODULE core = GetModuleHandleA("libsigrok-4.dll");
    REQUIRE(core);
    DWORD length = GetModuleFileNameA(core, actual, sizeof(actual));
    REQUIRE(length && length < sizeof(actual));
    length = GetFullPathNameA(wanted, sizeof(expected), expected, NULL);
    REQUIRE(length && length < sizeof(expected));
    for (char *p = actual; *p; p++) if (*p == '/') *p = '\\';
    for (char *p = expected; *p; p++) if (*p == '/') *p = '\\';
    REQUIRE(!g_ascii_strcasecmp(actual, expected));
    HMODULE fixture = LoadLibraryA(sdk);
    REQUIRE(fixture);
    BOOL (WINAPI *prepare)(void) = (void *)GetProcAddress(fixture, "DLA_TestPrepare");
    DWORD (WINAPI *wait_read)(DWORD) = (void *)GetProcAddress(fixture, "DLA_TestWaitRead");
    BOOL (WINAPI *release_read)(void) = (void *)GetProcAddress(fixture, "DLA_TestRelease");
    void (WINAPI *scan_window)(BOOL) = (void *)GetProcAddress(fixture, "DLA_TestScanWindow");
    void (WINAPI *get_stats)(struct ownership_stats *) = (void *)GetProcAddress(fixture, "DLA_TestStats");
    REQUIRE(prepare && wait_read && release_read && scan_window && get_stats && prepare());
    GMainContext *main_context = g_main_context_new();
    g_main_context_push_thread_default(main_context);
    struct sr_context *context = NULL;
    struct sr_session *session = NULL;
    struct sr_dev_driver *driver = NULL;
    REQUIRE(sr_init(&context) == SR_OK);
    sr_log_loglevel_set(SR_LOG_DBG);
    for (struct sr_dev_driver **p = sr_driver_list(context); *p; p++)
        if (!strcmp((*p)->name, "fnirsi-dla32")) driver = *p;
    REQUIRE(driver && sr_driver_init(context, driver) == SR_OK);
    GSList *devices = sr_driver_scan(driver, NULL), *second = sr_driver_scan(driver, NULL);
    REQUIRE(g_slist_length(devices) == 1);
    REQUIRE(g_slist_length(second) == 1);
    struct sr_dev_inst *other = second->data;
    REQUIRE(other != devices->data && !g_strcmp0(sr_dev_inst_connid_get(other), sr_dev_inst_connid_get(devices->data)));
    int duplicate_open = SR_ERR;
    struct sr_dev_inst *sdi = devices->data;
    REQUIRE(sr_dev_open(sdi) == SR_OK);
    if (!strcmp(argv[1], "idle-open")) {
        scan_window(TRUE);
        duplicate_open = sr_dev_open(other);
        scan_window(FALSE);
    }
    REQUIRE(configure(sdi, SR_CONF_SAMPLERATE, g_variant_new_uint64(5000000)) == SR_OK);
    REQUIRE(configure(sdi, SR_CONF_LIMIT_SAMPLES, g_variant_new_uint64(8000)) == SR_OK);
    REQUIRE(sr_session_new(context, &session) == SR_OK &&
            sr_session_dev_add(session, sdi) == SR_OK &&
            sr_session_datafeed_callback_add(session, receive, NULL) == SR_OK);
    int start = sr_session_start(session);
    REQUIRE(start == SR_OK && wait_read(1000) == WAIT_OBJECT_0);
    if (!strcmp(argv[1], "live-open")) {
        scan_window(TRUE);
        duplicate_open = sr_dev_open(other);
        scan_window(FALSE);
    }
    struct ownership_stats stats;
    get_stats(&stats);
    REQUIRE(stats.read_thread && stats.read_thread != GetCurrentThreadId() && release_read());
    int run = sr_session_run(session);
    int destroy = sr_session_destroy(session), close = sr_dev_close(sdi);
    int duplicate_close = duplicate_open == SR_OK ? sr_dev_close(other) : SR_OK;
    int recovery_open = sr_dev_open(other);
    int recovery_close = recovery_open == SR_OK ? sr_dev_close(other) : SR_ERR;
    GSList *after_close = sr_driver_scan(driver, NULL);
    unsigned reopened = g_slist_length(after_close);
    int exit_result = sr_exit(context);
    unsigned calls = stats.open + stats.close + stats.id + stats.timeout +
            stats.write + stats.model_read + stats.sample_read;
    printf("{\"mode\":\"%s\",\"duplicate_open\":%d,\"owned_index_SDK_calls\":%u,"
        "\"SDK_open\":%ld,\"SDK_close\":%ld,\"SDK_id\":%ld,\"SDK_timeout\":%ld,"
        "\"SDK_write\":%ld,\"SDK_model_read\":%ld,\"SDK_sample_read\":%ld,"
        "\"main_thread\":%lu,\"read_thread\":%lu,\"start\":%d,\"run\":%d,"
        "\"destroy\":%d,\"close\":%d,\"exit\":%d,\"scan_after_close\":%u,\"recovery_open\":%d,\"recovery_close\":%d,"
        "\"headers\":%u,\"ends\":%u,\"logic_bytes\":%" G_GUINT64_FORMAT ",\"nonzero\":%u,\"capture_status\":\"%s\"}\n",
        argv[1], duplicate_open, calls, stats.open, stats.close, stats.id, stats.timeout,
        stats.write, stats.model_read, stats.sample_read, GetCurrentThreadId(), stats.read_thread,
        start, run, destroy, close, exit_result, reopened, recovery_open, recovery_close, headers, ends, bytes, nonzero,
        capture_status ? capture_status : "missing");
    int failed = calls || duplicate_open == SR_OK || duplicate_close || recovery_open || recovery_close || start || run || destroy || close || exit_result ||
            g_strcmp0(capture_status, "complete") ||
            reopened != 1 || headers != 1 || ends != 1 || bytes != 32000 || nonzero;
    g_slist_free(devices); g_slist_free(second); g_slist_free(after_close);
    g_main_context_pop_thread_default(main_context); g_main_context_unref(main_context);
    g_free(capture_status);
    return failed;
}
