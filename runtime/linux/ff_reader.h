/* Linux port: the part of Media Foundation's source reader nnmovie_mf.c uses, on FFmpeg (ff_reader.c).
 * A reader demuxes a file held in memory and decodes the tracks that are selected: video to tightly packed NV12
 * (w x h luma rows, then (h + 1) / 2 rows of w interleaved chroma bytes), audio to interleaved 16-bit PCM at the
 * track's own rate and channel count. Samples come out per track in decode order, with their time in 100 ns. */
#ifndef SSBU_FF_READER_H
#define SSBU_FF_READER_H
#include <stdint.h>
#include <stddef.h>

typedef struct FfReader FfReader;
typedef struct FfSample { uint8_t *data; size_t len; } FfSample;
typedef struct {
    int kind;                         /* 0 video, 1 audio, 2 other */
    char mime[48];
    int w, h, rate, ch;
    double fps;
} FfTrackInfo;

FfReader *ffr_open(const uint8_t *data, size_t size, const char *name, char *err, size_t errn);
void ffr_close(FfReader *r);
int ffr_track_count(const FfReader *r);
void ffr_track_info(const FfReader *r, int i, FfTrackInfo *out);
int64_t ffr_duration_us(const FfReader *r);
int ffr_select(FfReader *r, int i, int on);                                   /* 0 = ok; on: opens the track's decoder */
/* next decoded sample of track i: 0 = *out set; 1 = end of the track; -1 = error */
int ffr_read(FfReader *r, int i, FfSample **out, int64_t *time100ns);
int ffr_seek(FfReader *r, int64_t time100ns);                                 /* 0 = ok; decoders flushed */
void ffr_sample_free(FfSample *s);
#endif
