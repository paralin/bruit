/*
 * Self-contained C11 binary ABI definitions for VST 3.7/3.8 hosting.
 *
 * Matches the published MIT-licensed Steinberg VST 3 pluginterfaces COM ABI
 * (FUnknown, IPluginBase, IPluginFactory, IPluginFactory2, IBStream,
 * IComponent, IAudioProcessor, IEditController, IConnectionPoint,
 * IHostApplication, IComponentHandler, IParameterChanges, IParamValueQueue,
 * IEventList). Zero external SDK dependencies.
 */
#ifndef BRUIT_VST3_ABI_H
#define BRUIT_VST3_ABI_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#if defined(_WIN32)
#define VST3_CALL __stdcall
#define VST3_COM_COMPATIBLE 1
#else
#define VST3_CALL
#define VST3_COM_COMPATIBLE 0
#endif

typedef int8_t   vst3_int8;
typedef uint8_t  vst3_uint8;
typedef int16_t  vst3_int16;
typedef uint16_t vst3_uint16;
typedef int32_t  vst3_int32;
typedef uint32_t vst3_uint32;
typedef int64_t  vst3_int64;
typedef uint64_t vst3_uint64;
typedef uint8_t  vst3_tbool;
typedef int32_t  vst3_tresult;
typedef int8_t   vst3_tuid[16];
typedef const char *vst3_fidstring;
typedef int16_t  vst3_tchar;
typedef vst3_tchar vst3_string128[128];
typedef uint32_t vst3_param_id;
typedef double   vst3_param_value;
typedef double   vst3_sample_rate;
typedef int64_t  vst3_tsamples;
typedef double   vst3_tquarter_notes;
typedef uint64_t vst3_speaker_arrangement;

#if VST3_COM_COMPATIBLE
#define VST3_UID(l1, l2, l3, l4) { \
    (vst3_int8)(((uint32_t)(l1) & 0x000000FFu)      ), \
    (vst3_int8)(((uint32_t)(l1) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l1) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l1) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l2) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l2) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l2) & 0x000000FFu)      ), \
    (vst3_int8)(((uint32_t)(l2) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l3) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l3) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l3) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l3) & 0x000000FFu)      ), \
    (vst3_int8)(((uint32_t)(l4) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l4) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l4) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l4) & 0x000000FFu)      )  \
}
enum {
    VST3_K_NO_INTERFACE    = (vst3_tresult)0x80004002L,
    VST3_K_RESULT_OK       = (vst3_tresult)0x00000000L,
    VST3_K_RESULT_FALSE    = (vst3_tresult)0x00000001L,
    VST3_K_INVALID_ARG     = (vst3_tresult)0x80070057L,
    VST3_K_NOT_IMPLEMENTED = (vst3_tresult)0x80004001L,
    VST3_K_INTERNAL_ERROR  = (vst3_tresult)0x80004005L,
    VST3_K_NOT_INITIALIZED = (vst3_tresult)0x8000FFFFL,
    VST3_K_OUT_OF_MEMORY   = (vst3_tresult)0x8007000EL
};
#else
#define VST3_UID(l1, l2, l3, l4) { \
    (vst3_int8)(((uint32_t)(l1) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l1) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l1) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l1) & 0x000000FFu)      ), \
    (vst3_int8)(((uint32_t)(l2) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l2) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l2) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l2) & 0x000000FFu)      ), \
    (vst3_int8)(((uint32_t)(l3) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l3) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l3) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l3) & 0x000000FFu)      ), \
    (vst3_int8)(((uint32_t)(l4) & 0xFF000000u) >> 24), \
    (vst3_int8)(((uint32_t)(l4) & 0x00FF0000u) >> 16), \
    (vst3_int8)(((uint32_t)(l4) & 0x0000FF00u) >>  8), \
    (vst3_int8)(((uint32_t)(l4) & 0x000000FFu)      )  \
}
enum {
    VST3_K_NO_INTERFACE    = -1,
    VST3_K_RESULT_OK       =  0,
    VST3_K_RESULT_FALSE    =  1,
    VST3_K_INVALID_ARG     =  2,
    VST3_K_NOT_IMPLEMENTED =  3,
    VST3_K_INTERNAL_ERROR  =  4,
    VST3_K_NOT_INITIALIZED =  5,
    VST3_K_OUT_OF_MEMORY   =  6
};
#endif

static const vst3_tuid VST3_IID_FUNKNOWN           = VST3_UID(0x00000000, 0x00000000, 0xC0000000, 0x00000046);
static const vst3_tuid VST3_IID_IPLUGIN_BASE       = VST3_UID(0x22888DDB, 0x156E45AE, 0x8358B348, 0x08190625);
static const vst3_tuid VST3_IID_IPLUGIN_FACTORY    = VST3_UID(0x7A4D811C, 0x52114A1F, 0xAED9D2EE, 0x0B43BF9F);
static const vst3_tuid VST3_IID_IPLUGIN_FACTORY2   = VST3_UID(0x0007B650, 0xF24B4C0B, 0xA464EDB9, 0xF00B2ABB);
static const vst3_tuid VST3_IID_IBSTREAM           = VST3_UID(0xC3BF6EA2, 0x30994752, 0x9B6BF990, 0x1EE33E9B);
static const vst3_tuid VST3_IID_ICOMPONENT         = VST3_UID(0xE831FF31, 0xF2D54301, 0x928EBBEE, 0x25697802);
static const vst3_tuid VST3_IID_IAUDIO_PROCESSOR   = VST3_UID(0x42043F99, 0xB7DA453C, 0xA569E79D, 0x9AAEC33D);
static const vst3_tuid VST3_IID_IEDIT_CONTROLLER   = VST3_UID(0xDCD7BBE3, 0x7742448D, 0xA874AACC, 0x979C759E);
static const vst3_tuid VST3_IID_ICONNECTION_POINT  = VST3_UID(0x70A4156F, 0x6E6E4026, 0x989148BF, 0xAA60D8D1);
static const vst3_tuid VST3_IID_IHOST_APPLICATION  = VST3_UID(0x58E595CC, 0xDB2D4969, 0x8B6AAF8C, 0x36A664E5);
static const vst3_tuid VST3_IID_ICOMPONENT_HANDLER = VST3_UID(0x93A0BEA3, 0x0BD045DB, 0x8E890B0C, 0xC1E46AC6);
static const vst3_tuid VST3_IID_IPARAMETER_CHANGES = VST3_UID(0xA4779663, 0x0BB64A56, 0xB44384A8, 0x466FEB9D);
static const vst3_tuid VST3_IID_IPARAM_VALUE_QUEUE = VST3_UID(0x01263A18, 0xED074F6F, 0x98C9D356, 0x4686F9BA);
static const vst3_tuid VST3_IID_IEVENT_LIST        = VST3_UID(0x3A2C4214, 0x346349FE, 0xB2C4F397, 0xB9695A44);

enum {
    VST3_MEDIA_AUDIO = 0,
    VST3_MEDIA_EVENT = 1,
    VST3_DIR_INPUT   = 0,
    VST3_DIR_OUTPUT  = 1,
    VST3_BUS_MAIN    = 0,
    VST3_BUS_AUX     = 1,
    VST3_MODE_REALTIME = 0,
    VST3_MODE_PREFETCH = 1,
    VST3_MODE_OFFLINE  = 2,
    VST3_SAMPLE32 = 0,
    VST3_SAMPLE64 = 1,
    VST3_SEEK_SET = 0,
    VST3_SEEK_CUR = 1,
    VST3_SEEK_END = 2,
    VST3_EVENT_NOTE_ON       = 0,
    VST3_EVENT_NOTE_OFF      = 1,
    VST3_EVENT_DATA          = 2,
    VST3_EVENT_POLY_PRESSURE = 3,
    VST3_CTX_PLAYING         = 1 << 1,
    VST3_CTX_PROJ_TIME_MUSIC = 1 << 9,
    VST3_CTX_TEMPO_VALID     = 1 << 10,
    VST3_CTX_TIME_SIG_VALID  = 1 << 13,
    VST3_PARAM_CAN_AUTOMATE  = 1 << 0,
    VST3_PARAM_IS_BYPASS     = 1 << 16
};

#define VST3_INFINITE_TAIL UINT32_MAX
#define VST3_SPEAKER_STEREO ((vst3_speaker_arrangement)((1ULL << 0) | (1ULL << 1)))
#define VST3_SPEAKER_MONO   ((vst3_speaker_arrangement)(1ULL << 19))

typedef struct vst3_funknown_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
} vst3_funknown_vtbl;

typedef struct vst3_funknown {
    const vst3_funknown_vtbl *vtbl;
} vst3_funknown;

typedef struct vst3_pfactory_info {
    char vendor[64];
    char url[256];
    char email[128];
    vst3_int32 flags;
} vst3_pfactory_info;

typedef struct vst3_pclass_info {
    vst3_tuid cid;
    vst3_int32 cardinality;
    char category[32];
    char name[64];
} vst3_pclass_info;

typedef struct vst3_pclass_info2 {
    vst3_tuid cid;
    vst3_int32 cardinality;
    char category[32];
    char name[64];
    vst3_uint32 class_flags;
    char sub_categories[128];
    char vendor[64];
    char version[64];
    char sdk_version[64];
} vst3_pclass_info2;

typedef struct vst3_iplugin_factory_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *get_factory_info)(void *self, vst3_pfactory_info *info);
    vst3_int32   (VST3_CALL *count_classes)(void *self);
    vst3_tresult (VST3_CALL *get_class_info)(void *self, vst3_int32 index, vst3_pclass_info *info);
    vst3_tresult (VST3_CALL *create_instance)(void *self, vst3_fidstring cid, vst3_fidstring iid, void **obj);
} vst3_iplugin_factory_vtbl;

typedef struct vst3_iplugin_factory {
    const vst3_iplugin_factory_vtbl *vtbl;
} vst3_iplugin_factory;

typedef struct vst3_iplugin_factory2_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *get_factory_info)(void *self, vst3_pfactory_info *info);
    vst3_int32   (VST3_CALL *count_classes)(void *self);
    vst3_tresult (VST3_CALL *get_class_info)(void *self, vst3_int32 index, vst3_pclass_info *info);
    vst3_tresult (VST3_CALL *create_instance)(void *self, vst3_fidstring cid, vst3_fidstring iid, void **obj);
    vst3_tresult (VST3_CALL *get_class_info2)(void *self, vst3_int32 index, vst3_pclass_info2 *info);
} vst3_iplugin_factory2_vtbl;

typedef struct vst3_iplugin_factory2 {
    const vst3_iplugin_factory2_vtbl *vtbl;
} vst3_iplugin_factory2;

typedef struct vst3_ibstream_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *read)(void *self, void *buffer, vst3_int32 num_bytes, vst3_int32 *num_read);
    vst3_tresult (VST3_CALL *write)(void *self, void *buffer, vst3_int32 num_bytes, vst3_int32 *num_written);
    vst3_tresult (VST3_CALL *seek)(void *self, vst3_int64 pos, vst3_int32 mode, vst3_int64 *result);
    vst3_tresult (VST3_CALL *tell)(void *self, vst3_int64 *pos);
} vst3_ibstream_vtbl;

typedef struct vst3_ibstream {
    const vst3_ibstream_vtbl *vtbl;
} vst3_ibstream;

typedef struct vst3_bus_info {
    vst3_int32 media_type;
    vst3_int32 direction;
    vst3_int32 channel_count;
    vst3_string128 name;
    vst3_int32 bus_type;
    vst3_uint32 flags;
} vst3_bus_info;

typedef struct vst3_routing_info {
    vst3_int32 media_type;
    vst3_int32 bus_index;
    vst3_int32 channel;
} vst3_routing_info;

typedef struct vst3_icomponent_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *initialize)(void *self, vst3_funknown *context);
    vst3_tresult (VST3_CALL *terminate)(void *self);
    vst3_tresult (VST3_CALL *get_controller_class_id)(void *self, vst3_tuid class_id);
    vst3_tresult (VST3_CALL *set_io_mode)(void *self, vst3_int32 mode);
    vst3_int32   (VST3_CALL *get_bus_count)(void *self, vst3_int32 media_type, vst3_int32 dir);
    vst3_tresult (VST3_CALL *get_bus_info)(void *self, vst3_int32 media_type, vst3_int32 dir, vst3_int32 index, vst3_bus_info *bus);
    vst3_tresult (VST3_CALL *get_routing_info)(void *self, vst3_routing_info *in_info, vst3_routing_info *out_info);
    vst3_tresult (VST3_CALL *activate_bus)(void *self, vst3_int32 media_type, vst3_int32 dir, vst3_int32 index, vst3_tbool state);
    vst3_tresult (VST3_CALL *set_active)(void *self, vst3_tbool state);
    vst3_tresult (VST3_CALL *set_state)(void *self, vst3_ibstream *state);
    vst3_tresult (VST3_CALL *get_state)(void *self, vst3_ibstream *state);
} vst3_icomponent_vtbl;

typedef struct vst3_icomponent {
    const vst3_icomponent_vtbl *vtbl;
} vst3_icomponent;

typedef struct vst3_process_setup {
    vst3_int32 process_mode;
    vst3_int32 symbolic_sample_size;
    vst3_int32 max_samples_per_block;
    vst3_sample_rate sample_rate;
} vst3_process_setup;

typedef struct vst3_audio_bus_buffers {
    vst3_int32 num_channels;
    vst3_uint64 silence_flags;
    union {
        float **channel_buffers32;
        double **channel_buffers64;
    };
} vst3_audio_bus_buffers;

typedef struct vst3_iparam_value_queue_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_param_id (VST3_CALL *get_parameter_id)(void *self);
    vst3_int32   (VST3_CALL *get_point_count)(void *self);
    vst3_tresult (VST3_CALL *get_point)(void *self, vst3_int32 index, vst3_int32 *sample_offset, vst3_param_value *value);
    vst3_tresult (VST3_CALL *add_point)(void *self, vst3_int32 sample_offset, vst3_param_value value, vst3_int32 *index);
} vst3_iparam_value_queue_vtbl;

typedef struct vst3_iparam_value_queue {
    const vst3_iparam_value_queue_vtbl *vtbl;
} vst3_iparam_value_queue;

typedef struct vst3_iparameter_changes_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_int32   (VST3_CALL *get_parameter_count)(void *self);
    vst3_iparam_value_queue *(VST3_CALL *get_parameter_data)(void *self, vst3_int32 index);
    vst3_iparam_value_queue *(VST3_CALL *add_parameter_data)(void *self, const vst3_param_id *id, vst3_int32 *index);
} vst3_iparameter_changes_vtbl;

typedef struct vst3_iparameter_changes {
    const vst3_iparameter_changes_vtbl *vtbl;
} vst3_iparameter_changes;

typedef struct vst3_note_on_event {
    vst3_int16 channel;
    vst3_int16 pitch;
    float tuning;
    float velocity;
    vst3_int32 length;
    vst3_int32 note_id;
} vst3_note_on_event;

typedef struct vst3_note_off_event {
    vst3_int16 channel;
    vst3_int16 pitch;
    float velocity;
    vst3_int32 note_id;
    float tuning;
} vst3_note_off_event;

typedef struct vst3_poly_pressure_event {
    vst3_int16 channel;
    vst3_int16 pitch;
    float pressure;
    vst3_int32 note_id;
} vst3_poly_pressure_event;

typedef struct vst3_data_event {
    vst3_uint32 size;
    vst3_uint32 type;
    const vst3_uint8 *bytes;
} vst3_data_event;

typedef struct vst3_event {
    vst3_int32 bus_index;
    vst3_int32 sample_offset;
    vst3_tquarter_notes ppq_position;
    vst3_uint16 flags;
    vst3_uint16 type;
    union {
        vst3_note_on_event note_on;
        vst3_note_off_event note_off;
        vst3_data_event data;
        vst3_poly_pressure_event poly_pressure;
        vst3_uint8 pad[24];
    };
} vst3_event;

typedef struct vst3_ievent_list_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_int32   (VST3_CALL *get_event_count)(void *self);
    vst3_tresult (VST3_CALL *get_event)(void *self, vst3_int32 index, vst3_event *e);
    vst3_tresult (VST3_CALL *add_event)(void *self, vst3_event *e);
} vst3_ievent_list_vtbl;

typedef struct vst3_ievent_list {
    const vst3_ievent_list_vtbl *vtbl;
} vst3_ievent_list;

typedef struct vst3_chord {
    vst3_uint8 key_note;
    vst3_uint8 root_note;
    vst3_int16 chord_mask;
} vst3_chord;

typedef struct vst3_frame_rate {
    vst3_uint32 frames_per_second;
    vst3_uint32 flags;
} vst3_frame_rate;

typedef struct vst3_process_context {
    vst3_uint32 state;
    double sample_rate;
    vst3_tsamples project_time_samples;
    vst3_int64 system_time;
    vst3_tsamples continuous_time_samples;
    vst3_tquarter_notes project_time_music;
    vst3_tquarter_notes bar_position_music;
    vst3_tquarter_notes cycle_start_music;
    vst3_tquarter_notes cycle_end_music;
    double tempo;
    vst3_int32 time_sig_numerator;
    vst3_int32 time_sig_denominator;
    vst3_chord chord;
    vst3_int32 smpte_offset_subframes;
    vst3_frame_rate frame_rate;
    vst3_int32 samples_to_next_clock;
} vst3_process_context;

typedef struct vst3_process_data {
    vst3_int32 process_mode;
    vst3_int32 symbolic_sample_size;
    vst3_int32 num_samples;
    vst3_int32 num_inputs;
    vst3_int32 num_outputs;
    vst3_audio_bus_buffers *inputs;
    vst3_audio_bus_buffers *outputs;
    vst3_iparameter_changes *input_parameter_changes;
    vst3_iparameter_changes *output_parameter_changes;
    vst3_ievent_list *input_events;
    vst3_ievent_list *output_events;
    vst3_process_context *process_context;
} vst3_process_data;

typedef struct vst3_iaudio_processor_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *set_bus_arrangements)(void *self, vst3_speaker_arrangement *inputs, vst3_int32 num_ins, vst3_speaker_arrangement *outputs, vst3_int32 num_outs);
    vst3_tresult (VST3_CALL *get_bus_arrangement)(void *self, vst3_int32 dir, vst3_int32 index, vst3_speaker_arrangement *arr);
    vst3_tresult (VST3_CALL *can_process_sample_size)(void *self, vst3_int32 symbolic_sample_size);
    vst3_uint32  (VST3_CALL *get_latency_samples)(void *self);
    vst3_tresult (VST3_CALL *setup_processing)(void *self, vst3_process_setup *setup);
    vst3_tresult (VST3_CALL *set_processing)(void *self, vst3_tbool state);
    vst3_tresult (VST3_CALL *process)(void *self, vst3_process_data *data);
    vst3_uint32  (VST3_CALL *get_tail_samples)(void *self);
} vst3_iaudio_processor_vtbl;

typedef struct vst3_iaudio_processor {
    const vst3_iaudio_processor_vtbl *vtbl;
} vst3_iaudio_processor;

typedef struct vst3_parameter_info {
    vst3_param_id id;
    vst3_string128 title;
    vst3_string128 short_title;
    vst3_string128 units;
    vst3_int32 step_count;
    vst3_param_value default_normalized_value;
    vst3_int32 unit_id;
    vst3_int32 flags;
} vst3_parameter_info;

typedef struct vst3_icomponent_handler_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *begin_edit)(void *self, vst3_param_id id);
    vst3_tresult (VST3_CALL *perform_edit)(void *self, vst3_param_id id, vst3_param_value value_normalized);
    vst3_tresult (VST3_CALL *end_edit)(void *self, vst3_param_id id);
    vst3_tresult (VST3_CALL *restart_component)(void *self, vst3_int32 flags);
} vst3_icomponent_handler_vtbl;

typedef struct vst3_icomponent_handler {
    const vst3_icomponent_handler_vtbl *vtbl;
} vst3_icomponent_handler;

typedef struct vst3_iedit_controller_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *initialize)(void *self, vst3_funknown *context);
    vst3_tresult (VST3_CALL *terminate)(void *self);
    vst3_tresult (VST3_CALL *set_component_state)(void *self, vst3_ibstream *state);
    vst3_tresult (VST3_CALL *set_state)(void *self, vst3_ibstream *state);
    vst3_tresult (VST3_CALL *get_state)(void *self, vst3_ibstream *state);
    vst3_int32   (VST3_CALL *get_parameter_count)(void *self);
    vst3_tresult (VST3_CALL *get_parameter_info)(void *self, vst3_int32 param_index, vst3_parameter_info *info);
    vst3_tresult (VST3_CALL *get_param_string_by_value)(void *self, vst3_param_id id, vst3_param_value value_normalized, vst3_string128 string);
    vst3_tresult (VST3_CALL *get_param_value_by_string)(void *self, vst3_param_id id, vst3_tchar *string, vst3_param_value *value_normalized);
    vst3_param_value (VST3_CALL *normalized_param_to_plain)(void *self, vst3_param_id id, vst3_param_value value_normalized);
    vst3_param_value (VST3_CALL *plain_param_to_normalized)(void *self, vst3_param_id id, vst3_param_value plain_value);
    vst3_param_value (VST3_CALL *get_param_normalized)(void *self, vst3_param_id id);
    vst3_tresult (VST3_CALL *set_param_normalized)(void *self, vst3_param_id id, vst3_param_value value);
    vst3_tresult (VST3_CALL *set_component_handler)(void *self, vst3_icomponent_handler *handler);
    void *(VST3_CALL *create_view)(void *self, vst3_fidstring name);
} vst3_iedit_controller_vtbl;

typedef struct vst3_iedit_controller {
    const vst3_iedit_controller_vtbl *vtbl;
} vst3_iedit_controller;

typedef struct vst3_iconnection_point_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *connect)(void *self, void *other);
    vst3_tresult (VST3_CALL *disconnect)(void *self, void *other);
    vst3_tresult (VST3_CALL *notify)(void *self, void *message);
} vst3_iconnection_point_vtbl;

typedef struct vst3_iconnection_point {
    const vst3_iconnection_point_vtbl *vtbl;
} vst3_iconnection_point;

typedef struct vst3_ihost_application_vtbl {
    vst3_tresult (VST3_CALL *query_interface)(void *self, const vst3_tuid iid, void **obj);
    vst3_uint32  (VST3_CALL *add_ref)(void *self);
    vst3_uint32  (VST3_CALL *release)(void *self);
    vst3_tresult (VST3_CALL *get_name)(void *self, vst3_string128 name);
    vst3_tresult (VST3_CALL *create_instance)(void *self, vst3_tuid cid, vst3_tuid iid, void **obj);
} vst3_ihost_application_vtbl;

typedef struct vst3_ihost_application {
    const vst3_ihost_application_vtbl *vtbl;
} vst3_ihost_application;

typedef vst3_iplugin_factory *(VST3_CALL *vst3_get_factory_fn)(void);

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && UINTPTR_MAX == UINT64_MAX
#include <stddef.h>
_Static_assert(sizeof(vst3_pfactory_info) == 452, "vst3_pfactory_info ABI size mismatch");
_Static_assert(sizeof(vst3_pclass_info) == 116, "vst3_pclass_info ABI size mismatch");
_Static_assert(sizeof(vst3_pclass_info2) == 440, "vst3_pclass_info2 ABI size mismatch");
_Static_assert(sizeof(vst3_bus_info) == 276, "vst3_bus_info ABI size mismatch");
_Static_assert(sizeof(vst3_process_setup) == 24, "vst3_process_setup ABI size mismatch");
_Static_assert(sizeof(vst3_audio_bus_buffers) == 24, "vst3_audio_bus_buffers ABI size mismatch");
_Static_assert(sizeof(vst3_event) == 48, "vst3_event ABI size mismatch");
_Static_assert(offsetof(vst3_event, note_on) == 24, "vst3_event union offset mismatch");
_Static_assert(sizeof(vst3_process_context) == 112, "vst3_process_context ABI size mismatch");
_Static_assert(sizeof(vst3_process_data) == 80, "vst3_process_data ABI size mismatch");
_Static_assert(sizeof(vst3_parameter_info) == 792, "vst3_parameter_info ABI size mismatch");
#endif

#endif /* BRUIT_VST3_ABI_H */
