/*
 * bruit.vst3 native host runtime (C11, macOS + Linux).
 *
 * Loads real VST3 bundles via dlopen (+ CoreFoundation CFBundleRef on macOS),
 * instantiates IComponent / IAudioProcessor / IEditController (both single-
 * and split-component plugins), and runs audio blocks with zero allocations
 * and zero locks after open().
 */
#include "vst3_abi.h"

#include <dirent.h>
#include <dlfcn.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

extern vst3_iplugin_factory *bruit_vst3_fixture_factory(void);

#define BRUIT_VST3_MAX_PARAM_QUEUES 64
#define BRUIT_VST3_MAX_POINTS_PER_QUEUE 64
#define BRUIT_VST3_MAX_EVENTS 256
#define BRUIT_VST3_MAX_MODULES 64

static int uid_eq(const vst3_tuid a, const vst3_tuid b) {
    return memcmp(a, b, 16) == 0;
}

static void uid_to_hex(const vst3_tuid uid, char out[33]) {
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 0; i < 16; ++i) {
        uint8_t b = (uint8_t)uid[i];
        out[2 * i]     = hex[b >> 4];
        out[2 * i + 1] = hex[b & 0x0F];
    }
    out[32] = '\0';
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool hex_to_uid(const char *hex, size_t len, vst3_tuid out) {
    if (len != 32) return false;
    for (int i = 0; i < 16; ++i) {
        int hi = hex_nibble(hex[2 * i]);
        int lo = hex_nibble(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (vst3_int8)((hi << 4) | lo);
    }
    return true;
}

static size_t utf16_to_utf8(const vst3_tchar *src, size_t max_chars, uint8_t *dst, size_t cap) {
    size_t out = 0;
    for (size_t i = 0; i < max_chars && src[i] != 0; ++i) {
        uint32_t cp = (uint16_t)src[i];
        if (cp >= 0xD800u && cp <= 0xDBFFu) {
            if (i + 1 < max_chars) {
                uint32_t lo = (uint16_t)src[i + 1];
                if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                    ++i;
                } else {
                    cp = 0xFFFDu;
                }
            } else {
                cp = 0xFFFDu;
            }
        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
            cp = 0xFFFDu;
        }
        if (cp < 0x80u) {
            if (out + 1 > cap) break;
            dst[out++] = (uint8_t)cp;
        } else if (cp < 0x800u) {
            if (out + 2 > cap) break;
            dst[out++] = (uint8_t)(0xC0u | (cp >> 6));
            dst[out++] = (uint8_t)(0x80u | (cp & 0x3Fu));
        } else if (cp < 0x10000u) {
            if (out + 3 > cap) break;
            dst[out++] = (uint8_t)(0xE0u | (cp >> 12));
            dst[out++] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
            dst[out++] = (uint8_t)(0x80u | (cp & 0x3Fu));
        } else {
            if (out + 4 > cap) break;
            dst[out++] = (uint8_t)(0xF0u | (cp >> 18));
            dst[out++] = (uint8_t)(0x80u | ((cp >> 12) & 0x3Fu));
            dst[out++] = (uint8_t)(0x80u | ((cp >> 6) & 0x3Fu));
            dst[out++] = (uint8_t)(0x80u | (cp & 0x3Fu));
        }
    }
    return out;
}

static size_t copy_cstr_n(const char *src, size_t max_src, uint8_t *dst, size_t cap) {
    if (!src || !dst || cap == 0) return 0;
    size_t n = 0;
    while (n < max_src && src[n] != '\0') ++n;
    if (n > cap) n = cap;
    memcpy(dst, src, n);
    return n;
}

static char *dup_slice(const uint8_t *bytes, size_t len) {
    char *s = (char *)malloc(len + 1);
    if (!s) return NULL;
    if (len > 0) memcpy(s, bytes, len);
    s[len] = '\0';
    return s;
}

/* --- Host-side COM objects: IHostApplication, IComponentHandler, IBStream --- */

typedef struct {
    const vst3_ihost_application_vtbl *vtbl;
} HostApp;

static vst3_tresult VST3_CALL host_app_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (uid_eq(iid, VST3_IID_FUNKNOWN) || uid_eq(iid, VST3_IID_IHOST_APPLICATION)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}
static vst3_uint32 VST3_CALL host_static_ref(void *self) { (void)self; return 1; }
static vst3_tresult VST3_CALL host_app_get_name(void *self, vst3_string128 name) {
    (void)self;
    static const char label[] = "bruit";
    for (size_t i = 0; i < sizeof(label); ++i) name[i] = (vst3_tchar)label[i];
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL host_app_create_instance(void *self, vst3_tuid cid, vst3_tuid iid, void **obj) {
    (void)self; (void)cid; (void)iid;
    if (obj) *obj = NULL;
    return VST3_K_NOT_IMPLEMENTED;
}

static const vst3_ihost_application_vtbl g_host_app_vtbl = {
    host_app_qi, host_static_ref, host_static_ref,
    host_app_get_name, host_app_create_instance
};
static HostApp g_host_app = { &g_host_app_vtbl };

typedef struct {
    const vst3_icomponent_handler_vtbl *vtbl;
    uint32_t restart_flags;
} HostHandler;

static vst3_tresult VST3_CALL handler_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (uid_eq(iid, VST3_IID_FUNKNOWN) || uid_eq(iid, VST3_IID_ICOMPONENT_HANDLER)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}
static vst3_tresult VST3_CALL handler_begin_edit(void *self, vst3_param_id id) { (void)self; (void)id; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL handler_perform_edit(void *self, vst3_param_id id, vst3_param_value v) { (void)self; (void)id; (void)v; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL handler_end_edit(void *self, vst3_param_id id) { (void)self; (void)id; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL handler_restart(void *self, vst3_int32 flags) {
    HostHandler *h = (HostHandler *)self;
    h->restart_flags |= (uint32_t)flags;
    return VST3_K_RESULT_OK;
}
static const vst3_icomponent_handler_vtbl g_handler_vtbl = {
    handler_qi, host_static_ref, host_static_ref,
    handler_begin_edit, handler_perform_edit, handler_end_edit, handler_restart
};

/* --- In-memory IBStream for getState / setState --- */

typedef struct {
    const vst3_ibstream_vtbl *vtbl;
    uint8_t *data;
    size_t len;
    size_t cap;
    size_t pos;
    bool writable;
} MemStream;

static vst3_tresult VST3_CALL memstream_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (uid_eq(iid, VST3_IID_FUNKNOWN) || uid_eq(iid, VST3_IID_IBSTREAM)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}

static vst3_tresult VST3_CALL memstream_read(void *self, void *buffer, vst3_int32 num_bytes, vst3_int32 *num_read) {
    MemStream *s = (MemStream *)self;
    if (num_bytes < 0 || !buffer) return VST3_K_INVALID_ARG;
    size_t avail = s->pos < s->len ? (s->len - s->pos) : 0;
    size_t take = (size_t)num_bytes < avail ? (size_t)num_bytes : avail;
    if (take > 0) memcpy(buffer, s->data + s->pos, take);
    s->pos += take;
    if (num_read) *num_read = (vst3_int32)take;
    return VST3_K_RESULT_OK;
}

static vst3_tresult VST3_CALL memstream_write(void *self, void *buffer, vst3_int32 num_bytes, vst3_int32 *num_written) {
    MemStream *s = (MemStream *)self;
    if (!s->writable || num_bytes < 0 || (!buffer && num_bytes > 0)) return VST3_K_INVALID_ARG;
    if ((size_t)num_bytes > SIZE_MAX - s->pos) return VST3_K_OUT_OF_MEMORY;
    size_t need = s->pos + (size_t)num_bytes;
    if (need > s->cap) {
        size_t new_cap = (s->cap && s->cap <= SIZE_MAX / 2) ? s->cap * 2 : 256;
        if (new_cap < need) {
            while (new_cap < need) {
                if (new_cap > SIZE_MAX / 2) { new_cap = need; break; }
                new_cap *= 2;
            }
        }
        uint8_t *grown = (uint8_t *)realloc(s->data, new_cap);
        if (!grown) return VST3_K_OUT_OF_MEMORY;
        s->data = grown;
        s->cap = new_cap;
    }
    if (num_bytes > 0) memcpy(s->data + s->pos, buffer, (size_t)num_bytes);
    s->pos += (size_t)num_bytes;
    if (s->pos > s->len) s->len = s->pos;
    if (num_written) *num_written = num_bytes;
    return VST3_K_RESULT_OK;
}

static vst3_tresult VST3_CALL memstream_seek(void *self, vst3_int64 pos, vst3_int32 mode, vst3_int64 *result) {
    MemStream *s = (MemStream *)self;
    size_t target = 0;
    if (mode == VST3_SEEK_SET) {
        if (pos <= 0) target = 0;
        else if ((uint64_t)pos >= (uint64_t)s->len) target = s->len;
        else target = (size_t)pos;
    } else if (mode == VST3_SEEK_CUR || mode == VST3_SEEK_END) {
        size_t base = (mode == VST3_SEEK_CUR) ? s->pos : s->len;
        if (pos < 0) {
            uint64_t mag = (uint64_t)(-(pos + 1)) + 1u;
            target = (mag >= (uint64_t)base) ? 0 : (size_t)((uint64_t)base - mag);
        } else {
            uint64_t add = (uint64_t)pos;
            uint64_t rem = (uint64_t)(s->len - base);
            target = (add >= rem) ? s->len : (size_t)(base + add);
        }
    } else {
        return VST3_K_INVALID_ARG;
    }
    s->pos = target;
    if (result) *result = (vst3_int64)target;
    return VST3_K_RESULT_OK;
}

static vst3_tresult VST3_CALL memstream_tell(void *self, vst3_int64 *pos) {
    MemStream *s = (MemStream *)self;
    if (!pos) return VST3_K_INVALID_ARG;
    *pos = (vst3_int64)s->pos;
    return VST3_K_RESULT_OK;
}

static const vst3_ibstream_vtbl g_memstream_vtbl = {
    memstream_qi, host_static_ref, host_static_ref,
    memstream_read, memstream_write, memstream_seek, memstream_tell
};

/* --- Zero-allocation preallocated IParamValueQueue / IParameterChanges / IEventList --- */

typedef struct {
    const vst3_iparam_value_queue_vtbl *vtbl;
    vst3_param_id param_id;
    int32_t count;
    int32_t offsets[BRUIT_VST3_MAX_POINTS_PER_QUEUE];
    double values[BRUIT_VST3_MAX_POINTS_PER_QUEUE];
} ParamQueue;

static vst3_tresult VST3_CALL pq_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (uid_eq(iid, VST3_IID_FUNKNOWN) || uid_eq(iid, VST3_IID_IPARAM_VALUE_QUEUE)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}
static vst3_param_id VST3_CALL pq_get_id(void *self) { return ((ParamQueue *)self)->param_id; }
static vst3_int32 VST3_CALL pq_get_count(void *self) { return ((ParamQueue *)self)->count; }
static vst3_tresult VST3_CALL pq_get_point(void *self, vst3_int32 idx, vst3_int32 *offset, vst3_param_value *val) {
    ParamQueue *q = (ParamQueue *)self;
    if (idx < 0 || idx >= q->count || !offset || !val) return VST3_K_INVALID_ARG;
    *offset = q->offsets[idx];
    *val = q->values[idx];
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL pq_add_point(void *self, vst3_int32 offset, vst3_param_value val, vst3_int32 *idx) {
    ParamQueue *q = (ParamQueue *)self;
    for (int32_t i = 0; i < q->count; ++i) {
        if (q->offsets[i] == offset) {
            q->values[i] = val;
            if (idx) *idx = i;
            return VST3_K_RESULT_OK;
        }
    }
    if (q->count >= BRUIT_VST3_MAX_POINTS_PER_QUEUE) return VST3_K_OUT_OF_MEMORY;
    int32_t pos = q->count;
    while (pos > 0 && q->offsets[pos - 1] > offset) {
        q->offsets[pos] = q->offsets[pos - 1];
        q->values[pos] = q->values[pos - 1];
        --pos;
    }
    q->offsets[pos] = offset;
    q->values[pos] = val;
    q->count++;
    if (idx) *idx = pos;
    return VST3_K_RESULT_OK;
}
static const vst3_iparam_value_queue_vtbl g_pq_vtbl = {
    pq_qi, host_static_ref, host_static_ref,
    pq_get_id, pq_get_count, pq_get_point, pq_add_point
};

typedef struct {
    const vst3_iparameter_changes_vtbl *vtbl;
    int32_t count;
    ParamQueue queues[BRUIT_VST3_MAX_PARAM_QUEUES];
} ParamChanges;

static vst3_tresult VST3_CALL pc_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (uid_eq(iid, VST3_IID_FUNKNOWN) || uid_eq(iid, VST3_IID_IPARAMETER_CHANGES)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}
static vst3_int32 VST3_CALL pc_get_count(void *self) { return ((ParamChanges *)self)->count; }
static vst3_iparam_value_queue *VST3_CALL pc_get_data(void *self, vst3_int32 idx) {
    ParamChanges *pc = (ParamChanges *)self;
    if (idx < 0 || idx >= pc->count) return NULL;
    return (vst3_iparam_value_queue *)&pc->queues[idx];
}
static vst3_iparam_value_queue *VST3_CALL pc_add_data(void *self, const vst3_param_id *id, vst3_int32 *idx) {
    ParamChanges *pc = (ParamChanges *)self;
    if (!id) return NULL;
    for (int32_t i = 0; i < pc->count; ++i) {
        if (pc->queues[i].param_id == *id) {
            if (idx) *idx = i;
            return (vst3_iparam_value_queue *)&pc->queues[i];
        }
    }
    if (pc->count >= BRUIT_VST3_MAX_PARAM_QUEUES) return NULL;
    int32_t slot = pc->count++;
    pc->queues[slot].vtbl = &g_pq_vtbl;
    pc->queues[slot].param_id = *id;
    pc->queues[slot].count = 0;
    if (idx) *idx = slot;
    return (vst3_iparam_value_queue *)&pc->queues[slot];
}
static const vst3_iparameter_changes_vtbl g_pc_vtbl = {
    pc_qi, host_static_ref, host_static_ref,
    pc_get_count, pc_get_data, pc_add_data
};

typedef struct {
    const vst3_ievent_list_vtbl *vtbl;
    int32_t count;
    vst3_event events[BRUIT_VST3_MAX_EVENTS];
} EventList;

static vst3_tresult VST3_CALL ev_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (uid_eq(iid, VST3_IID_FUNKNOWN) || uid_eq(iid, VST3_IID_IEVENT_LIST)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}
static vst3_int32 VST3_CALL ev_get_count(void *self) { return ((EventList *)self)->count; }
static vst3_tresult VST3_CALL ev_get_event(void *self, vst3_int32 idx, vst3_event *e) {
    EventList *el = (EventList *)self;
    if (idx < 0 || idx >= el->count || !e) return VST3_K_INVALID_ARG;
    *e = el->events[idx];
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL ev_add_event(void *self, vst3_event *e) {
    EventList *el = (EventList *)self;
    if (!e || el->count >= BRUIT_VST3_MAX_EVENTS) return VST3_K_OUT_OF_MEMORY;
    int32_t pos = el->count;
    while (pos > 0 && el->events[pos - 1].sample_offset > e->sample_offset) {
        el->events[pos] = el->events[pos - 1];
        --pos;
    }
    el->events[pos] = *e;
    el->count++;
    return VST3_K_RESULT_OK;
}
static const vst3_ievent_list_vtbl g_ev_vtbl = {
    ev_qi, host_static_ref, host_static_ref,
    ev_get_count, ev_get_event, ev_add_event
};

/* --- Refcounted dynamic library module registry --- */

typedef struct {
    char path[PATH_MAX];
    void *dl;
#if defined(__APPLE__)
    void *cf_bundle;
#endif
    bool (*exit_fn)(void);
    vst3_iplugin_factory *factory;
    int refcount;
    bool is_fixture;
} LoadedModule;

static pthread_mutex_t g_mod_lock = PTHREAD_MUTEX_INITIALIZER;
static LoadedModule g_modules[BRUIT_VST3_MAX_MODULES];

#if defined(__APPLE__)
/* Dynamically bind the 6 CoreFoundation symbols needed for .vst3 CFBundleRef
 * so bruit.vst3 requires zero -framework linker flags in package.blood. */
typedef void *cf_ref_t;
typedef struct {
    void *lib;
    cf_ref_t (*str_create)(cf_ref_t, const char *, uint32_t);
    cf_ref_t (*url_create_path)(cf_ref_t, cf_ref_t, int32_t, bool);
    cf_ref_t (*bundle_create)(cf_ref_t, cf_ref_t);
    cf_ref_t (*bundle_copy_exec)(cf_ref_t);
    bool     (*url_get_fs_rep)(cf_ref_t, bool, uint8_t *, long);
    void     (*cf_release)(cf_ref_t);
} CfApi;

static CfApi g_cf;
static pthread_once_t g_cf_once = PTHREAD_ONCE_INIT;

static void cf_load_once(void) {
    void *lib = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) return;
    cf_ref_t (*str_create)(cf_ref_t, const char *, uint32_t)        = (cf_ref_t (*)(cf_ref_t, const char *, uint32_t))dlsym(lib, "CFStringCreateWithCString");
    cf_ref_t (*url_create_path)(cf_ref_t, cf_ref_t, int32_t, bool)  = (cf_ref_t (*)(cf_ref_t, cf_ref_t, int32_t, bool))dlsym(lib, "CFURLCreateWithFileSystemPath");
    cf_ref_t (*bundle_create)(cf_ref_t, cf_ref_t)                   = (cf_ref_t (*)(cf_ref_t, cf_ref_t))dlsym(lib, "CFBundleCreate");
    cf_ref_t (*bundle_copy_exec)(cf_ref_t)                          = (cf_ref_t (*)(cf_ref_t))dlsym(lib, "CFBundleCopyExecutableURL");
    bool     (*url_get_fs_rep)(cf_ref_t, bool, uint8_t *, long)     = (bool (*)(cf_ref_t, bool, uint8_t *, long))dlsym(lib, "CFURLGetFileSystemRepresentation");
    void     (*cf_release)(cf_ref_t)                                = (void (*)(cf_ref_t))dlsym(lib, "CFRelease");
    if (!str_create || !url_create_path || !bundle_create ||
        !bundle_copy_exec || !url_get_fs_rep || !cf_release) {
        return;
    }
    g_cf.str_create       = str_create;
    g_cf.url_create_path  = url_create_path;
    g_cf.bundle_create    = bundle_create;
    g_cf.bundle_copy_exec = bundle_copy_exec;
    g_cf.url_get_fs_rep   = url_get_fs_rep;
    g_cf.cf_release       = cf_release;
    g_cf.lib              = lib;
}

static bool cf_load(void) {
    pthread_once(&g_cf_once, cf_load_once);
    return g_cf.lib != NULL;
}
#endif

static bool resolve_module_binary(const char *input_path, char out_bin[PATH_MAX]
#if defined(__APPLE__)
    , void **out_bundle
#endif
) {
    struct stat st;
    if (stat(input_path, &st) != 0) return false;
    if (!S_ISDIR(st.st_mode)) {
        if (strlen(input_path) >= PATH_MAX) return false;
        strcpy(out_bin, input_path);
#if defined(__APPLE__)
        if (out_bundle) *out_bundle = NULL;
#endif
        return true;
    }
#if defined(__APPLE__)
    if (out_bundle) *out_bundle = NULL;
    if (cf_load()) {
        /* kCFStringEncodingUTF8 = 0x08000100, kCFURLPOSIXPathStyle = 0 */
        cf_ref_t cf_path = g_cf.str_create(NULL, input_path, 0x08000100u);
        if (cf_path) {
            cf_ref_t url = g_cf.url_create_path(NULL, cf_path, 0, true);
            g_cf.cf_release(cf_path);
            if (url) {
                cf_ref_t bundle = g_cf.bundle_create(NULL, url);
                g_cf.cf_release(url);
                if (bundle) {
                    cf_ref_t exec_url = g_cf.bundle_copy_exec(bundle);
                    if (exec_url) {
                        bool ok = g_cf.url_get_fs_rep(exec_url, true, (uint8_t *)out_bin, PATH_MAX);
                        g_cf.cf_release(exec_url);
                        if (ok) {
                            if (out_bundle) *out_bundle = bundle;
                            else g_cf.cf_release(bundle);
                            return true;
                        }
                    }
                    g_cf.cf_release(bundle);
                }
            }
        }
    }
    /* POSIX fallback: first regular file in Contents/MacOS/. */
    char dir_path[PATH_MAX];
    int n = snprintf(dir_path, sizeof(dir_path), "%s/Contents/MacOS", input_path);
    if (n <= 0 || (size_t)n >= sizeof(dir_path)) return false;
    DIR *d = opendir(dir_path);
    if (!d) return false;
    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        int m = snprintf(out_bin, PATH_MAX, "%s/%s", dir_path, ent->d_name);
        if (m > 0 && (size_t)m < PATH_MAX) {
            struct stat fst;
            if (stat(out_bin, &fst) == 0 && S_ISREG(fst.st_mode)) { found = true; break; }
        }
    }
    closedir(d);
    return found;
#else
    const char *arch =
#if defined(__aarch64__)
        "aarch64-linux";
#elif defined(__x86_64__)
        "x86_64-linux";
#else
        "linux";
#endif
    char dir_path[PATH_MAX];
    int n = snprintf(dir_path, sizeof(dir_path), "%s/Contents/%s", input_path, arch);
    if (n <= 0 || (size_t)n >= sizeof(dir_path)) return false;

    /* Prefer <bundle_name>.so per VST3 bundle layout before falling back to first regular .so. */
    const char *base = strrchr(input_path, '/');
    base = base ? base + 1 : input_path;
    size_t blen = strlen(base);
    while (blen > 0 && base[blen - 1] == '/') --blen;
    if (blen > 5 && strncmp(base + blen - 5, ".vst3", 5) == 0) {
        size_t stem = blen - 5;
        int m = snprintf(out_bin, PATH_MAX, "%s/%.*s.so", dir_path, (int)stem, base);
        if (m > 0 && (size_t)m < PATH_MAX) {
            struct stat fst;
            if (stat(out_bin, &fst) == 0 && S_ISREG(fst.st_mode)) return true;
        }
    }

    DIR *d = opendir(dir_path);
    if (!d) return false;
    struct dirent *ent;
    bool found = false;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        size_t len = strlen(ent->d_name);
        if (len > 3 && strcmp(ent->d_name + len - 3, ".so") == 0) {
            int m = snprintf(out_bin, PATH_MAX, "%s/%s", dir_path, ent->d_name);
            if (m > 0 && (size_t)m < PATH_MAX) {
                struct stat fst;
                if (stat(out_bin, &fst) == 0 && S_ISREG(fst.st_mode)) { found = true; break; }
            }
        }
    }
    closedir(d);
    return found;
#endif
}

static LoadedModule *acquire_module(const char *path) {
    if (strcmp(path, "@fixture") == 0) {
        pthread_mutex_lock(&g_mod_lock);
        for (int i = 0; i < BRUIT_VST3_MAX_MODULES; ++i) {
            if (g_modules[i].refcount > 0 && g_modules[i].is_fixture) {
                g_modules[i].refcount++;
                pthread_mutex_unlock(&g_mod_lock);
                return &g_modules[i];
            }
        }
        int slot = -1;
        for (int i = 0; i < BRUIT_VST3_MAX_MODULES; ++i) {
            if (g_modules[i].refcount == 0) { slot = i; break; }
        }
        if (slot < 0) {
            pthread_mutex_unlock(&g_mod_lock);
            return NULL;
        }
        LoadedModule *mod = &g_modules[slot];
        memset(mod, 0, sizeof(*mod));
        strcpy(mod->path, "@fixture");
        mod->factory = bruit_vst3_fixture_factory();
        mod->refcount = 1;
        mod->is_fixture = true;
        pthread_mutex_unlock(&g_mod_lock);
        return mod;
    }
    char bin_path[PATH_MAX];
    char canon_path[PATH_MAX];
#if defined(__APPLE__)
    void *bundle = NULL;
    if (!resolve_module_binary(path, bin_path, &bundle)) return NULL;
#else
    if (!resolve_module_binary(path, bin_path)) return NULL;
#endif
    const char *key_path = realpath(bin_path, canon_path) ? canon_path : bin_path;
    pthread_mutex_lock(&g_mod_lock);
    for (int i = 0; i < BRUIT_VST3_MAX_MODULES; ++i) {
        if (g_modules[i].refcount > 0 && strcmp(g_modules[i].path, key_path) == 0) {
            g_modules[i].refcount++;
            pthread_mutex_unlock(&g_mod_lock);
#if defined(__APPLE__)
            if (bundle && g_cf.cf_release) g_cf.cf_release(bundle);
#endif
            return &g_modules[i];
        }
    }
    int slot = -1;
    for (int i = 0; i < BRUIT_VST3_MAX_MODULES; ++i) {
        if (g_modules[i].refcount == 0) { slot = i; break; }
    }
    if (slot < 0) {
        pthread_mutex_unlock(&g_mod_lock);
#if defined(__APPLE__)
        if (bundle && g_cf.cf_release) g_cf.cf_release(bundle);
#endif
        return NULL;
    }

    void *dl = dlopen(key_path, RTLD_LAZY | RTLD_LOCAL);
    if (!dl) {
        pthread_mutex_unlock(&g_mod_lock);
#if defined(__APPLE__)
        if (bundle && g_cf.cf_release) g_cf.cf_release(bundle);
#endif
        return NULL;
    }
#if defined(__APPLE__)
    typedef bool (*bundle_entry_fn)(void *);
    bundle_entry_fn entry = (bundle_entry_fn)dlsym(dl, "bundleEntry");
    bool (*exit_fn)(void) = (bool (*)(void))dlsym(dl, "bundleExit");
    if (entry && (!bundle || !entry(bundle))) {
        dlclose(dl);
        pthread_mutex_unlock(&g_mod_lock);
        if (bundle && g_cf.cf_release) g_cf.cf_release(bundle);
        return NULL;
    }
#else
    typedef bool (*mod_entry_fn)(void *);
    mod_entry_fn entry = (mod_entry_fn)dlsym(dl, "ModuleEntry");
    bool (*exit_fn)(void) = (bool (*)(void))dlsym(dl, "ModuleExit");
    if (entry && !entry(dl)) {
        dlclose(dl);
        pthread_mutex_unlock(&g_mod_lock);
        return NULL;
    }
#endif
    vst3_get_factory_fn get_factory = (vst3_get_factory_fn)dlsym(dl, "GetPluginFactory");
    vst3_iplugin_factory *factory = get_factory ? get_factory() : NULL;
    if (!factory) {
        if (exit_fn) exit_fn();
        dlclose(dl);
        pthread_mutex_unlock(&g_mod_lock);
#if defined(__APPLE__)
        if (bundle && g_cf.cf_release) g_cf.cf_release(bundle);
#endif
        return NULL;
    }

    LoadedModule *mod = &g_modules[slot];
    memset(mod, 0, sizeof(*mod));
    snprintf(mod->path, sizeof(mod->path), "%s", key_path);
    mod->dl = dl;
#if defined(__APPLE__)
    mod->cf_bundle = bundle;
#endif
    mod->exit_fn = exit_fn;
    mod->factory = factory;
    mod->refcount = 1;
    pthread_mutex_unlock(&g_mod_lock);
    return mod;
}

static void release_module(LoadedModule *mod) {
    if (!mod) return;
    pthread_mutex_lock(&g_mod_lock);
    if (mod->refcount > 0 && --mod->refcount == 0) {
        if (mod->factory) mod->factory->vtbl->release(mod->factory);
        if (mod->exit_fn) mod->exit_fn();
        if (mod->dl) dlclose(mod->dl);
#if defined(__APPLE__)
        if (mod->cf_bundle && g_cf.cf_release) g_cf.cf_release(mod->cf_bundle);
#endif
        memset(mod, 0, sizeof(*mod));
    }
    pthread_mutex_unlock(&g_mod_lock);
}

/* --- Hosted Plugin Instance --- */

typedef struct {
    LoadedModule *mod;
    vst3_icomponent *component;
    vst3_iaudio_processor *processor;
    vst3_iedit_controller *controller;
    bool comp_initialized;
    bool ctrl_initialized;
    bool active;
    bool processing;
    bool controller_separate;
    vst3_iconnection_point *comp_cp;
    vst3_iconnection_point *ctrl_cp;
    HostHandler handler;

    uint32_t sample_rate;
    uint32_t max_block;
    int32_t process_mode;
    bool use_f64;
    int32_t in_audio_buses;
    int32_t out_audio_buses;
    uint32_t input_channels;
    uint32_t output_channels;
    bool has_event_input;

    vst3_audio_bus_buffers *in_buses_buf;
    vst3_audio_bus_buffers *out_buses_buf;
    float *in_l32;
    float *in_r32;
    float *out_l32;
    float *out_r32;
    double *in_l64;
    double *in_r64;
    double *out_l64;
    double *out_r64;

    ParamChanges in_params;
    ParamChanges chunk_params;
    ParamChanges out_params;
    EventList in_events;
    EventList chunk_events;
    EventList out_events;
    vst3_process_context ctx;
} HostedPlugin;

static HostedPlugin *from_handle(uint64_t handle) {
    return (HostedPlugin *)(uintptr_t)handle;
}

/* --- Directory scanning for .vst3 bundles --- */

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
} PathSink;

static void sink_append(PathSink *s, const char *path) {
    size_t n = strlen(path);
    if (s->len + n + 1 > s->cap) return;
    memcpy(s->buf + s->len, path, n);
    s->len += n;
    s->buf[s->len++] = '\n';
}

static void scan_dir(const char *root, PathSink *sink, int depth) {
    if (depth > 4) return;
    DIR *d = opendir(root);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char full[PATH_MAX];
        int n = snprintf(full, sizeof(full), "%s/%s", root, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(full)) continue;
        size_t nl = strlen(ent->d_name);
        if (nl > 5 && strcmp(ent->d_name + nl - 5, ".vst3") == 0) {
            sink_append(sink, full);
        } else {
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
                scan_dir(full, sink, depth + 1);
            }
        }
    }
    closedir(d);
}

int32_t bruit_vst3_scan(uint8_t *out, size_t cap) {
    if (!out || cap == 0) return -1;
    PathSink sink = { out, cap, 0 };
    const char *home = getenv("HOME");
    char user_dir[PATH_MAX];
#if defined(__APPLE__)
    scan_dir("/Library/Audio/Plug-Ins/VST3", &sink, 0);
    if (home) {
        int sn = snprintf(user_dir, sizeof(user_dir), "%s/Library/Audio/Plug-Ins/VST3", home);
        if (sn > 0 && (size_t)sn < sizeof(user_dir)) scan_dir(user_dir, &sink, 0);
    }
#else
    scan_dir("/usr/lib/vst3", &sink, 0);
    scan_dir("/usr/local/lib/vst3", &sink, 0);
    if (home) {
        int sn = snprintf(user_dir, sizeof(user_dir), "%s/.vst3", home);
        if (sn > 0 && (size_t)sn < sizeof(user_dir)) scan_dir(user_dir, &sink, 0);
    }
#endif
    return (int32_t)sink.len;
}

/* --- Factory class probing --- */

int32_t bruit_vst3_class_count(const uint8_t *path_bytes, size_t path_len) {
    char *path = dup_slice(path_bytes, path_len);
    if (!path) return -1;
    LoadedModule *mod = acquire_module(path);
    free(path);
    if (!mod) return -2;
    int32_t count = mod->factory->vtbl->count_classes(mod->factory);
    release_module(mod);
    return count;
}

int32_t bruit_vst3_class_info(
    const uint8_t *path_bytes, size_t path_len, int32_t index,
    uint8_t *id_out, size_t id_cap,
    uint8_t *name_out, size_t name_cap,
    uint8_t *cat_out, size_t cat_cap,
    uint8_t *subcat_out, size_t subcat_cap,
    uint8_t *vendor_out, size_t vendor_cap,
    uint8_t *ver_out, size_t ver_cap,
    uint32_t *lens_out, size_t lens_len
) {
    if (!lens_out || lens_len < 6) return -1;
    char *path = dup_slice(path_bytes, path_len);
    if (!path) return -1;
    LoadedModule *mod = acquire_module(path);
    free(path);
    if (!mod) return -2;

    vst3_iplugin_factory2 *f2 = NULL;
    vst3_pclass_info2 info2;
    memset(&info2, 0, sizeof(info2));
    bool got = false;
    if (mod->factory->vtbl->query_interface(mod->factory, VST3_IID_IPLUGIN_FACTORY2, (void **)&f2) == VST3_K_RESULT_OK && f2) {
        got = (f2->vtbl->get_class_info2(f2, index, &info2) == VST3_K_RESULT_OK);
        f2->vtbl->release(f2);
    }
    if (!got) {
        vst3_pclass_info info1;
        memset(&info1, 0, sizeof(info1));
        if (mod->factory->vtbl->get_class_info(mod->factory, index, &info1) != VST3_K_RESULT_OK) {
            release_module(mod);
            return -3;
        }
        memcpy(info2.cid, info1.cid, 16);
        memcpy(info2.category, info1.category, sizeof(info1.category));
        memcpy(info2.name, info1.name, sizeof(info1.name));
    }
    char hex[33];
    uid_to_hex(info2.cid, hex);
    lens_out[0] = (uint32_t)copy_cstr_n(hex, 32, id_out, id_cap);
    lens_out[1] = (uint32_t)copy_cstr_n(info2.name, sizeof(info2.name), name_out, name_cap);
    lens_out[2] = (uint32_t)copy_cstr_n(info2.category, sizeof(info2.category), cat_out, cat_cap);
    lens_out[3] = (uint32_t)copy_cstr_n(info2.sub_categories, sizeof(info2.sub_categories), subcat_out, subcat_cap);
    lens_out[4] = (uint32_t)copy_cstr_n(info2.vendor, sizeof(info2.vendor), vendor_out, vendor_cap);
    lens_out[5] = (uint32_t)copy_cstr_n(info2.version, sizeof(info2.version), ver_out, ver_cap);
    release_module(mod);
    return 0;
}

/* --- Open / Close --- */

static void destroy_plugin(HostedPlugin *p) {
    if (!p) return;
    if (p->processor && p->processing) {
        p->processor->vtbl->set_processing(p->processor, 0);
        p->processing = false;
    }
    if (p->component && p->active) {
        p->component->vtbl->set_active(p->component, 0);
        p->active = false;
    }
    if (p->comp_cp && p->ctrl_cp) {
        p->comp_cp->vtbl->disconnect(p->comp_cp, p->ctrl_cp);
        p->ctrl_cp->vtbl->disconnect(p->ctrl_cp, p->comp_cp);
    }
    if (p->comp_cp) p->comp_cp->vtbl->release(p->comp_cp);
    if (p->ctrl_cp) p->ctrl_cp->vtbl->release(p->ctrl_cp);
    if (p->controller) {
        if (!p->controller_separate || p->ctrl_initialized) {
            p->controller->vtbl->set_component_handler(p->controller, NULL);
        }
        if (p->controller_separate && p->ctrl_initialized) {
            p->controller->vtbl->terminate(p->controller);
        }
        p->controller->vtbl->release(p->controller);
    }
    if (p->processor) p->processor->vtbl->release(p->processor);
    if (p->component) {
        if (p->comp_initialized) p->component->vtbl->terminate(p->component);
        p->component->vtbl->release(p->component);
    }
    release_module(p->mod);
    free(p->in_buses_buf);
    free(p->out_buses_buf);
    free(p->in_l32);
    free(p->in_r32);
    free(p->out_l32);
    free(p->out_r32);
    free(p->in_l64);
    free(p->in_r64);
    free(p->out_l64);
    free(p->out_r64);
    free(p);
}

static uint32_t speaker_count(vst3_speaker_arrangement arr) {
    uint32_t c = 0;
    while (arr != 0) {
        c += (uint32_t)(arr & 1u);
        arr >>= 1;
    }
    return c;
}

int32_t bruit_vst3_open(
    const uint8_t *path_bytes, size_t path_len,
    const uint8_t *cid_bytes, size_t cid_len,
    uint32_t rate, uint32_t max_block, int32_t offline,
    uint64_t *handle_out
) {
    if (!handle_out || rate == 0 || max_block == 0 || max_block > 65536) return -1;
    *handle_out = 0;

    char *path = dup_slice(path_bytes, path_len);
    if (!path) return -1;
    LoadedModule *mod = acquire_module(path);
    free(path);
    if (!mod) return -2;

    vst3_tuid target_cid;
    memset(target_cid, 0, 16);
    if (cid_len > 0) {
        if (!hex_to_uid((const char *)cid_bytes, cid_len, target_cid)) {
            release_module(mod);
            return -3;
        }
    } else {
        int32_t count = mod->factory->vtbl->count_classes(mod->factory);
        bool found = false;
        for (int32_t i = 0; i < count; ++i) {
            vst3_pclass_info info;
            memset(&info, 0, sizeof(info));
            if (mod->factory->vtbl->get_class_info(mod->factory, i, &info) == VST3_K_RESULT_OK &&
                strncmp(info.category, "Audio Module Class", sizeof(info.category)) == 0) {
                memcpy(target_cid, info.cid, 16);
                found = true;
                break;
            }
        }
        if (!found) {
            release_module(mod);
            return -4;
        }
    }

    HostedPlugin *p = (HostedPlugin *)calloc(1, sizeof(HostedPlugin));
    if (!p) { release_module(mod); return -5; }
    p->mod = mod;
    p->sample_rate = rate;
    p->max_block = max_block;
    p->process_mode = offline ? VST3_MODE_OFFLINE : VST3_MODE_REALTIME;
    p->handler.vtbl = &g_handler_vtbl;
    p->in_params.vtbl = &g_pc_vtbl;
    p->chunk_params.vtbl = &g_pc_vtbl;
    p->out_params.vtbl = &g_pc_vtbl;
    p->in_events.vtbl = &g_ev_vtbl;
    p->chunk_events.vtbl = &g_ev_vtbl;
    p->out_events.vtbl = &g_ev_vtbl;

    void *comp_raw = NULL;
    if (mod->factory->vtbl->create_instance(mod->factory, (vst3_fidstring)target_cid, (vst3_fidstring)VST3_IID_ICOMPONENT, &comp_raw) != VST3_K_RESULT_OK || !comp_raw) {
        destroy_plugin(p);
        return -6;
    }
    p->component = (vst3_icomponent *)comp_raw;
    if (p->component->vtbl->initialize(p->component, (vst3_funknown *)&g_host_app) != VST3_K_RESULT_OK) {
        destroy_plugin(p);
        return -7;
    }
    p->comp_initialized = true;

    void *proc_raw = NULL;
    if (p->component->vtbl->query_interface(p->component, VST3_IID_IAUDIO_PROCESSOR, &proc_raw) != VST3_K_RESULT_OK || !proc_raw) {
        destroy_plugin(p);
        return -8;
    }
    p->processor = (vst3_iaudio_processor *)proc_raw;

    /* Resolve IEditController (single-component first, then split-component). */
    void *ctrl_raw = NULL;
    if (p->component->vtbl->query_interface(p->component, VST3_IID_IEDIT_CONTROLLER, &ctrl_raw) == VST3_K_RESULT_OK && ctrl_raw) {
        p->controller = (vst3_iedit_controller *)ctrl_raw;
        p->controller_separate = false;
    } else {
        vst3_tuid ctrl_cid;
        memset(ctrl_cid, 0, 16);
        if (p->component->vtbl->get_controller_class_id(p->component, ctrl_cid) == VST3_K_RESULT_OK) {
            if (mod->factory->vtbl->create_instance(mod->factory, (vst3_fidstring)ctrl_cid, (vst3_fidstring)VST3_IID_IEDIT_CONTROLLER, &ctrl_raw) == VST3_K_RESULT_OK && ctrl_raw) {
                p->controller = (vst3_iedit_controller *)ctrl_raw;
                p->controller_separate = true;
                if (p->controller->vtbl->initialize(p->controller, (vst3_funknown *)&g_host_app) != VST3_K_RESULT_OK) {
                    p->controller->vtbl->release(p->controller);
                    p->controller = NULL;
                    p->controller_separate = false;
                } else {
                    p->ctrl_initialized = true;
                }
            }
        }
    }

    if (p->controller) {
        p->controller->vtbl->set_component_handler(p->controller, (vst3_icomponent_handler *)&p->handler);
        if (p->controller_separate) {
            void *cp1 = NULL, *cp2 = NULL;
            if (p->component->vtbl->query_interface(p->component, VST3_IID_ICONNECTION_POINT, &cp1) == VST3_K_RESULT_OK &&
                p->controller->vtbl->query_interface(p->controller, VST3_IID_ICONNECTION_POINT, &cp2) == VST3_K_RESULT_OK &&
                cp1 && cp2) {
                p->comp_cp = (vst3_iconnection_point *)cp1;
                p->ctrl_cp = (vst3_iconnection_point *)cp2;
                p->comp_cp->vtbl->connect(p->comp_cp, p->ctrl_cp);
                p->ctrl_cp->vtbl->connect(p->ctrl_cp, p->comp_cp);
            } else {
                if (cp1) ((vst3_funknown *)cp1)->vtbl->release(cp1);
                if (cp2) ((vst3_funknown *)cp2)->vtbl->release(cp2);
            }
            /* Synchronize initial component state into split controller. */
            MemStream ms = { &g_memstream_vtbl, NULL, 0, 0, 0, true };
            if (p->component->vtbl->get_state(p->component, (vst3_ibstream *)&ms) == VST3_K_RESULT_OK && ms.len > 0) {
                ms.pos = 0;
                ms.writable = false;
                p->controller->vtbl->set_component_state(p->controller, (vst3_ibstream *)&ms);
            }
            free(ms.data);
        }
    }

    /* Inspect and configure buses (all audio buses + event input). */
    int32_t in_audio_buses = p->component->vtbl->get_bus_count(p->component, VST3_MEDIA_AUDIO, VST3_DIR_INPUT);
    int32_t out_audio_buses = p->component->vtbl->get_bus_count(p->component, VST3_MEDIA_AUDIO, VST3_DIR_OUTPUT);
    int32_t in_event_buses = p->component->vtbl->get_bus_count(p->component, VST3_MEDIA_EVENT, VST3_DIR_INPUT);

    if (in_audio_buses < 0) in_audio_buses = 0;
    if (out_audio_buses < 1) {
        destroy_plugin(p);
        return -9;
    }
    p->in_audio_buses = in_audio_buses;
    p->out_audio_buses = out_audio_buses;
    p->has_event_input = in_event_buses > 0;

    vst3_speaker_arrangement *in_arrs = in_audio_buses > 0
        ? (vst3_speaker_arrangement *)calloc((size_t)in_audio_buses, sizeof(vst3_speaker_arrangement)) : NULL;
    vst3_speaker_arrangement *out_arrs = (vst3_speaker_arrangement *)calloc((size_t)out_audio_buses, sizeof(vst3_speaker_arrangement));
    if ((in_audio_buses > 0 && !in_arrs) || !out_arrs) {
        free(in_arrs);
        free(out_arrs);
        destroy_plugin(p);
        return -11;
    }

    for (int32_t b = 0; b < in_audio_buses; ++b) {
        vst3_speaker_arrangement a = VST3_SPEAKER_STEREO;
        if (p->processor->vtbl->get_bus_arrangement(p->processor, VST3_DIR_INPUT, b, &a) != VST3_K_RESULT_OK) {
            vst3_bus_info bi;
            memset(&bi, 0, sizeof(bi));
            if (p->component->vtbl->get_bus_info(p->component, VST3_MEDIA_AUDIO, VST3_DIR_INPUT, b, &bi) == VST3_K_RESULT_OK) {
                a = (bi.channel_count == 1) ? VST3_SPEAKER_MONO : (bi.channel_count == 0 ? 0u : VST3_SPEAKER_STEREO);
            }
        }
        in_arrs[b] = a;
    }
    for (int32_t b = 0; b < out_audio_buses; ++b) {
        vst3_speaker_arrangement a = VST3_SPEAKER_STEREO;
        if (p->processor->vtbl->get_bus_arrangement(p->processor, VST3_DIR_OUTPUT, b, &a) != VST3_K_RESULT_OK) {
            vst3_bus_info bi;
            memset(&bi, 0, sizeof(bi));
            if (p->component->vtbl->get_bus_info(p->component, VST3_MEDIA_AUDIO, VST3_DIR_OUTPUT, b, &bi) == VST3_K_RESULT_OK) {
                a = (bi.channel_count == 1) ? VST3_SPEAKER_MONO : VST3_SPEAKER_STEREO;
            }
        }
        out_arrs[b] = a;
    }

    /* Request mono or stereo on bus 0 (preserve 0-channel input bus if present). */
    if (in_audio_buses > 0) {
        uint32_t cnt = speaker_count(in_arrs[0]);
        if (cnt == 1) in_arrs[0] = VST3_SPEAKER_MONO;
        else if (cnt >= 2) in_arrs[0] = VST3_SPEAKER_STEREO;
    }
    {
        uint32_t cnt = speaker_count(out_arrs[0]);
        out_arrs[0] = (cnt == 1) ? VST3_SPEAKER_MONO : VST3_SPEAKER_STEREO;
    }

    p->processor->vtbl->set_bus_arrangements(p->processor, in_arrs, in_audio_buses, out_arrs, out_audio_buses);
    free(in_arrs);
    free(out_arrs);

    /* Re-query actual bus 0 channel counts and reject >2-channel bus 0 safely. */
    if (in_audio_buses > 0) {
        vst3_bus_info bi;
        memset(&bi, 0, sizeof(bi));
        vst3_speaker_arrangement actual = 0;
        uint32_t ch = 0;
        if (p->processor->vtbl->get_bus_arrangement(p->processor, VST3_DIR_INPUT, 0, &actual) == VST3_K_RESULT_OK && actual != 0) {
            ch = speaker_count(actual);
        } else if (p->component->vtbl->get_bus_info(p->component, VST3_MEDIA_AUDIO, VST3_DIR_INPUT, 0, &bi) == VST3_K_RESULT_OK && bi.channel_count > 0) {
            ch = (uint32_t)bi.channel_count;
        }
        if (ch > 2) {
            destroy_plugin(p);
            return -9;
        }
        p->input_channels = ch;
    }
    {
        vst3_bus_info bi;
        memset(&bi, 0, sizeof(bi));
        vst3_speaker_arrangement actual = 0;
        uint32_t ch = 0;
        if (p->processor->vtbl->get_bus_arrangement(p->processor, VST3_DIR_OUTPUT, 0, &actual) == VST3_K_RESULT_OK && actual != 0) {
            ch = speaker_count(actual);
        } else if (p->component->vtbl->get_bus_info(p->component, VST3_MEDIA_AUDIO, VST3_DIR_OUTPUT, 0, &bi) == VST3_K_RESULT_OK && bi.channel_count > 0) {
            ch = (uint32_t)bi.channel_count;
        }
        if (ch < 1 || ch > 2) {
            destroy_plugin(p);
            return -9;
        }
        p->output_channels = ch;
    }

    for (int32_t b = 0; b < in_audio_buses; ++b)
        p->component->vtbl->activate_bus(p->component, VST3_MEDIA_AUDIO, VST3_DIR_INPUT, b, (b == 0 && p->input_channels > 0) ? 1 : 0);
    for (int32_t b = 0; b < out_audio_buses; ++b)
        p->component->vtbl->activate_bus(p->component, VST3_MEDIA_AUDIO, VST3_DIR_OUTPUT, b, b == 0 ? 1 : 0);
    for (int32_t b = 0; b < in_event_buses; ++b)
        p->component->vtbl->activate_bus(p->component, VST3_MEDIA_EVENT, VST3_DIR_INPUT, b, b == 0 ? 1 : 0);

    /* Choose 64-bit native processing when supported, else 32-bit. */
    p->use_f64 = (p->processor->vtbl->can_process_sample_size(p->processor, VST3_SAMPLE64) == VST3_K_RESULT_OK);
    vst3_process_setup setup;
    setup.process_mode = p->process_mode;
    setup.symbolic_sample_size = p->use_f64 ? VST3_SAMPLE64 : VST3_SAMPLE32;
    setup.max_samples_per_block = (vst3_int32)max_block;
    setup.sample_rate = (double)rate;
    if (p->processor->vtbl->setup_processing(p->processor, &setup) != VST3_K_RESULT_OK) {
        destroy_plugin(p);
        return -10;
    }

    /* Preallocate bus descriptors and active-precision planar buffers (zero allocs on render). */
    if (in_audio_buses > 0) {
        p->in_buses_buf = (vst3_audio_bus_buffers *)calloc((size_t)in_audio_buses, sizeof(vst3_audio_bus_buffers));
        if (!p->in_buses_buf) { destroy_plugin(p); return -11; }
    }
    p->out_buses_buf = (vst3_audio_bus_buffers *)calloc((size_t)out_audio_buses, sizeof(vst3_audio_bus_buffers));
    if (!p->out_buses_buf) { destroy_plugin(p); return -11; }

    if (p->use_f64) {
        p->in_l64  = (double *)calloc(max_block, sizeof(double));
        p->in_r64  = (double *)calloc(max_block, sizeof(double));
        p->out_l64 = (double *)calloc(max_block, sizeof(double));
        p->out_r64 = (double *)calloc(max_block, sizeof(double));
        if (!p->in_l64 || !p->in_r64 || !p->out_l64 || !p->out_r64) {
            destroy_plugin(p);
            return -11;
        }
    } else {
        p->in_l32  = (float *)calloc(max_block, sizeof(float));
        p->in_r32  = (float *)calloc(max_block, sizeof(float));
        p->out_l32 = (float *)calloc(max_block, sizeof(float));
        p->out_r32 = (float *)calloc(max_block, sizeof(float));
        if (!p->in_l32 || !p->in_r32 || !p->out_l32 || !p->out_r32) {
            destroy_plugin(p);
            return -11;
        }
    }

    p->ctx.state = VST3_CTX_TEMPO_VALID | VST3_CTX_TIME_SIG_VALID | VST3_CTX_PROJ_TIME_MUSIC | VST3_CTX_PLAYING;
    p->ctx.sample_rate = (double)rate;
    p->ctx.tempo = 120.0;
    p->ctx.time_sig_numerator = 4;
    p->ctx.time_sig_denominator = 4;
    p->ctx.project_time_samples = 0;
    p->ctx.project_time_music = 0.0;

    if (p->component->vtbl->set_active(p->component, 1) != VST3_K_RESULT_OK) {
        destroy_plugin(p);
        return -12;
    }
    p->active = true;
    if (p->processor->vtbl->set_processing(p->processor, 1) == VST3_K_RESULT_OK) {
        p->processing = true;
    }

    *handle_out = (uint64_t)(uintptr_t)p;
    return 0;
}

int32_t bruit_vst3_close(uint64_t handle) {
    HostedPlugin *p = from_handle(handle);
    if (!p) return -1;
    destroy_plugin(p);
    return 0;
}

/* --- Transport, Parameters, Events --- */

void bruit_vst3_set_transport(uint64_t handle, double tempo, int32_t num, int32_t den, int32_t playing) {
    HostedPlugin *p = from_handle(handle);
    if (!p) return;
    if (isfinite(tempo) && tempo > 0.0) p->ctx.tempo = tempo;
    if (num > 0) p->ctx.time_sig_numerator = num;
    if (den > 0) p->ctx.time_sig_denominator = den;
    if (playing) p->ctx.state |= VST3_CTX_PLAYING;
    else p->ctx.state &= ~(uint32_t)VST3_CTX_PLAYING;
}

static double event_ppq(const HostedPlugin *p, int32_t sample_offset) {
    if (!(p->ctx.state & VST3_CTX_PLAYING) || p->ctx.sample_rate <= 0.0) {
        return p->ctx.project_time_music;
    }
    return p->ctx.project_time_music + ((double)sample_offset / p->ctx.sample_rate) * (p->ctx.tempo / 60.0);
}

int32_t bruit_vst3_queue_param(uint64_t handle, uint32_t param_id, int32_t sample_offset, double value) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !isfinite(value)) return -1;
    if (value < 0.0) value = 0.0;
    if (value > 1.0) value = 1.0;
    if (sample_offset < 0) sample_offset = 0;
    vst3_int32 qidx = 0, pidx = 0;
    vst3_param_id pid = param_id;
    vst3_iparam_value_queue *q = pc_add_data(&p->in_params, &pid, &qidx);
    if (!q) return -2;
    if (q->vtbl->add_point(q, sample_offset, value, &pidx) != VST3_K_RESULT_OK) return -3;
    return 0;
}

int32_t bruit_vst3_queue_note_on(uint64_t handle, int32_t sample_offset, int32_t channel, int32_t pitch, float velocity, int32_t note_id) {
    HostedPlugin *p = from_handle(handle);
    if (!p) return -1;
    vst3_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.bus_index = 0;
    ev.sample_offset = sample_offset < 0 ? 0 : sample_offset;
    ev.ppq_position = event_ppq(p, ev.sample_offset);
    ev.type = VST3_EVENT_NOTE_ON;
    ev.note_on.channel = (vst3_int16)channel;
    ev.note_on.pitch = (vst3_int16)pitch;
    ev.note_on.velocity = velocity;
    ev.note_on.note_id = note_id;
    return ev_add_event(&p->in_events, &ev) == VST3_K_RESULT_OK ? 0 : -2;
}

int32_t bruit_vst3_queue_note_off(uint64_t handle, int32_t sample_offset, int32_t channel, int32_t pitch, float velocity, int32_t note_id) {
    HostedPlugin *p = from_handle(handle);
    if (!p) return -1;
    vst3_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.bus_index = 0;
    ev.sample_offset = sample_offset < 0 ? 0 : sample_offset;
    ev.ppq_position = event_ppq(p, ev.sample_offset);
    ev.type = VST3_EVENT_NOTE_OFF;
    ev.note_off.channel = (vst3_int16)channel;
    ev.note_off.pitch = (vst3_int16)pitch;
    ev.note_off.velocity = velocity;
    ev.note_off.note_id = note_id;
    return ev_add_event(&p->in_events, &ev) == VST3_K_RESULT_OK ? 0 : -2;
}

int32_t bruit_vst3_queue_poly_pressure(uint64_t handle, int32_t sample_offset, int32_t channel, int32_t pitch, float pressure, int32_t note_id) {
    HostedPlugin *p = from_handle(handle);
    if (!p) return -1;
    vst3_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.bus_index = 0;
    ev.sample_offset = sample_offset < 0 ? 0 : sample_offset;
    ev.ppq_position = event_ppq(p, ev.sample_offset);
    ev.type = VST3_EVENT_POLY_PRESSURE;
    ev.poly_pressure.channel = (vst3_int16)channel;
    ev.poly_pressure.pitch = (vst3_int16)pitch;
    ev.poly_pressure.pressure = pressure;
    ev.poly_pressure.note_id = note_id;
    return ev_add_event(&p->in_events, &ev) == VST3_K_RESULT_OK ? 0 : -2;
}

/* --- Zero-allocation block processing (f64 and f32 stereo interleaved) --- */

static void slice_queues_for_chunk(HostedPlugin *p, uint32_t take) {
    int32_t cut = (int32_t)take;
    p->chunk_params.count = 0;
    int32_t write_q = 0;
    for (int32_t qi = 0; qi < p->in_params.count; ++qi) {
        ParamQueue *src = &p->in_params.queues[qi];
        int32_t rem_pts = 0;
        ParamQueue *dst = NULL;
        for (int32_t pi = 0; pi < src->count; ++pi) {
            if (src->offsets[pi] < cut) {
                if (!dst) {
                    int32_t slot = p->chunk_params.count++;
                    dst = &p->chunk_params.queues[slot];
                    dst->vtbl = &g_pq_vtbl;
                    dst->param_id = src->param_id;
                    dst->count = 0;
                }
                dst->offsets[dst->count] = src->offsets[pi];
                dst->values[dst->count] = src->values[pi];
                dst->count++;
            } else {
                src->offsets[rem_pts] = src->offsets[pi] - cut;
                src->values[rem_pts] = src->values[pi];
                rem_pts++;
            }
        }
        src->count = rem_pts;
        if (rem_pts > 0) {
            if (write_q != qi) p->in_params.queues[write_q] = *src;
            write_q++;
        }
    }
    p->in_params.count = write_q;

    p->chunk_events.count = 0;
    int32_t write_e = 0;
    for (int32_t ei = 0; ei < p->in_events.count; ++ei) {
        vst3_event ev = p->in_events.events[ei];
        if (ev.sample_offset < cut) {
            p->chunk_events.events[p->chunk_events.count++] = ev;
        } else {
            ev.sample_offset -= cut;
            p->in_events.events[write_e++] = ev;
        }
    }
    p->in_events.count = write_e;
}

static void run_chunk(HostedPlugin *p, uint32_t count) {
    float *in_ptrs32[2]  = { p->in_l32, p->in_r32 };
    float *out_ptrs32[2] = { p->out_l32, p->out_r32 };
    double *in_ptrs64[2]  = { p->in_l64, p->in_r64 };
    double *out_ptrs64[2] = { p->out_l64, p->out_r64 };

    if (p->in_buses_buf) {
        memset(p->in_buses_buf, 0, (size_t)p->in_audio_buses * sizeof(vst3_audio_bus_buffers));
        if (p->input_channels > 0) {
            p->in_buses_buf[0].num_channels = (vst3_int32)p->input_channels;
            if (p->use_f64) p->in_buses_buf[0].channel_buffers64 = in_ptrs64;
            else            p->in_buses_buf[0].channel_buffers32 = in_ptrs32;
        }
    }
    memset(p->out_buses_buf, 0, (size_t)p->out_audio_buses * sizeof(vst3_audio_bus_buffers));
    p->out_buses_buf[0].num_channels = (vst3_int32)p->output_channels;
    if (p->use_f64) {
        p->out_buses_buf[0].channel_buffers64 = out_ptrs64;
        memset(p->out_l64, 0, count * sizeof(double));
        memset(p->out_r64, 0, count * sizeof(double));
    } else {
        p->out_buses_buf[0].channel_buffers32 = out_ptrs32;
        memset(p->out_l32, 0, count * sizeof(float));
        memset(p->out_r32, 0, count * sizeof(float));
    }

    slice_queues_for_chunk(p, count);
    p->out_params.count = 0;
    p->out_events.count = 0;

    vst3_process_data data;
    memset(&data, 0, sizeof(data));
    data.process_mode = p->process_mode;
    data.symbolic_sample_size = p->use_f64 ? VST3_SAMPLE64 : VST3_SAMPLE32;
    data.num_samples = (vst3_int32)count;
    data.num_inputs = p->in_audio_buses;
    data.num_outputs = p->out_audio_buses;
    data.inputs = p->in_buses_buf;
    data.outputs = p->out_buses_buf;
    data.input_parameter_changes = (vst3_iparameter_changes *)&p->chunk_params;
    data.output_parameter_changes = (vst3_iparameter_changes *)&p->out_params;
    data.input_events = (vst3_ievent_list *)&p->chunk_events;
    data.output_events = (vst3_ievent_list *)&p->out_events;
    data.process_context = &p->ctx;

    p->processor->vtbl->process(p->processor, &data);

    p->ctx.project_time_samples += (vst3_tsamples)count;
    p->ctx.continuous_time_samples += (vst3_tsamples)count;
    if (p->ctx.state & VST3_CTX_PLAYING) {
        p->ctx.project_time_music += ((double)count / p->ctx.sample_rate) * (p->ctx.tempo / 60.0);
    }
}

uint64_t bruit_vst3_process_f64(
    uint64_t handle,
    const double *input, size_t in_len,
    double *output, size_t out_len
) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !output) return 0;
    size_t out_frames = out_len / 2;
    size_t in_frames = input ? (in_len / 2) : 0;
    size_t frames = (p->input_channels > 0 && in_frames < out_frames) ? in_frames : out_frames;
    size_t done = 0;
    while (done < frames) {
        uint32_t take = (uint32_t)((frames - done) < p->max_block ? (frames - done) : p->max_block);
        if (p->use_f64) {
            if (p->input_channels == 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l64[i] = 0.5 * (input[2 * (done + i)] + input[2 * (done + i) + 1]);
                }
            } else if (p->input_channels > 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l64[i] = input[2 * (done + i)];
                    p->in_r64[i] = input[2 * (done + i) + 1];
                }
            }
            run_chunk(p, take);
            for (uint32_t i = 0; i < take; ++i) {
                output[2 * (done + i)] = p->out_l64[i];
                output[2 * (done + i) + 1] = p->output_channels > 1 ? p->out_r64[i] : p->out_l64[i];
            }
        } else {
            if (p->input_channels == 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l32[i] = (float)(0.5 * (input[2 * (done + i)] + input[2 * (done + i) + 1]));
                }
            } else if (p->input_channels > 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l32[i] = (float)input[2 * (done + i)];
                    p->in_r32[i] = (float)input[2 * (done + i) + 1];
                }
            }
            run_chunk(p, take);
            for (uint32_t i = 0; i < take; ++i) {
                output[2 * (done + i)] = (double)p->out_l32[i];
                output[2 * (done + i) + 1] = (double)(p->output_channels > 1 ? p->out_r32[i] : p->out_l32[i]);
            }
        }
        done += take;
    }
    return (uint64_t)done;
}

uint64_t bruit_vst3_process_f32(
    uint64_t handle,
    const float *input, size_t in_len,
    float *output, size_t out_len
) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !output) return 0;
    size_t out_frames = out_len / 2;
    size_t in_frames = input ? (in_len / 2) : 0;
    size_t frames = (p->input_channels > 0 && in_frames < out_frames) ? in_frames : out_frames;
    size_t done = 0;
    while (done < frames) {
        uint32_t take = (uint32_t)((frames - done) < p->max_block ? (frames - done) : p->max_block);
        if (p->use_f64) {
            if (p->input_channels == 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l64[i] = 0.5 * ((double)input[2 * (done + i)] + (double)input[2 * (done + i) + 1]);
                }
            } else if (p->input_channels > 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l64[i] = (double)input[2 * (done + i)];
                    p->in_r64[i] = (double)input[2 * (done + i) + 1];
                }
            }
            run_chunk(p, take);
            for (uint32_t i = 0; i < take; ++i) {
                output[2 * (done + i)] = (float)p->out_l64[i];
                output[2 * (done + i) + 1] = (float)(p->output_channels > 1 ? p->out_r64[i] : p->out_l64[i]);
            }
        } else {
            if (p->input_channels == 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l32[i] = 0.5f * (input[2 * (done + i)] + input[2 * (done + i) + 1]);
                }
            } else if (p->input_channels > 1) {
                for (uint32_t i = 0; i < take; ++i) {
                    p->in_l32[i] = input[2 * (done + i)];
                    p->in_r32[i] = input[2 * (done + i) + 1];
                }
            }
            run_chunk(p, take);
            for (uint32_t i = 0; i < take; ++i) {
                output[2 * (done + i)] = p->out_l32[i];
                output[2 * (done + i) + 1] = p->output_channels > 1 ? p->out_r32[i] : p->out_l32[i];
            }
        }
        done += take;
    }
    return (uint64_t)done;
}

/* --- Introspection, Parameters, Reset, State --- */

int32_t bruit_vst3_param_count(uint64_t handle) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->controller) return 0;
    return p->controller->vtbl->get_parameter_count(p->controller);
}

int32_t bruit_vst3_param_info(
    uint64_t handle, int32_t index,
    uint32_t *id_out,
    uint8_t *title_out, size_t title_cap,
    uint8_t *units_out, size_t units_cap,
    int32_t *step_count_out,
    double *default_out,
    uint32_t *flags_out,
    uint32_t *lens_out, size_t lens_len
) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->controller || !lens_out || lens_len < 2) return -1;
    vst3_parameter_info info;
    memset(&info, 0, sizeof(info));
    if (p->controller->vtbl->get_parameter_info(p->controller, index, &info) != VST3_K_RESULT_OK) return -2;
    if (id_out) *id_out = info.id;
    if (step_count_out) *step_count_out = info.step_count;
    if (default_out) *default_out = info.default_normalized_value;
    if (flags_out) *flags_out = (uint32_t)info.flags;
    lens_out[0] = (uint32_t)utf16_to_utf8(info.title, 128, title_out, title_cap);
    lens_out[1] = (uint32_t)utf16_to_utf8(info.units, 128, units_out, units_cap);
    return 0;
}

double bruit_vst3_get_param(uint64_t handle, uint32_t param_id) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->controller) return 0.0;
    return p->controller->vtbl->get_param_normalized(p->controller, param_id);
}

int32_t bruit_vst3_set_param(uint64_t handle, uint32_t param_id, double value) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !isfinite(value)) return -1;
    if (value < 0.0) value = 0.0;
    if (value > 1.0) value = 1.0;
    int32_t rc = bruit_vst3_queue_param(handle, param_id, 0, value);
    if (rc != 0) return rc;
    if (p->controller) p->controller->vtbl->set_param_normalized(p->controller, param_id, value);
    return 0;
}

uint32_t bruit_vst3_latency(uint64_t handle) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->processor) return 0;
    return p->processor->vtbl->get_latency_samples(p->processor);
}

uint32_t bruit_vst3_tail(uint64_t handle) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->processor) return 0;
    return p->processor->vtbl->get_tail_samples(p->processor);
}

void bruit_vst3_info(uint64_t handle, uint32_t *in_ch, uint32_t *out_ch, uint32_t *has_events, uint32_t *uses_f64) {
    HostedPlugin *p = from_handle(handle);
    if (!p) return;
    if (in_ch) *in_ch = p->input_channels;
    if (out_ch) *out_ch = p->output_channels;
    if (has_events) *has_events = p->has_event_input ? 1u : 0u;
    if (uses_f64) *uses_f64 = p->use_f64 ? 1u : 0u;
}

int32_t bruit_vst3_reset(uint64_t handle) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->component || !p->processor) return -1;
    if (p->processing) {
        p->processor->vtbl->set_processing(p->processor, 0);
        p->processing = false;
    }
    if (p->active) {
        p->component->vtbl->set_active(p->component, 0);
        p->active = false;
    }
    p->in_params.count = 0;
    p->in_events.count = 0;
    p->ctx.project_time_samples = 0;
    p->ctx.continuous_time_samples = 0;
    p->ctx.project_time_music = 0.0;
    if (p->component->vtbl->set_active(p->component, 1) != VST3_K_RESULT_OK) return -2;
    p->active = true;
    if (p->processor->vtbl->set_processing(p->processor, 1) == VST3_K_RESULT_OK) {
        p->processing = true;
    }
    return 0;
}

static void put_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32_le(const uint8_t *src) {
    return (uint32_t)src[0] | ((uint32_t)src[1] << 8) | ((uint32_t)src[2] << 16) | ((uint32_t)src[3] << 24);
}

int32_t bruit_vst3_get_state(uint64_t handle, uint8_t *out, size_t cap) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->component) return -1;
    MemStream comp_ms = { &g_memstream_vtbl, NULL, 0, 0, 0, true };
    MemStream ctrl_ms = { &g_memstream_vtbl, NULL, 0, 0, 0, true };

    vst3_tresult cr = p->component->vtbl->get_state(p->component, (vst3_ibstream *)&comp_ms);
    if (cr == VST3_K_NOT_IMPLEMENTED) {
        comp_ms.len = 0;
    } else if (cr != VST3_K_RESULT_OK) {
        free(comp_ms.data);
        return -3;
    }
    if (p->controller && p->controller_separate) {
        vst3_tresult er = p->controller->vtbl->get_state(p->controller, (vst3_ibstream *)&ctrl_ms);
        if (er == VST3_K_NOT_IMPLEMENTED) {
            ctrl_ms.len = 0;
        } else if (er != VST3_K_RESULT_OK) {
            free(comp_ms.data);
            free(ctrl_ms.data);
            return -4;
        }
    }
    if (comp_ms.len > UINT32_MAX || ctrl_ms.len > UINT32_MAX ||
        comp_ms.len > (size_t)INT32_MAX - 8 || ctrl_ms.len > (size_t)INT32_MAX - 8 - comp_ms.len) {
        free(comp_ms.data);
        free(ctrl_ms.data);
        return -5;
    }
    size_t total = 8 + comp_ms.len + ctrl_ms.len;
    if (out && cap >= total) {
        put_u32_le(out, (uint32_t)comp_ms.len);
        put_u32_le(out + 4, (uint32_t)ctrl_ms.len);
        if (comp_ms.len > 0) memcpy(out + 8, comp_ms.data, comp_ms.len);
        if (ctrl_ms.len > 0) memcpy(out + 8 + comp_ms.len, ctrl_ms.data, ctrl_ms.len);
    }
    free(comp_ms.data);
    free(ctrl_ms.data);
    return (int32_t)total;
}

int32_t bruit_vst3_set_state(uint64_t handle, const uint8_t *data, size_t len) {
    HostedPlugin *p = from_handle(handle);
    if (!p || !p->component || !data || len < 8) return -1;
    uint32_t comp_len = get_u32_le(data);
    uint32_t ctrl_len = get_u32_le(data + 4);
    if (8 + (size_t)comp_len + (size_t)ctrl_len > len) return -2;

    if (comp_len > 0) {
        MemStream comp_ms = { &g_memstream_vtbl, (uint8_t *)(data + 8), comp_len, comp_len, 0, false };
        vst3_tresult cr = p->component->vtbl->set_state(p->component, (vst3_ibstream *)&comp_ms);
        if (cr != VST3_K_RESULT_OK && cr != VST3_K_NOT_IMPLEMENTED) {
            return -3;
        }
        if (p->controller && p->controller_separate) {
            comp_ms.pos = 0;
            vst3_tresult scr = p->controller->vtbl->set_component_state(p->controller, (vst3_ibstream *)&comp_ms);
            if (scr != VST3_K_RESULT_OK && scr != VST3_K_NOT_IMPLEMENTED) {
                return -4;
            }
        }
    }
    if (ctrl_len > 0 && p->controller && p->controller_separate) {
        MemStream ctrl_ms = { &g_memstream_vtbl, (uint8_t *)(data + 8 + comp_len), ctrl_len, ctrl_len, 0, false };
        vst3_tresult er = p->controller->vtbl->set_state(p->controller, (vst3_ibstream *)&ctrl_ms);
        if (er != VST3_K_RESULT_OK && er != VST3_K_NOT_IMPLEMENTED) {
            return -5;
        }
    }
    return 0;
}
