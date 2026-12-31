#include <portaudio.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2, "audio callbacks require lock-free counters");
_Static_assert(sizeof(double) == sizeof(uint64_t), "device clock uses binary64");

typedef struct {
    PaStream *stream;
    float *samples;
    size_t capacity;
    bool capture;
    unsigned channels;
    _Atomic unsigned long long write_at;
    _Atomic unsigned long long read_at;
    _Atomic unsigned long long frames;
    _Atomic unsigned long long lost_frames;
    _Atomic unsigned long long host_xruns;
    _Atomic unsigned long long clock_bits;
} Audio;

// Serialize PortAudio global control operations. The callback never takes this lock.
static pthread_mutex_t control = PTHREAD_MUTEX_INITIALIZER;

static Audio *from_handle(uint64_t handle) {
    return (Audio *)(uintptr_t)handle;
}

static size_t ring_write(Audio *audio, const float *input, size_t frames) {
    unsigned long long head = atomic_load_explicit(&audio->write_at, memory_order_relaxed);
    unsigned long long tail = atomic_load_explicit(&audio->read_at, memory_order_acquire);
    size_t writable = audio->capacity - (size_t)(head - tail);
    if (frames > writable) frames = writable;
    for (size_t i = 0; i < frames; ++i) {
        size_t slot = (size_t)(head + i) & (audio->capacity - 1);
        for (unsigned channel = 0; channel < audio->channels; ++channel)
            audio->samples[slot * audio->channels + channel] = input[i * audio->channels + channel];
    }
    atomic_store_explicit(&audio->write_at, head + frames, memory_order_release);
    return frames;
}

static size_t ring_read(Audio *audio, float *output, size_t frames) {
    unsigned long long tail = atomic_load_explicit(&audio->read_at, memory_order_relaxed);
    unsigned long long head = atomic_load_explicit(&audio->write_at, memory_order_acquire);
    size_t readable = (size_t)(head - tail);
    if (frames > readable) frames = readable;
    for (size_t i = 0; i < frames; ++i) {
        size_t slot = (size_t)(tail + i) & (audio->capacity - 1);
        for (unsigned channel = 0; channel < audio->channels; ++channel)
            output[i * audio->channels + channel] = audio->samples[slot * audio->channels + channel];
    }
    atomic_store_explicit(&audio->read_at, tail + frames, memory_order_release);
    return frames;
}

static int transfer(const void *input, void *output, unsigned long frames,
                    const PaStreamCallbackTimeInfo *time, PaStreamCallbackFlags status,
                    void *user) {
    Audio *audio = user;
    size_t transferred = 0;
    if (audio->capture) {
        if (input) transferred = ring_write(audio, input, frames);
    } else if (output) {
        float *data = output;
        transferred = ring_read(audio, data, frames);
        for (size_t i = transferred * audio->channels; i < frames * audio->channels; ++i)
            data[i] = 0.0f;
    }
    double endpoint_time = audio->capture ? time->inputBufferAdcTime : time->outputBufferDacTime;
    uint64_t bits;
    memcpy(&bits, &endpoint_time, sizeof bits);
    atomic_store_explicit(&audio->clock_bits, bits, memory_order_relaxed);
    atomic_fetch_add_explicit(&audio->frames, frames, memory_order_relaxed);
    atomic_fetch_add_explicit(&audio->lost_frames, frames - transferred, memory_order_relaxed);
    if (status & (paInputOverflow | paInputUnderflow | paOutputOverflow | paOutputUnderflow))
        atomic_fetch_add_explicit(&audio->host_xruns, 1, memory_order_relaxed);
    return paContinue;
}

static Audio *allocate_ring(uint32_t capacity, unsigned channels, bool capture) {
    if (capacity == 0 || (capacity & (capacity - 1)) || capacity > 1048576 ||
        channels < 1 || channels > 2) return NULL;
    Audio *audio = calloc(1, sizeof *audio);
    if (!audio) return NULL;
    audio->samples = calloc((size_t)capacity * channels, sizeof *audio->samples);
    if (!audio->samples) { free(audio); return NULL; }
    atomic_init(&audio->write_at, 0);
    atomic_init(&audio->read_at, 0);
    atomic_init(&audio->frames, 0);
    atomic_init(&audio->lost_frames, 0);
    atomic_init(&audio->host_xruns, 0);
    atomic_init(&audio->clock_bits, 0);
    audio->capacity = capacity;
    audio->channels = channels;
    audio->capture = capture;
    return audio;
}

static void free_ring(Audio *audio) {
    free(audio->samples);
    free(audio);
}

int32_t bruit_device_count(void) {
    pthread_mutex_lock(&control);
    PaError error = Pa_Initialize();
    int32_t count = error;
    if (!error) {
        count = Pa_GetDeviceCount();
        Pa_Terminate();
    }
    pthread_mutex_unlock(&control);
    return count;
}

int32_t bruit_device_info(int32_t index, uint8_t *name, size_t capacity,
                          uint32_t *inputs, uint32_t *outputs, double *rate) {
    pthread_mutex_lock(&control);
    PaError error = Pa_Initialize();
    if (!error) {
        const PaDeviceInfo *device = Pa_GetDeviceInfo(index);
        if (!device) error = paInvalidDevice;
        else {
            *inputs = (uint32_t)device->maxInputChannels;
            *outputs = (uint32_t)device->maxOutputChannels;
            *rate = device->defaultSampleRate;
            size_t bytes = strlen(device->name);
            if (bytes > capacity) error = paBufferTooSmall;
            else {
                memcpy(name, device->name, bytes);
                error = (PaError)bytes;
            }
        }
        Pa_Terminate();
    }
    pthread_mutex_unlock(&control);
    return error;
}

int32_t bruit_device_open(int32_t index, uint32_t rate, uint32_t capacity,
                          uint32_t channels, bool capture, uint64_t *handle) {
    *handle = 0;
    Audio *audio = allocate_ring(capacity, channels, capture);
    if (!audio) return paInsufficientMemory;
    pthread_mutex_lock(&control);
    PaError error = Pa_Initialize();
    if (!error) {
        if (index == -1) index = capture ? Pa_GetDefaultInputDevice() : Pa_GetDefaultOutputDevice();
        const PaDeviceInfo *device = Pa_GetDeviceInfo(index);
        if (!device) error = paInvalidDevice;
        else {
            PaStreamParameters args = {
                .device = index,
                .channelCount = (int)channels,
                .sampleFormat = paFloat32,
                .suggestedLatency = capture ? device->defaultLowInputLatency : device->defaultLowOutputLatency,
            };
            error = Pa_OpenStream(&audio->stream, capture ? &args : NULL, capture ? NULL : &args,
                                  rate, paFramesPerBufferUnspecified, paNoFlag, transfer, audio);
        }
        if (error) Pa_Terminate();
    }
    pthread_mutex_unlock(&control);
    if (error) free_ring(audio);
    else *handle = (uint64_t)(uintptr_t)audio;
    return error;
}

int32_t bruit_device_start(uint64_t handle) {
    Audio *audio = from_handle(handle);
    pthread_mutex_lock(&control);
    PaError error = Pa_StartStream(audio->stream);
    pthread_mutex_unlock(&control);
    return error;
}

int32_t bruit_device_active(uint64_t handle) {
    return Pa_IsStreamActive(from_handle(handle)->stream);
}

int32_t bruit_device_close(uint64_t handle) {
    Audio *audio = from_handle(handle);
    pthread_mutex_lock(&control);
    PaError error = paNoError;
    if (audio->stream) {
        // Join the callback before attempting to destroy the native handle.
        error = Pa_AbortStream(audio->stream);
        if (error == paNoError || error == paStreamIsStopped) {
            error = Pa_CloseStream(audio->stream);
            audio->stream = NULL;
            Pa_Terminate();
        }
    }
    pthread_mutex_unlock(&control);
    if (!error) free_ring(audio);
    return error;
}

uint64_t bruit_device_write(uint64_t handle, const float *samples, size_t count) {
    Audio *audio = from_handle(handle);
    return audio->capture ? 0 : ring_write(audio, samples, count / audio->channels);
}

uint64_t bruit_device_read(uint64_t handle, float *samples, size_t count) {
    Audio *audio = from_handle(handle);
    return audio->capture ? ring_read(audio, samples, count / audio->channels) : 0;
}

void bruit_device_stats(uint64_t handle, uint64_t *frames, uint64_t *lost,
                        uint64_t *xruns, double *clock) {
    Audio *audio = from_handle(handle);
    *frames = atomic_load_explicit(&audio->frames, memory_order_relaxed);
    *lost = atomic_load_explicit(&audio->lost_frames, memory_order_relaxed);
    *xruns = atomic_load_explicit(&audio->host_xruns, memory_order_relaxed);
    uint64_t bits = atomic_load_explicit(&audio->clock_bits, memory_order_relaxed);
    memcpy(clock, &bits, sizeof bits);
}

// Drive the exact native callback and ring using a caller-supplied fixture.
int32_t bruit_device_fixture(bool capture) {
    Audio *audio = allocate_ring(4, 2, capture);
    if (!audio) return 1;
    float input[] = {1, -1, 2, -2, 3, -3, 4, -4, 5, -5};
    float output[10] = {0};
    PaStreamCallbackTimeInfo time = {.inputBufferAdcTime = 1.0, .outputBufferDacTime = 2.0};
    if (capture) {
        transfer(input, NULL, 5, &time, paInputOverflow, audio);
        if (ring_read(audio, output, 5) != 4) { free_ring(audio); return 2; }
    } else {
        if (ring_write(audio, input, 5) != 4) { free_ring(audio); return 2; }
        transfer(NULL, output, 5, &time, paOutputUnderflow, audio);
    }
    bool ok = atomic_load(&audio->frames) == 5 && atomic_load(&audio->lost_frames) == 1 &&
              atomic_load(&audio->host_xruns) == 1 &&
              memcmp(input, output, 8 * sizeof(float)) == 0 && output[8] == 0 && output[9] == 0;
    time.inputBufferAdcTime += 1.0;
    time.outputBufferDacTime += 1.0;
    // Move both cursor positions through the end of the ring a second time.
    if (capture) {
        transfer(input + 2, NULL, 1, &time, 0, audio);
        ok = ok && ring_read(audio, output, 1) == 1;
    } else {
        ok = ok && ring_write(audio, input + 2, 1) == 1;
        transfer(NULL, output, 1, &time, 0, audio);
    }
    ok = ok && output[0] == 2 && output[1] == -2;
    free_ring(audio);
    return ok ? 0 : 3;
}
