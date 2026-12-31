// SPDX-License-Identifier: MIT
// The parts of libpulse and libcurl that the runner imports, for a system that has neither. Sound goes through OpenAL:
// here no sound server answers. Web requests fail at once (online play does not use them, it has sockets of its own).
#define EXPORT __attribute__((visibility("default")))
static int some;
#ifdef PULSE
#define ZERO(n) EXPORT long n(void) { return 0; }
#define FAIL(n) EXPORT long n(void) { return -1; }
#define PTR(n) EXPORT void *n(void) { return &some; }
PTR(pa_threaded_mainloop_new) PTR(pa_threaded_mainloop_get_api) PTR(pa_context_new)
ZERO(pa_threaded_mainloop_start) ZERO(pa_threaded_mainloop_stop) ZERO(pa_threaded_mainloop_free) ZERO(pa_threaded_mainloop_lock)
ZERO(pa_threaded_mainloop_unlock) ZERO(pa_threaded_mainloop_signal) ZERO(pa_threaded_mainloop_wait)
FAIL(pa_context_connect) ZERO(pa_context_disconnect) ZERO(pa_context_unref) ZERO(pa_context_set_state_callback)
ZERO(pa_context_get_server_info) ZERO(pa_context_get_source_info_list) ZERO(pa_operation_unref)
EXPORT int pa_context_get_state(void) { return 5; }      // failed
EXPORT int pa_context_errno(void) { return 6; }          // connection refused
EXPORT const char *pa_strerror(int e) { (void)e; return "no sound server"; }
ZERO(pa_channel_map_init_mono) ZERO(pa_channel_map_init_stereo) ZERO(pa_stream_new) FAIL(pa_stream_begin_write) FAIL(pa_stream_cancel_write)
FAIL(pa_stream_connect_playback) FAIL(pa_stream_connect_record) ZERO(pa_stream_disconnect) FAIL(pa_stream_drop) ZERO(pa_stream_get_state)
FAIL(pa_stream_peek) ZERO(pa_stream_readable_size) ZERO(pa_stream_set_moved_callback) ZERO(pa_stream_set_state_callback)
ZERO(pa_stream_set_write_callback) ZERO(pa_stream_unref) FAIL(pa_stream_write)
#else
EXPORT int curl_global_init(long f) { (void)f; return 0; }
EXPORT void curl_global_cleanup(void) {}
EXPORT void *curl_multi_init(void) { return &some; }
EXPORT void *curl_easy_init(void) { return &some; }
EXPORT void curl_easy_cleanup(void *h) { (void)h; }
EXPORT int curl_easy_setopt(void *h, int o, ...) { (void)h; (void)o; return 0; }
EXPORT int curl_easy_getinfo(void *h, int o, long *v) { (void)h; if ((o & 0xf00000) == 0x200000) *v = 0; return 0; }
EXPORT int curl_multi_add_handle(void *m, void *h) { (void)m; (void)h; return 0; }
EXPORT int curl_multi_remove_handle(void *m, void *h) { (void)m; (void)h; return 0; }
EXPORT int curl_multi_perform(void *m, int *running) { (void)m; *running = 0; return 0; }
EXPORT int curl_multi_cleanup(void *m) { (void)m; return 0; }
EXPORT void *curl_slist_append(void *l, const char *s) { (void)l; (void)s; return &some; }
EXPORT void curl_slist_free_all(void *l) { (void)l; }
#endif
