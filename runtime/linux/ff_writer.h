/* Linux port: H.264 + AAC MP4 writer on FFmpeg for the movie maker (ff_writer.c). All functions return 0 on success. */
#ifndef SSBU_FF_WRITER_H
#define SSBU_FF_WRITER_H
#include <stdint.h>
#include <stddef.h>
typedef struct FfWriter FfWriter;
FfWriter *ffw_open(const char *path, int width, int height, int fps, int video_bit_rate, int has_audio, int rate, int channels, int audio_bit_rate, char *err, size_t errn);
int ffw_video(FfWriter *w, const uint8_t *nv12, int64_t index);      /* NV12, width x height, picture number index (1/fps units) */
int ffw_audio(FfWriter *w, const int16_t *pcm, int64_t frames);      /* interleaved 16-bit, in order */
int ffw_finish(FfWriter *w);                                          /* flushes and writes the MP4 index */
void ffw_free(FfWriter *w);
#endif
