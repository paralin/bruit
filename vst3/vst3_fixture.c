/*
 * Spec-compliant VST3 fixture plugins implementing the exact binary COM ABI:
 *   0. Bruit Fixture Delay  - Single-component 64-bit/32-bit stereo effect
 *                             (Gain + Wet params, 32-sample look-ahead delay,
 *                             finite tail, sample-accurate automation, state).
 *   1. Bruit Fixture Synth  - 32-bit-only MIDI instrument (0 audio in, 2 out,
 *                             1 event in; NoteOn/NoteOff/PolyPressure + tempo).
 *   2. Bruit Fixture Split  - Split-component stereo effect (separate IComponent
 *                             and IEditController connected via IConnectionPoint
 *                             and getControllerClassId + setComponentState).
 *
 * Compiled both into bruit.vst3 for zero-dependency unit tests ("@fixture")
 * and optionally as a standalone .vst3 dynamic bundle (-DBRUIT_VST3_BUNDLE=1)
 * exporting bundleEntry / bundleExit / ModuleEntry / ModuleExit / GetPluginFactory.
 */
#include "vst3_abi.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const vst3_tuid CID_DELAY      = VST3_UID(0xB4017001, 0x11112222, 0x33334444, 0x55550001);
static const vst3_tuid CID_SYNTH      = VST3_UID(0xB4017002, 0x11112222, 0x33334444, 0x55550002);
static const vst3_tuid CID_SPLIT_COMP = VST3_UID(0xB4017003, 0x11112222, 0x33334444, 0x55550003);
static const vst3_tuid CID_SPLIT_CTRL = VST3_UID(0xB4017004, 0x11112222, 0x33334444, 0x55550004);

static int f_uid_eq(const vst3_tuid a, const vst3_tuid b) { return memcmp(a, b, 16) == 0; }

static void ascii_to_u16(const char *s, vst3_string128 dst) {
    memset(dst, 0, sizeof(vst3_string128));
    for (size_t i = 0; i < 127 && s[i]; ++i) dst[i] = (vst3_tchar)(uint8_t)s[i];
}

/* ============================================================================
 * Plugin 0: Bruit Fixture Delay (Single-Component, f64 + f32, 32-frame latency)
 * ============================================================================ */

#define FIX_DELAY_FRAMES 32

typedef struct {
    const vst3_icomponent_vtbl *comp_vtbl;
    const vst3_iaudio_processor_vtbl *proc_vtbl;
    const vst3_iedit_controller_vtbl *ctrl_vtbl;
    uint32_t refs;
    double sample_rate;
    double gain_norm;   /* param 0: 0..1 -> linear gain 0..2 (default 0.5 -> 1.0) */
    double invert_norm; /* param 1: >= 0.5 inverts right channel */
    double ring_l[FIX_DELAY_FRAMES];
    double ring_r[FIX_DELAY_FRAMES];
    uint32_t cursor;
} DelayPlugin;

static DelayPlugin *delay_from_proc(void *p) { return (DelayPlugin *)((char *)p - offsetof(DelayPlugin, proc_vtbl)); }
static DelayPlugin *delay_from_ctrl(void *p) { return (DelayPlugin *)((char *)p - offsetof(DelayPlugin, ctrl_vtbl)); }

static vst3_uint32 VST3_CALL delay_addref(DelayPlugin *d) { return ++d->refs; }
static vst3_uint32 VST3_CALL delay_release(DelayPlugin *d) {
    if (--d->refs == 0) { free(d); return 0; }
    return d->refs;
}
static vst3_tresult VST3_CALL delay_qi(DelayPlugin *d, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (f_uid_eq(iid, VST3_IID_FUNKNOWN) || f_uid_eq(iid, VST3_IID_IPLUGIN_BASE) || f_uid_eq(iid, VST3_IID_ICOMPONENT)) {
        delay_addref(d); *obj = &d->comp_vtbl; return VST3_K_RESULT_OK;
    }
    if (f_uid_eq(iid, VST3_IID_IAUDIO_PROCESSOR)) {
        delay_addref(d); *obj = &d->proc_vtbl; return VST3_K_RESULT_OK;
    }
    if (f_uid_eq(iid, VST3_IID_IEDIT_CONTROLLER)) {
        delay_addref(d); *obj = &d->ctrl_vtbl; return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}

static vst3_tresult VST3_CALL delay_c_qi(void *s, const vst3_tuid iid, void **o) { return delay_qi((DelayPlugin *)s, iid, o); }
static vst3_uint32  VST3_CALL delay_c_ar(void *s) { return delay_addref((DelayPlugin *)s); }
static vst3_uint32  VST3_CALL delay_c_rl(void *s) { return delay_release((DelayPlugin *)s); }
static vst3_tresult VST3_CALL delay_c_init(void *s, vst3_funknown *ctx) { (void)s; (void)ctx; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_c_term(void *s) { (void)s; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_c_ctrl_cid(void *s, vst3_tuid cid) { (void)s; (void)cid; return VST3_K_NOT_IMPLEMENTED; }
static vst3_tresult VST3_CALL delay_c_iomode(void *s, vst3_int32 m) { (void)s; (void)m; return VST3_K_RESULT_OK; }
static vst3_int32   VST3_CALL delay_c_bus_cnt(void *s, vst3_int32 mt, vst3_int32 dir) {
    (void)s; (void)dir;
    return mt == VST3_MEDIA_AUDIO ? 1 : 0;
}
static vst3_tresult VST3_CALL delay_c_bus_info(void *s, vst3_int32 mt, vst3_int32 dir, vst3_int32 idx, vst3_bus_info *b) {
    (void)s;
    if (mt != VST3_MEDIA_AUDIO || idx != 0 || !b) return VST3_K_INVALID_ARG;
    b->media_type = mt; b->direction = dir; b->channel_count = 2; b->bus_type = 0; b->flags = 1;
    ascii_to_u16(dir == VST3_DIR_INPUT ? "Audio In" : "Audio Out", b->name);
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_c_routing(void *s, vst3_routing_info *a, vst3_routing_info *b) { (void)s; (void)a; (void)b; return VST3_K_NOT_IMPLEMENTED; }
static vst3_tresult VST3_CALL delay_c_act_bus(void *s, vst3_int32 mt, vst3_int32 d, vst3_int32 i, vst3_tbool st) { (void)s; (void)mt; (void)d; (void)i; (void)st; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_c_set_act(void *s, vst3_tbool st) {
    DelayPlugin *d = (DelayPlugin *)s;
    if (!st) {
        memset(d->ring_l, 0, sizeof(d->ring_l));
        memset(d->ring_r, 0, sizeof(d->ring_r));
        d->cursor = 0;
    }
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_c_set_state(void *s, vst3_ibstream *st) {
    DelayPlugin *d = (DelayPlugin *)s;
    double vals[2] = {0.5, 0.0};
    vst3_int32 n = 0;
    if (st->vtbl->read(st, vals, (vst3_int32)sizeof(vals), &n) != VST3_K_RESULT_OK || n != (vst3_int32)sizeof(vals))
        return VST3_K_RESULT_FALSE;
    d->gain_norm = vals[0];
    d->invert_norm = vals[1];
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_c_get_state(void *s, vst3_ibstream *st) {
    DelayPlugin *d = (DelayPlugin *)s;
    double vals[2] = { d->gain_norm, d->invert_norm };
    vst3_int32 n = 0;
    return st->vtbl->write(st, vals, (vst3_int32)sizeof(vals), &n);
}

static vst3_tresult VST3_CALL delay_p_qi(void *s, const vst3_tuid iid, void **o) { return delay_qi(delay_from_proc(s), iid, o); }
static vst3_uint32  VST3_CALL delay_p_ar(void *s) { return delay_addref(delay_from_proc(s)); }
static vst3_uint32  VST3_CALL delay_p_rl(void *s) { return delay_release(delay_from_proc(s)); }
static vst3_tresult VST3_CALL delay_p_set_arr(void *s, vst3_speaker_arrangement *i, vst3_int32 ni, vst3_speaker_arrangement *o, vst3_int32 no) {
    (void)s; (void)i; (void)o;
    return (ni == 1 && no == 1) ? VST3_K_RESULT_OK : VST3_K_RESULT_FALSE;
}
static vst3_tresult VST3_CALL delay_p_get_arr(void *s, vst3_int32 dir, vst3_int32 idx, vst3_speaker_arrangement *arr) {
    (void)s; (void)dir; (void)idx;
    if (arr) *arr = VST3_SPEAKER_STEREO;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_p_can_size(void *s, vst3_int32 sz) {
    (void)s;
    return (sz == VST3_SAMPLE64 || sz == VST3_SAMPLE32) ? VST3_K_RESULT_OK : VST3_K_RESULT_FALSE;
}
static vst3_uint32  VST3_CALL delay_p_latency(void *s) { (void)s; return FIX_DELAY_FRAMES; }
static vst3_uint32  VST3_CALL delay_p_tail(void *s) { (void)s; return FIX_DELAY_FRAMES; }
static vst3_tresult VST3_CALL delay_p_setup(void *s, vst3_process_setup *setup) {
    delay_from_proc(s)->sample_rate = setup->sample_rate;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_p_set_proc(void *s, vst3_tbool st) { (void)s; (void)st; return VST3_K_RESULT_OK; }

static vst3_tresult VST3_CALL delay_p_process(void *s, vst3_process_data *data) {
    DelayPlugin *d = delay_from_proc(s);
    int32_t n = data->num_samples;
    if (n <= 0 || data->num_inputs < 1 || data->num_outputs < 1) return VST3_K_RESULT_OK;

    /* Find parameter automation queues if present. */
    vst3_iparam_value_queue *q_gain = NULL, *q_inv = NULL;
    if (data->input_parameter_changes) {
        int32_t qc = data->input_parameter_changes->vtbl->get_parameter_count(data->input_parameter_changes);
        for (int32_t i = 0; i < qc; ++i) {
            vst3_iparam_value_queue *q = data->input_parameter_changes->vtbl->get_parameter_data(data->input_parameter_changes, i);
            if (!q) continue;
            vst3_param_id pid = q->vtbl->get_parameter_id(q);
            if (pid == 0) q_gain = q;
            else if (pid == 1) q_inv = q;
        }
    }
    int32_t g_idx = 0, g_cnt = q_gain ? q_gain->vtbl->get_point_count(q_gain) : 0;
    int32_t i_idx = 0, i_cnt = q_inv  ? q_inv->vtbl->get_point_count(q_inv)   : 0;

    bool is64 = (data->symbolic_sample_size == VST3_SAMPLE64);
    for (int32_t t = 0; t < n; ++t) {
        while (g_idx < g_cnt) {
            int32_t off = 0; double val = 0.0;
            if (q_gain->vtbl->get_point(q_gain, g_idx, &off, &val) == VST3_K_RESULT_OK && off <= t) {
                d->gain_norm = val;
                g_idx++;
            } else break;
        }
        while (i_idx < i_cnt) {
            int32_t off = 0; double val = 0.0;
            if (q_inv->vtbl->get_point(q_inv, i_idx, &off, &val) == VST3_K_RESULT_OK && off <= t) {
                d->invert_norm = val;
                i_idx++;
            } else break;
        }
        double in_l = is64 ? data->inputs[0].channel_buffers64[0][t] : (double)data->inputs[0].channel_buffers32[0][t];
        double in_r = is64 ? data->inputs[0].channel_buffers64[1][t] : (double)data->inputs[0].channel_buffers32[1][t];
        double out_l = d->ring_l[d->cursor];
        double out_r = d->ring_r[d->cursor];
        double g = d->gain_norm * 2.0;
        double r_sign = d->invert_norm >= 0.5 ? -1.0 : 1.0;
        d->ring_l[d->cursor] = in_l * g;
        d->ring_r[d->cursor] = in_r * g * r_sign;
        d->cursor = (d->cursor + 1u) % FIX_DELAY_FRAMES;
        if (is64) {
            data->outputs[0].channel_buffers64[0][t] = out_l;
            data->outputs[0].channel_buffers64[1][t] = out_r;
        } else {
            data->outputs[0].channel_buffers32[0][t] = (float)out_l;
            data->outputs[0].channel_buffers32[1][t] = (float)out_r;
        }
    }
    return VST3_K_RESULT_OK;
}

static vst3_tresult VST3_CALL delay_e_qi(void *s, const vst3_tuid iid, void **o) { return delay_qi(delay_from_ctrl(s), iid, o); }
static vst3_uint32  VST3_CALL delay_e_ar(void *s) { return delay_addref(delay_from_ctrl(s)); }
static vst3_uint32  VST3_CALL delay_e_rl(void *s) { return delay_release(delay_from_ctrl(s)); }
static vst3_tresult VST3_CALL delay_e_init(void *s, vst3_funknown *ctx) { (void)s; (void)ctx; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_e_term(void *s) { (void)s; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_e_set_cs(void *s, vst3_ibstream *st) { (void)s; (void)st; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_e_set_st(void *s, vst3_ibstream *st) { (void)s; (void)st; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_e_get_st(void *s, vst3_ibstream *st) { (void)s; (void)st; return VST3_K_RESULT_OK; }
static vst3_int32   VST3_CALL delay_e_pcnt(void *s) { (void)s; return 2; }
static vst3_tresult VST3_CALL delay_e_pinfo(void *s, vst3_int32 idx, vst3_parameter_info *info) {
    (void)s;
    if (!info || idx < 0 || idx > 1) return VST3_K_INVALID_ARG;
    memset(info, 0, sizeof(*info));
    if (idx == 0) {
        info->id = 0; ascii_to_u16("Gain", info->title); ascii_to_u16("x", info->units);
        info->step_count = 0; info->default_normalized_value = 0.5; info->flags = VST3_PARAM_CAN_AUTOMATE;
    } else {
        info->id = 1; ascii_to_u16("Invert R", info->title); ascii_to_u16("", info->units);
        info->step_count = 1; info->default_normalized_value = 0.0; info->flags = VST3_PARAM_CAN_AUTOMATE;
    }
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_e_s_by_v(void *s, vst3_param_id id, vst3_param_value v, vst3_string128 out) { (void)s; (void)id; (void)v; ascii_to_u16("", out); return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL delay_e_v_by_s(void *s, vst3_param_id id, vst3_tchar *str, vst3_param_value *v) { (void)s; (void)id; (void)str; (void)v; return VST3_K_NOT_IMPLEMENTED; }
static vst3_param_value VST3_CALL delay_e_n2p(void *s, vst3_param_id id, vst3_param_value v) { (void)s; return id == 0 ? v * 2.0 : v; }
static vst3_param_value VST3_CALL delay_e_p2n(void *s, vst3_param_id id, vst3_param_value v) { (void)s; return id == 0 ? v * 0.5 : v; }
static vst3_param_value VST3_CALL delay_e_get(void *s, vst3_param_id id) {
    DelayPlugin *d = delay_from_ctrl(s);
    return id == 0 ? d->gain_norm : (id == 1 ? d->invert_norm : 0.0);
}
static vst3_tresult VST3_CALL delay_e_set(void *s, vst3_param_id id, vst3_param_value v) {
    DelayPlugin *d = delay_from_ctrl(s);
    if (id == 0) d->gain_norm = v;
    else if (id == 1) d->invert_norm = v;
    else return VST3_K_INVALID_ARG;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL delay_e_handler(void *s, vst3_icomponent_handler *h) { (void)s; (void)h; return VST3_K_RESULT_OK; }
static void *VST3_CALL delay_e_view(void *s, vst3_fidstring name) { (void)s; (void)name; return NULL; }

static const vst3_icomponent_vtbl g_delay_comp_vtbl = {
    delay_c_qi, delay_c_ar, delay_c_rl, delay_c_init, delay_c_term,
    delay_c_ctrl_cid, delay_c_iomode, delay_c_bus_cnt, delay_c_bus_info,
    delay_c_routing, delay_c_act_bus, delay_c_set_act, delay_c_set_state, delay_c_get_state
};
static const vst3_iaudio_processor_vtbl g_delay_proc_vtbl = {
    delay_p_qi, delay_p_ar, delay_p_rl, delay_p_set_arr, delay_p_get_arr,
    delay_p_can_size, delay_p_latency, delay_p_setup, delay_p_set_proc, delay_p_process, delay_p_tail
};
static const vst3_iedit_controller_vtbl g_delay_ctrl_vtbl = {
    delay_e_qi, delay_e_ar, delay_e_rl, delay_e_init, delay_e_term,
    delay_e_set_cs, delay_e_set_st, delay_e_get_st, delay_e_pcnt, delay_e_pinfo,
    delay_e_s_by_v, delay_e_v_by_s, delay_e_n2p, delay_e_p2n, delay_e_get, delay_e_set,
    delay_e_handler, delay_e_view
};

/* ============================================================================
 * Plugin 1: Bruit Fixture Synth (32-bit-only MIDI Instrument, 0 in / 2 out)
 * ============================================================================ */

typedef struct {
    const vst3_icomponent_vtbl *comp_vtbl;
    const vst3_iaudio_processor_vtbl *proc_vtbl;
    const vst3_iedit_controller_vtbl *ctrl_vtbl;
    uint32_t refs;
    double sample_rate;
    bool active_note;
    int16_t pitch;
    double amp;
    double phase;
    double last_tempo;
} SynthPlugin;

static SynthPlugin *synth_from_proc(void *p) { return (SynthPlugin *)((char *)p - offsetof(SynthPlugin, proc_vtbl)); }
static SynthPlugin *synth_from_ctrl(void *p) { return (SynthPlugin *)((char *)p - offsetof(SynthPlugin, ctrl_vtbl)); }

static vst3_uint32 VST3_CALL synth_addref(SynthPlugin *x) { return ++x->refs; }
static vst3_uint32 VST3_CALL synth_release(SynthPlugin *x) {
    if (--x->refs == 0) { free(x); return 0; }
    return x->refs;
}
static vst3_tresult VST3_CALL synth_qi(SynthPlugin *x, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (f_uid_eq(iid, VST3_IID_FUNKNOWN) || f_uid_eq(iid, VST3_IID_IPLUGIN_BASE) || f_uid_eq(iid, VST3_IID_ICOMPONENT)) {
        synth_addref(x); *obj = &x->comp_vtbl; return VST3_K_RESULT_OK;
    }
    if (f_uid_eq(iid, VST3_IID_IAUDIO_PROCESSOR)) {
        synth_addref(x); *obj = &x->proc_vtbl; return VST3_K_RESULT_OK;
    }
    if (f_uid_eq(iid, VST3_IID_IEDIT_CONTROLLER)) {
        synth_addref(x); *obj = &x->ctrl_vtbl; return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}

static vst3_tresult VST3_CALL synth_c_qi(void *s, const vst3_tuid iid, void **o) { return synth_qi((SynthPlugin *)s, iid, o); }
static vst3_uint32  VST3_CALL synth_c_ar(void *s) { return synth_addref((SynthPlugin *)s); }
static vst3_uint32  VST3_CALL synth_c_rl(void *s) { return synth_release((SynthPlugin *)s); }
static vst3_int32   VST3_CALL synth_c_bus_cnt(void *s, vst3_int32 mt, vst3_int32 dir) {
    (void)s;
    if (mt == VST3_MEDIA_AUDIO && dir == VST3_DIR_OUTPUT) return 1;
    if (mt == VST3_MEDIA_EVENT && dir == VST3_DIR_INPUT) return 1;
    return 0;
}
static vst3_tresult VST3_CALL synth_c_bus_info(void *s, vst3_int32 mt, vst3_int32 dir, vst3_int32 idx, vst3_bus_info *b) {
    (void)s;
    if (idx != 0 || !b) return VST3_K_INVALID_ARG;
    b->media_type = mt; b->direction = dir; b->bus_type = 0; b->flags = 1;
    if (mt == VST3_MEDIA_AUDIO && dir == VST3_DIR_OUTPUT) {
        b->channel_count = 2; ascii_to_u16("Synth Out", b->name); return VST3_K_RESULT_OK;
    }
    if (mt == VST3_MEDIA_EVENT && dir == VST3_DIR_INPUT) {
        b->channel_count = 16; ascii_to_u16("MIDI In", b->name); return VST3_K_RESULT_OK;
    }
    return VST3_K_INVALID_ARG;
}
static vst3_tresult VST3_CALL synth_c_set_act(void *s, vst3_tbool st) {
    SynthPlugin *x = (SynthPlugin *)s;
    if (!st) { x->active_note = false; x->amp = 0.0; x->phase = 0.0; }
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL synth_c_set_state(void *s, vst3_ibstream *st) { (void)s; (void)st; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL synth_c_get_state(void *s, vst3_ibstream *st) { (void)s; (void)st; return VST3_K_RESULT_OK; }

static vst3_tresult VST3_CALL synth_p_qi(void *s, const vst3_tuid iid, void **o) { return synth_qi(synth_from_proc(s), iid, o); }
static vst3_uint32  VST3_CALL synth_p_ar(void *s) { return synth_addref(synth_from_proc(s)); }
static vst3_uint32  VST3_CALL synth_p_rl(void *s) { return synth_release(synth_from_proc(s)); }
static vst3_tresult VST3_CALL synth_p_set_arr(void *s, vst3_speaker_arrangement *i, vst3_int32 ni, vst3_speaker_arrangement *o, vst3_int32 no) {
    (void)s; (void)i; (void)o;
    return (ni == 0 && no == 1) ? VST3_K_RESULT_OK : VST3_K_RESULT_FALSE;
}
static vst3_tresult VST3_CALL synth_p_can_size(void *s, vst3_int32 sz) {
    (void)s;
    /* Deliberately 32-bit only to exercise the host's kSample32 conversion path. */
    return sz == VST3_SAMPLE32 ? VST3_K_RESULT_OK : VST3_K_RESULT_FALSE;
}
static vst3_uint32  VST3_CALL synth_p_latency(void *s) { (void)s; return 0; }
static vst3_uint32  VST3_CALL synth_p_tail(void *s) { (void)s; return VST3_INFINITE_TAIL; }
static vst3_tresult VST3_CALL synth_p_setup(void *s, vst3_process_setup *setup) {
    synth_from_proc(s)->sample_rate = setup->sample_rate;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL synth_p_process(void *s, vst3_process_data *data) {
    SynthPlugin *x = synth_from_proc(s);
    int32_t n = data->num_samples;
    if (n <= 0 || data->num_outputs < 1) return VST3_K_RESULT_OK;
    if (data->process_context && (data->process_context->state & VST3_CTX_TEMPO_VALID)) {
        x->last_tempo = data->process_context->tempo;
    }
    int32_t ev_count = data->input_events ? data->input_events->vtbl->get_event_count(data->input_events) : 0;
    int32_t ev_idx = 0;
    for (int32_t t = 0; t < n; ++t) {
        while (ev_idx < ev_count) {
            vst3_event ev;
            if (data->input_events->vtbl->get_event(data->input_events, ev_idx, &ev) == VST3_K_RESULT_OK && ev.sample_offset <= t) {
                if (ev.type == VST3_EVENT_NOTE_ON && ev.note_on.velocity > 0.0f) {
                    x->active_note = true;
                    x->pitch = ev.note_on.pitch;
                    x->amp = (double)ev.note_on.velocity;
                    x->phase = 0.0;
                } else if (ev.type == VST3_EVENT_NOTE_OFF || (ev.type == VST3_EVENT_NOTE_ON && ev.note_on.velocity <= 0.0f)) {
                    if (ev.type == VST3_EVENT_NOTE_OFF ? (ev.note_off.pitch == x->pitch) : (ev.note_on.pitch == x->pitch)) {
                        x->active_note = false;
                        x->amp = 0.0;
                    }
                } else if (ev.type == VST3_EVENT_POLY_PRESSURE && x->active_note && ev.poly_pressure.pitch == x->pitch) {
                    x->amp = (double)ev.poly_pressure.pressure;
                }
                ev_idx++;
            } else break;
        }
        float v = 0.0f;
        if (x->active_note) {
            double hz = 440.0 * pow(2.0, ((double)x->pitch - 69.0) / 12.0);
            v = (float)(x->amp * sin(2.0 * M_PI * x->phase));
            x->phase += hz / x->sample_rate;
            if (x->phase >= 1.0) x->phase -= floor(x->phase);
        }
        data->outputs[0].channel_buffers32[0][t] = v;
        data->outputs[0].channel_buffers32[1][t] = v;
    }
    return VST3_K_RESULT_OK;
}

static vst3_tresult VST3_CALL synth_e_qi(void *s, const vst3_tuid iid, void **o) { return synth_qi(synth_from_ctrl(s), iid, o); }
static vst3_uint32  VST3_CALL synth_e_ar(void *s) { return synth_addref(synth_from_ctrl(s)); }
static vst3_uint32  VST3_CALL synth_e_rl(void *s) { return synth_release(synth_from_ctrl(s)); }
static vst3_int32   VST3_CALL synth_e_pcnt(void *s) { (void)s; return 1; }
static vst3_tresult VST3_CALL synth_e_pinfo(void *s, vst3_int32 idx, vst3_parameter_info *info) {
    (void)s;
    if (!info || idx != 0) return VST3_K_INVALID_ARG;
    memset(info, 0, sizeof(*info));
    info->id = 100; ascii_to_u16("Tempo Readback", info->title); ascii_to_u16("BPM", info->units);
    info->default_normalized_value = 0.5; info->flags = 0;
    return VST3_K_RESULT_OK;
}
static vst3_param_value VST3_CALL synth_e_get(void *s, vst3_param_id id) {
    SynthPlugin *x = synth_from_ctrl(s);
    if (id == 100) return x->last_tempo / 240.0;
    return 0.0;
}
static vst3_tresult VST3_CALL synth_e_set(void *s, vst3_param_id id, vst3_param_value v) { (void)s; (void)id; (void)v; return VST3_K_RESULT_OK; }

static const vst3_icomponent_vtbl g_synth_comp_vtbl = {
    synth_c_qi, synth_c_ar, synth_c_rl, delay_c_init, delay_c_term,
    delay_c_ctrl_cid, delay_c_iomode, synth_c_bus_cnt, synth_c_bus_info,
    delay_c_routing, delay_c_act_bus, synth_c_set_act, synth_c_set_state, synth_c_get_state
};
static const vst3_iaudio_processor_vtbl g_synth_proc_vtbl = {
    synth_p_qi, synth_p_ar, synth_p_rl, synth_p_set_arr, delay_p_get_arr,
    synth_p_can_size, synth_p_latency, synth_p_setup, delay_p_set_proc, synth_p_process, synth_p_tail
};
static const vst3_iedit_controller_vtbl g_synth_ctrl_vtbl = {
    synth_e_qi, synth_e_ar, synth_e_rl, delay_e_init, delay_e_term,
    delay_e_set_cs, delay_e_set_st, delay_e_get_st, synth_e_pcnt, synth_e_pinfo,
    delay_e_s_by_v, delay_e_v_by_s, delay_e_n2p, delay_e_p2n, synth_e_get, synth_e_set,
    delay_e_handler, delay_e_view
};

/* ============================================================================
 * Plugin 2: Bruit Fixture Split (Separate IComponent + IEditController)
 * ============================================================================ */

typedef struct {
    const vst3_icomponent_vtbl *comp_vtbl;
    const vst3_iaudio_processor_vtbl *proc_vtbl;
    const vst3_iconnection_point_vtbl *cp_vtbl;
    uint32_t refs;
    double scale_norm;
    bool connected;
} SplitComp;

typedef struct {
    const vst3_iedit_controller_vtbl *ctrl_vtbl;
    const vst3_iconnection_point_vtbl *cp_vtbl;
    uint32_t refs;
    double scale_norm;
    bool connected;
} SplitCtrl;

static SplitComp *sc_from_proc(void *p) { return (SplitComp *)((char *)p - offsetof(SplitComp, proc_vtbl)); }
static SplitComp *sc_from_cp(void *p)   { return (SplitComp *)((char *)p - offsetof(SplitComp, cp_vtbl)); }
static SplitCtrl *se_from_cp(void *p)   { return (SplitCtrl *)((char *)p - offsetof(SplitCtrl, cp_vtbl)); }

static vst3_uint32 sc_ar(SplitComp *c) { return ++c->refs; }
static vst3_uint32 sc_rl(SplitComp *c) { if (--c->refs == 0) { free(c); return 0; } return c->refs; }
static vst3_tresult sc_qi(SplitComp *c, const vst3_tuid iid, void **o) {
    if (!o) return VST3_K_INVALID_ARG;
    if (f_uid_eq(iid, VST3_IID_FUNKNOWN) || f_uid_eq(iid, VST3_IID_IPLUGIN_BASE) || f_uid_eq(iid, VST3_IID_ICOMPONENT)) {
        sc_ar(c); *o = &c->comp_vtbl; return VST3_K_RESULT_OK;
    }
    if (f_uid_eq(iid, VST3_IID_IAUDIO_PROCESSOR)) { sc_ar(c); *o = &c->proc_vtbl; return VST3_K_RESULT_OK; }
    if (f_uid_eq(iid, VST3_IID_ICONNECTION_POINT)) { sc_ar(c); *o = &c->cp_vtbl; return VST3_K_RESULT_OK; }
    *o = NULL; return VST3_K_NO_INTERFACE;
}
static vst3_tresult VST3_CALL sc_c_qi(void *s, const vst3_tuid iid, void **o) { return sc_qi((SplitComp *)s, iid, o); }
static vst3_uint32  VST3_CALL sc_c_ar(void *s) { return sc_ar((SplitComp *)s); }
static vst3_uint32  VST3_CALL sc_c_rl(void *s) { return sc_rl((SplitComp *)s); }
static vst3_tresult VST3_CALL sc_c_ctrl_cid(void *s, vst3_tuid cid) { (void)s; memcpy(cid, CID_SPLIT_CTRL, 16); return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL sc_c_set_act(void *s, vst3_tbool st) { (void)s; (void)st; return VST3_K_RESULT_OK; }
static vst3_int32 VST3_CALL sc_c_bus_cnt(void *s, vst3_int32 media, vst3_int32 dir) {
    (void)s;
    if (media != VST3_MEDIA_AUDIO) return 0;
    return dir == VST3_DIR_INPUT ? 2 : 1; /* main stereo + aux sidechain input */
}
static vst3_tresult VST3_CALL sc_c_bus_info(void *s, vst3_int32 media, vst3_int32 dir, vst3_int32 idx, vst3_bus_info *bus) {
    (void)s;
    if (!bus || media != VST3_MEDIA_AUDIO) return VST3_K_INVALID_ARG;
    if (dir == VST3_DIR_INPUT && (idx < 0 || idx > 1)) return VST3_K_INVALID_ARG;
    if (dir == VST3_DIR_OUTPUT && idx != 0) return VST3_K_INVALID_ARG;
    memset(bus, 0, sizeof(*bus));
    bus->media_type = media;
    bus->direction = dir;
    bus->channel_count = 2;
    bus->bus_type = idx == 0 ? VST3_BUS_MAIN : VST3_BUS_AUX;
    bus->flags = idx == 0 ? 1 : 0;
    ascii_to_u16(idx == 0 ? "Stereo" : "Sidechain", bus->name);
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL sc_p_set_arr(void *s, vst3_speaker_arrangement *ins, vst3_int32 n_in, vst3_speaker_arrangement *outs, vst3_int32 n_out) {
    (void)s;
    if (n_in != 2 || n_out != 1 || !ins || !outs) return VST3_K_RESULT_FALSE;
    if (ins[0] != VST3_SPEAKER_STEREO || outs[0] != VST3_SPEAKER_STEREO) return VST3_K_RESULT_FALSE;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL sc_c_set_st(void *s, vst3_ibstream *st) {
    SplitComp *c = (SplitComp *)s;
    double v = 0.25; vst3_int32 n = 0;
    if (st->vtbl->read(st, &v, (vst3_int32)sizeof(v), &n) != VST3_K_RESULT_OK || n != (vst3_int32)sizeof(v)) return VST3_K_RESULT_FALSE;
    /* Verify trailing 70 KiB payload so tests exercise >64 KiB state resize. */
    uint8_t chunk[1024];
    size_t got = 0;
    while (got < 70000) {
        size_t want = (70000 - got) < sizeof(chunk) ? (70000 - got) : sizeof(chunk);
        vst3_int32 r = 0;
        if (st->vtbl->read(st, chunk, (vst3_int32)want, &r) != VST3_K_RESULT_OK || r <= 0) return VST3_K_RESULT_FALSE;
        for (vst3_int32 i = 0; i < r; ++i) {
            if (chunk[i] != (uint8_t)((got + (size_t)i) & 0xFFu)) return VST3_K_RESULT_FALSE;
        }
        got += (size_t)r;
    }
    c->scale_norm = v;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL sc_c_get_st(void *s, vst3_ibstream *st) {
    SplitComp *c = (SplitComp *)s;
    vst3_int32 n = 0;
    if (st->vtbl->write(st, &c->scale_norm, (vst3_int32)sizeof(c->scale_norm), &n) != VST3_K_RESULT_OK) return VST3_K_INTERNAL_ERROR;
    uint8_t chunk[1024];
    size_t sent = 0;
    while (sent < 70000) {
        size_t want = (70000 - sent) < sizeof(chunk) ? (70000 - sent) : sizeof(chunk);
        for (size_t i = 0; i < want; ++i) chunk[i] = (uint8_t)((sent + i) & 0xFFu);
        if (st->vtbl->write(st, chunk, (vst3_int32)want, &n) != VST3_K_RESULT_OK) return VST3_K_INTERNAL_ERROR;
        sent += want;
    }
    return VST3_K_RESULT_OK;
}

static vst3_tresult VST3_CALL sc_p_qi(void *s, const vst3_tuid iid, void **o) { return sc_qi(sc_from_proc(s), iid, o); }
static vst3_uint32  VST3_CALL sc_p_ar(void *s) { return sc_ar(sc_from_proc(s)); }
static vst3_uint32  VST3_CALL sc_p_rl(void *s) { return sc_rl(sc_from_proc(s)); }
static vst3_tresult VST3_CALL sc_p_setup(void *s, vst3_process_setup *setup) { (void)s; (void)setup; return VST3_K_RESULT_OK; }
static vst3_uint32  VST3_CALL sc_p_lat(void *s) { (void)s; return 0; }
static vst3_tresult VST3_CALL sc_p_proc(void *s, vst3_process_data *data) {
    SplitComp *c = sc_from_proc(s);
    if (data->input_parameter_changes) {
        int32_t qc = data->input_parameter_changes->vtbl->get_parameter_count(data->input_parameter_changes);
        for (int32_t i = 0; i < qc; ++i) {
            vst3_iparam_value_queue *q = data->input_parameter_changes->vtbl->get_parameter_data(data->input_parameter_changes, i);
            if (q && q->vtbl->get_parameter_id(q) == 7) {
                int32_t pc = q->vtbl->get_point_count(q);
                int32_t off = 0; double val = 0.0;
                if (pc > 0 && q->vtbl->get_point(q, pc - 1, &off, &val) == VST3_K_RESULT_OK) c->scale_norm = val;
            }
        }
    }
    double g = c->scale_norm;
    if (data->num_samples <= 0 || data->num_inputs < 2 || data->num_outputs < 1 || !data->inputs || !data->outputs) {
        return VST3_K_RESULT_OK;
    }
    if (data->symbolic_sample_size == VST3_SAMPLE64) {
        for (int32_t t = 0; t < data->num_samples; ++t) {
            data->outputs[0].channel_buffers64[0][t] = data->inputs[0].channel_buffers64[0][t] * g;
            data->outputs[0].channel_buffers64[1][t] = data->inputs[0].channel_buffers64[1][t] * g;
        }
    } else {
        for (int32_t t = 0; t < data->num_samples; ++t) {
            data->outputs[0].channel_buffers32[0][t] = (float)(data->inputs[0].channel_buffers32[0][t] * g);
            data->outputs[0].channel_buffers32[1][t] = (float)(data->inputs[0].channel_buffers32[1][t] * g);
        }
    }
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL sc_cp_qi(void *s, const vst3_tuid iid, void **o) { return sc_qi(sc_from_cp(s), iid, o); }
static vst3_uint32  VST3_CALL sc_cp_ar(void *s) { return sc_ar(sc_from_cp(s)); }
static vst3_uint32  VST3_CALL sc_cp_rl(void *s) { return sc_rl(sc_from_cp(s)); }
static vst3_tresult VST3_CALL sc_cp_conn(void *s, void *other) { (void)other; sc_from_cp(s)->connected = true; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL sc_cp_disc(void *s, void *other) { (void)other; sc_from_cp(s)->connected = false; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL sc_cp_notify(void *s, void *m) { (void)s; (void)m; return VST3_K_RESULT_OK; }

static vst3_uint32 se_ar(SplitCtrl *e) { return ++e->refs; }
static vst3_uint32 se_rl(SplitCtrl *e) { if (--e->refs == 0) { free(e); return 0; } return e->refs; }
static vst3_tresult se_qi(SplitCtrl *e, const vst3_tuid iid, void **o) {
    if (!o) return VST3_K_INVALID_ARG;
    if (f_uid_eq(iid, VST3_IID_FUNKNOWN) || f_uid_eq(iid, VST3_IID_IPLUGIN_BASE) || f_uid_eq(iid, VST3_IID_IEDIT_CONTROLLER)) {
        se_ar(e); *o = &e->ctrl_vtbl; return VST3_K_RESULT_OK;
    }
    if (f_uid_eq(iid, VST3_IID_ICONNECTION_POINT)) { se_ar(e); *o = &e->cp_vtbl; return VST3_K_RESULT_OK; }
    *o = NULL; return VST3_K_NO_INTERFACE;
}
static vst3_tresult VST3_CALL se_e_qi(void *s, const vst3_tuid iid, void **o) { return se_qi((SplitCtrl *)s, iid, o); }
static vst3_uint32  VST3_CALL se_e_ar(void *s) { return se_ar((SplitCtrl *)s); }
static vst3_uint32  VST3_CALL se_e_rl(void *s) { return se_rl((SplitCtrl *)s); }
static vst3_tresult VST3_CALL se_e_set_cs(void *s, vst3_ibstream *st) {
    SplitCtrl *e = (SplitCtrl *)s;
    double v = 0.0; vst3_int32 n = 0;
    if (st->vtbl->read(st, &v, (vst3_int32)sizeof(v), &n) == VST3_K_RESULT_OK && n == (vst3_int32)sizeof(v))
        e->scale_norm = v;
    return VST3_K_RESULT_OK;
}
static vst3_int32   VST3_CALL se_e_pcnt(void *s) { (void)s; return 1; }
static vst3_tresult VST3_CALL se_e_pinfo(void *s, vst3_int32 idx, vst3_parameter_info *info) {
    (void)s;
    if (!info || idx != 0) return VST3_K_INVALID_ARG;
    memset(info, 0, sizeof(*info));
    info->id = 7; ascii_to_u16("Scale", info->title); ascii_to_u16("", info->units);
    info->default_normalized_value = 0.25; info->flags = VST3_PARAM_CAN_AUTOMATE;
    return VST3_K_RESULT_OK;
}
static vst3_param_value VST3_CALL se_e_get(void *s, vst3_param_id id) { return id == 7 ? ((SplitCtrl *)s)->scale_norm : 0.0; }
static vst3_tresult VST3_CALL se_e_set(void *s, vst3_param_id id, vst3_param_value v) {
    if (id != 7) return VST3_K_INVALID_ARG;
    ((SplitCtrl *)s)->scale_norm = v;
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL se_cp_qi(void *s, const vst3_tuid iid, void **o) { return se_qi(se_from_cp(s), iid, o); }
static vst3_uint32  VST3_CALL se_cp_ar(void *s) { return se_ar(se_from_cp(s)); }
static vst3_uint32  VST3_CALL se_cp_rl(void *s) { return se_rl(se_from_cp(s)); }
static vst3_tresult VST3_CALL se_cp_conn(void *s, void *other) { (void)other; se_from_cp(s)->connected = true; return VST3_K_RESULT_OK; }
static vst3_tresult VST3_CALL se_cp_disc(void *s, void *other) { (void)other; se_from_cp(s)->connected = false; return VST3_K_RESULT_OK; }

static const vst3_icomponent_vtbl g_sc_comp_vtbl = {
    sc_c_qi, sc_c_ar, sc_c_rl, delay_c_init, delay_c_term,
    sc_c_ctrl_cid, delay_c_iomode, sc_c_bus_cnt, sc_c_bus_info,
    delay_c_routing, delay_c_act_bus, sc_c_set_act, sc_c_set_st, sc_c_get_st
};
static const vst3_iaudio_processor_vtbl g_sc_proc_vtbl = {
    sc_p_qi, sc_p_ar, sc_p_rl, sc_p_set_arr, delay_p_get_arr,
    delay_p_can_size, sc_p_lat, sc_p_setup, delay_p_set_proc, sc_p_proc, sc_p_lat
};
static const vst3_iconnection_point_vtbl g_sc_cp_vtbl = {
    sc_cp_qi, sc_cp_ar, sc_cp_rl, sc_cp_conn, sc_cp_disc, sc_cp_notify
};
static const vst3_iedit_controller_vtbl g_se_ctrl_vtbl = {
    se_e_qi, se_e_ar, se_e_rl, delay_e_init, delay_e_term,
    se_e_set_cs, delay_e_set_st, delay_e_get_st, se_e_pcnt, se_e_pinfo,
    delay_e_s_by_v, delay_e_v_by_s, delay_e_n2p, delay_e_p2n, se_e_get, se_e_set,
    delay_e_handler, delay_e_view
};
static const vst3_iconnection_point_vtbl g_se_cp_vtbl = {
    se_cp_qi, se_cp_ar, se_cp_rl, se_cp_conn, se_cp_disc, sc_cp_notify
};

/* ============================================================================
 * IPluginFactory2 exposing all three classes + controller class
 * ============================================================================ */

static vst3_tresult VST3_CALL fac_qi(void *self, const vst3_tuid iid, void **obj) {
    if (!obj) return VST3_K_INVALID_ARG;
    if (f_uid_eq(iid, VST3_IID_FUNKNOWN) || f_uid_eq(iid, VST3_IID_IPLUGIN_FACTORY) || f_uid_eq(iid, VST3_IID_IPLUGIN_FACTORY2)) {
        *obj = self;
        return VST3_K_RESULT_OK;
    }
    *obj = NULL;
    return VST3_K_NO_INTERFACE;
}
static vst3_uint32 VST3_CALL fac_ref(void *self) { (void)self; return 1; }
static vst3_tresult VST3_CALL fac_info(void *self, vst3_pfactory_info *info) {
    (void)self;
    if (!info) return VST3_K_INVALID_ARG;
    memset(info, 0, sizeof(*info));
    strcpy(info->vendor, "bruit");
    strcpy(info->url, "https://github.com/paralin/bruit");
    return VST3_K_RESULT_OK;
}
static vst3_int32 VST3_CALL fac_count(void *self) { (void)self; return 4; }
static vst3_tresult VST3_CALL fac_cinfo2(void *self, vst3_int32 idx, vst3_pclass_info2 *info) {
    (void)self;
    if (!info || idx < 0 || idx >= 4) return VST3_K_INVALID_ARG;
    memset(info, 0, sizeof(*info));
    strcpy(info->vendor, "bruit");
    strcpy(info->version, "1.0.0");
    strcpy(info->sdk_version, "VST 3.8.0");
    info->cardinality = 0x7FFFFFFF;
    if (idx == 0) {
        memcpy(info->cid, CID_DELAY, 16);
        strcpy(info->category, "Audio Module Class");
        strcpy(info->name, "Bruit Fixture Delay");
        strcpy(info->sub_categories, "Fx|Delay");
    } else if (idx == 1) {
        memcpy(info->cid, CID_SYNTH, 16);
        strcpy(info->category, "Audio Module Class");
        strcpy(info->name, "Bruit Fixture Synth");
        strcpy(info->sub_categories, "Instrument|Synth");
    } else if (idx == 2) {
        memcpy(info->cid, CID_SPLIT_COMP, 16);
        strcpy(info->category, "Audio Module Class");
        strcpy(info->name, "Bruit Fixture Split");
        strcpy(info->sub_categories, "Fx");
    } else {
        memcpy(info->cid, CID_SPLIT_CTRL, 16);
        strcpy(info->category, "Component Controller Class");
        strcpy(info->name, "Bruit Fixture Split Controller");
        strcpy(info->sub_categories, "");
    }
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL fac_cinfo(void *self, vst3_int32 idx, vst3_pclass_info *info) {
    vst3_pclass_info2 i2;
    if (fac_cinfo2(self, idx, &i2) != VST3_K_RESULT_OK || !info) return VST3_K_INVALID_ARG;
    memcpy(info->cid, i2.cid, 16);
    info->cardinality = i2.cardinality;
    memcpy(info->category, i2.category, sizeof(info->category));
    memcpy(info->name, i2.name, sizeof(info->name));
    return VST3_K_RESULT_OK;
}
static vst3_tresult VST3_CALL fac_create(void *self, vst3_fidstring cid, vst3_fidstring iid, void **obj) {
    (void)self;
    if (!cid || !iid || !obj) return VST3_K_INVALID_ARG;
    *obj = NULL;
    if (f_uid_eq((const vst3_int8 *)cid, CID_DELAY)) {
        DelayPlugin *d = (DelayPlugin *)calloc(1, sizeof(DelayPlugin));
        if (!d) return VST3_K_OUT_OF_MEMORY;
        d->comp_vtbl = &g_delay_comp_vtbl;
        d->proc_vtbl = &g_delay_proc_vtbl;
        d->ctrl_vtbl = &g_delay_ctrl_vtbl;
        d->refs = 0;
        d->gain_norm = 0.5;
        d->invert_norm = 0.0;
        vst3_tresult r = delay_qi(d, (const vst3_int8 *)iid, obj);
        if (r != VST3_K_RESULT_OK) free(d);
        return r;
    }
    if (f_uid_eq((const vst3_int8 *)cid, CID_SYNTH)) {
        SynthPlugin *x = (SynthPlugin *)calloc(1, sizeof(SynthPlugin));
        if (!x) return VST3_K_OUT_OF_MEMORY;
        x->comp_vtbl = &g_synth_comp_vtbl;
        x->proc_vtbl = &g_synth_proc_vtbl;
        x->ctrl_vtbl = &g_synth_ctrl_vtbl;
        x->refs = 0;
        x->last_tempo = 120.0;
        vst3_tresult r = synth_qi(x, (const vst3_int8 *)iid, obj);
        if (r != VST3_K_RESULT_OK) free(x);
        return r;
    }
    if (f_uid_eq((const vst3_int8 *)cid, CID_SPLIT_COMP)) {
        SplitComp *c = (SplitComp *)calloc(1, sizeof(SplitComp));
        if (!c) return VST3_K_OUT_OF_MEMORY;
        c->comp_vtbl = &g_sc_comp_vtbl;
        c->proc_vtbl = &g_sc_proc_vtbl;
        c->cp_vtbl = &g_sc_cp_vtbl;
        c->refs = 0;
        c->scale_norm = 0.25;
        vst3_tresult r = sc_qi(c, (const vst3_int8 *)iid, obj);
        if (r != VST3_K_RESULT_OK) free(c);
        return r;
    }
    if (f_uid_eq((const vst3_int8 *)cid, CID_SPLIT_CTRL)) {
        SplitCtrl *e = (SplitCtrl *)calloc(1, sizeof(SplitCtrl));
        if (!e) return VST3_K_OUT_OF_MEMORY;
        e->ctrl_vtbl = &g_se_ctrl_vtbl;
        e->cp_vtbl = &g_se_cp_vtbl;
        e->refs = 0;
        e->scale_norm = 0.25;
        vst3_tresult r = se_qi(e, (const vst3_int8 *)iid, obj);
        if (r != VST3_K_RESULT_OK) free(e);
        return r;
    }
    return VST3_K_NO_INTERFACE;
}

static const vst3_iplugin_factory2_vtbl g_fac_vtbl = {
    fac_qi, fac_ref, fac_ref, fac_info, fac_count, fac_cinfo, fac_create, fac_cinfo2
};
static vst3_iplugin_factory2 g_factory = { &g_fac_vtbl };

vst3_iplugin_factory *bruit_vst3_fixture_factory(void) {
    return (vst3_iplugin_factory *)&g_factory;
}

#if defined(BRUIT_VST3_BUNDLE)
#if defined(__APPLE__)
__attribute__((visibility("default"))) bool bundleEntry(void *bundle) { (void)bundle; return true; }
__attribute__((visibility("default"))) bool bundleExit(void) { return true; }
#else
__attribute__((visibility("default"))) bool ModuleEntry(void *lib) { (void)lib; return true; }
__attribute__((visibility("default"))) bool ModuleExit(void) { return true; }
#endif
__attribute__((visibility("default"))) vst3_iplugin_factory *GetPluginFactory(void) {
    return bruit_vst3_fixture_factory();
}
#endif
