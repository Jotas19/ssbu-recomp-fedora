/* Linux port: the waveOut subset nnaudio.c uses, over an SDL3 audio stream (win_audio.c; SDL plays through PipeWire,
 * PulseAudio or ALSA, whichever the session has). Semantics kept from Win32: headers are played in the order written,
 * a header gets WHDR_DONE once its last sample has been taken by the device and the CALLBACK_EVENT event is set; Pause /
 * Restart / Reset / GetPosition (TIME_SAMPLES = frames taken since open or the last Reset). */
#ifndef SSBU_LINUX_MMSYSTEM_H
#define SSBU_LINUX_MMSYSTEM_H
#include "windows.h"
typedef struct WaveOut *HWAVEOUT;
typedef HWAVEOUT *LPHWAVEOUT;
typedef struct wavehdr_tag {
    LPSTR lpData;
    DWORD dwBufferLength, dwBytesRecorded;
    DWORD_PTR dwUser;
    volatile DWORD dwFlags;
    DWORD dwLoops;
    struct wavehdr_tag *lpNext;
    DWORD_PTR reserved;
} WAVEHDR, *LPWAVEHDR;
typedef struct { WORD wFormatTag, nChannels; DWORD nSamplesPerSec, nAvgBytesPerSec; WORD nBlockAlign, wBitsPerSample, cbSize; } WAVEFORMATEX;
typedef struct { UINT wType; union { DWORD ms, sample, cb, ticks; } u; } MMTIME, *LPMMTIME;
#define WAVE_FORMAT_PCM 1
#define WAVE_MAPPER ((UINT)-1)
#define CALLBACK_NULL 0x00000000u
#define CALLBACK_EVENT 0x00050000u
#define WHDR_DONE 0x1u
#define WHDR_PREPARED 0x2u
#define WHDR_INQUEUE 0x10u
#define MMSYSERR_NOERROR 0
#define MMSYSERR_ERROR 1
#define MMSYSERR_BADDEVICEID 2
#define MMSYSERR_INVALHANDLE 5
#define MMSYSERR_NODRIVER 6
#define MMSYSERR_INVALPARAM 11
#define WAVERR_UNPREPARED 34
#define TIME_MS 0x1u
#define TIME_SAMPLES 0x2u
#define TIME_BYTES 0x4u
MMRESULT waveOutOpen(LPHWAVEOUT out, UINT device, const WAVEFORMATEX *fmt, DWORD_PTR callback, DWORD_PTR instance, DWORD flags);
MMRESULT waveOutClose(HWAVEOUT w);
MMRESULT waveOutPrepareHeader(HWAVEOUT w, LPWAVEHDR h, UINT size);
MMRESULT waveOutUnprepareHeader(HWAVEOUT w, LPWAVEHDR h, UINT size);
MMRESULT waveOutWrite(HWAVEOUT w, LPWAVEHDR h, UINT size);
MMRESULT waveOutPause(HWAVEOUT w);
MMRESULT waveOutRestart(HWAVEOUT w);
MMRESULT waveOutReset(HWAVEOUT w);
MMRESULT waveOutGetPosition(HWAVEOUT w, LPMMTIME t, UINT size);
MMRESULT waveOutSetVolume(HWAVEOUT w, DWORD volume);
#endif
