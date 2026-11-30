/* waveOut on SDL3 audio (Linux port; declarations and semantics: mmsystem.h). The SDL stream asks for samples from its
 * device thread; they are taken from the queue of written headers in order, a header that has been taken completely is
 * marked done and the open's event is set. Nothing queued = silence (the device keeps its clock). */
#define _GNU_SOURCE
#include "mmsystem.h"
#include <SDL3/SDL.h>

struct WaveOut {
    SDL_AudioStream *stream;
    pthread_mutex_t m;
    WAVEHDR *head, *tail;             /* written, not yet completely taken */
    DWORD offset;                     /* bytes of head already taken */
    HANDLE event;
    unsigned frame_bytes;
    volatile uint64_t taken;          /* frames taken since open / reset */
    int paused;
};

static void done(struct WaveOut *w, WAVEHDR *h) { h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE; (void)w; }

static void SDLCALL feed(void *user, SDL_AudioStream *stream, int additional, int total) {
    struct WaveOut *w = user;
    (void)total;
    int signal = 0;
    pthread_mutex_lock(&w->m);
    while (additional > 0 && w->head) {
        WAVEHDR *h = w->head;
        DWORD left = h->dwBufferLength - w->offset;
        DWORD n = left < (DWORD)additional ? left : (DWORD)additional;
        if (n) { SDL_PutAudioStreamData(stream, h->lpData + w->offset, (int)n); w->offset += n; additional -= (int)n; w->taken += n / w->frame_bytes; }
        if (w->offset >= h->dwBufferLength) {
            w->head = h->lpNext; if (!w->head) w->tail = NULL;
            h->lpNext = NULL; w->offset = 0;
            done(w, h); signal = 1;
        }
    }
    pthread_mutex_unlock(&w->m);
    if (signal && w->event) SetEvent(w->event);
}

MMRESULT waveOutOpen(LPHWAVEOUT out, UINT device, const WAVEFORMATEX *fmt, DWORD_PTR callback, DWORD_PTR instance, DWORD flags) {
    (void)device; (void)instance;
    *out = NULL;
    if (!fmt || fmt->wFormatTag != WAVE_FORMAT_PCM || fmt->wBitsPerSample != 16 || !fmt->nChannels) return MMSYSERR_INVALPARAM;
    if (!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) { fprintf(stderr, "win_audio: SDL audio: %s\n", SDL_GetError()); return MMSYSERR_NODRIVER; }
    struct WaveOut *w = calloc(1, sizeof *w);
    pthread_mutex_init(&w->m, NULL);
    w->event = (flags & CALLBACK_EVENT) == CALLBACK_EVENT ? (HANDLE)callback : NULL;
    w->frame_bytes = 2u * fmt->nChannels;
    SDL_AudioSpec spec = { SDL_AUDIO_S16LE, fmt->nChannels, (int)fmt->nSamplesPerSec };
    w->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, w);
    if (!w->stream) { fprintf(stderr, "win_audio: no playback device: %s\n", SDL_GetError()); pthread_mutex_destroy(&w->m); free(w); return MMSYSERR_NODRIVER; }
    w->paused = 1;                                    /* SDL opens the device paused; waveOut plays at once unless paused */
    SDL_ResumeAudioStreamDevice(w->stream); w->paused = 0;
    *out = w;
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutClose(HWAVEOUT w) {
    if (!w) return MMSYSERR_INVALHANDLE;
    SDL_DestroyAudioStream(w->stream);                /* stops the callback first */
    pthread_mutex_destroy(&w->m);
    free(w);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutPrepareHeader(HWAVEOUT w, LPWAVEHDR h, UINT size) { (void)w; (void)size; h->dwFlags = (h->dwFlags & ~WHDR_DONE) | WHDR_PREPARED; return MMSYSERR_NOERROR; }
MMRESULT waveOutUnprepareHeader(HWAVEOUT w, LPWAVEHDR h, UINT size) { (void)w; (void)size; h->dwFlags &= ~WHDR_PREPARED; return MMSYSERR_NOERROR; }
MMRESULT waveOutWrite(HWAVEOUT w, LPWAVEHDR h, UINT size) {
    (void)size;
    if (!w) return MMSYSERR_INVALHANDLE;
    if (!(h->dwFlags & WHDR_PREPARED)) return WAVERR_UNPREPARED;
    h->dwFlags = (h->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    h->lpNext = NULL;
    pthread_mutex_lock(&w->m);
    if (w->tail) w->tail->lpNext = h; else w->head = h;
    w->tail = h;
    pthread_mutex_unlock(&w->m);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutPause(HWAVEOUT w) { if (!w) return MMSYSERR_INVALHANDLE; SDL_PauseAudioStreamDevice(w->stream); w->paused = 1; return MMSYSERR_NOERROR; }
MMRESULT waveOutRestart(HWAVEOUT w) { if (!w) return MMSYSERR_INVALHANDLE; SDL_ResumeAudioStreamDevice(w->stream); w->paused = 0; return MMSYSERR_NOERROR; }
MMRESULT waveOutReset(HWAVEOUT w) {
    if (!w) return MMSYSERR_INVALHANDLE;
    pthread_mutex_lock(&w->m);
    for (WAVEHDR *h = w->head, *n; h; h = n) { n = h->lpNext; h->lpNext = NULL; done(w, h); }
    w->head = w->tail = NULL; w->offset = 0; w->taken = 0;
    pthread_mutex_unlock(&w->m);
    SDL_ClearAudioStream(w->stream);
    if (w->event) SetEvent(w->event);
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutGetPosition(HWAVEOUT w, LPMMTIME t, UINT size) {
    (void)size;
    if (!w) return MMSYSERR_INVALHANDLE;
    uint64_t f = w->taken, queued = (uint64_t)SDL_GetAudioStreamQueued(w->stream) / w->frame_bytes;
    f = f > queued ? f - queued : 0;                  /* what the stream has handed on to the device */
    if (t->wType == TIME_BYTES) t->u.cb = (DWORD)(f * w->frame_bytes);
    else { t->wType = TIME_SAMPLES; t->u.sample = (DWORD)f; }
    return MMSYSERR_NOERROR;
}
MMRESULT waveOutSetVolume(HWAVEOUT w, DWORD volume) {
    if (!w) return MMSYSERR_INVALHANDLE;
    float l = (float)(volume & 0xffff) / 65535.0f, r = (float)(volume >> 16) / 65535.0f;
    SDL_SetAudioStreamGain(w->stream, l > r ? l : r);
    return MMSYSERR_NOERROR;
}
