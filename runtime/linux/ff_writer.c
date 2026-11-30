/* Linux port: the movie maker's encoder (nnalbum.c) on FFmpeg instead of the Media Foundation sink writer: H.264
 * (libx264, else any H.264 encoder FFmpeg has) from NV12 pictures and AAC from 16-bit PCM, in an MP4 file. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>
#include <libswresample/swresample.h>
#include "ff_writer.h"

struct FfWriter {
    AVFormatContext *fmt;
    AVCodecContext *venc, *aenc;
    AVStream *vst, *ast;
    AVFrame *vframe, *aframe;
    AVPacket *pkt;
    SwrContext *swr;
    int width, height, fps, rate, channels;
    int16_t *pcm;                     /* PCM waiting for a whole AAC frame */
    int pcm_n, pcm_cap;
    int64_t audio_pts;
};

static int drain(FfWriter *w, AVCodecContext *enc, AVStream *st) {
    int r;
    while ((r = avcodec_receive_packet(enc, w->pkt)) == 0) {
        av_packet_rescale_ts(w->pkt, enc->time_base, st->time_base);
        w->pkt->stream_index = st->index;
        if (av_interleaved_write_frame(w->fmt, w->pkt) < 0) return -1;
    }
    return r == AVERROR(EAGAIN) || r == AVERROR_EOF ? 0 : -1;
}

void ffw_free(FfWriter *w) {
    if (!w) return;
    avcodec_free_context(&w->venc);
    avcodec_free_context(&w->aenc);
    av_frame_free(&w->vframe);
    av_frame_free(&w->aframe);
    av_packet_free(&w->pkt);
    swr_free(&w->swr);
    if (w->fmt) { if (w->fmt->pb) avio_closep(&w->fmt->pb); avformat_free_context(w->fmt); }
    free(w->pcm);
    free(w);
}

FfWriter *ffw_open(const char *path, int width, int height, int fps, int vbit, int has_audio, int rate, int channels, int abit, char *err, size_t errn) {
    FfWriter *w = calloc(1, sizeof *w);
    const char *why = "";
    w->width = width; w->height = height; w->fps = fps; w->rate = rate; w->channels = channels;
    if (avformat_alloc_output_context2(&w->fmt, NULL, "mp4", path) < 0 || !w->fmt) { why = "no MP4 muxer"; goto fail; }
    const AVCodec *vc = avcodec_find_encoder_by_name("libx264");
    if (!vc) vc = avcodec_find_encoder(AV_CODEC_ID_H264);
    if (!vc) { why = "no H.264 encoder"; goto fail; }
    w->vst = avformat_new_stream(w->fmt, NULL);
    w->venc = avcodec_alloc_context3(vc);
    w->venc->width = width; w->venc->height = height;
    w->venc->time_base = (AVRational){1, fps};
    w->venc->framerate = (AVRational){fps, 1};
    w->venc->pix_fmt = AV_PIX_FMT_NV12;
    if (vc->pix_fmts) {                                   /* libx264 takes NV12; another encoder may want yuv420p */
        int nv12 = 0;
        for (const enum AVPixelFormat *p = vc->pix_fmts; *p != AV_PIX_FMT_NONE; p++) nv12 |= *p == AV_PIX_FMT_NV12;
        if (!nv12) w->venc->pix_fmt = vc->pix_fmts[0];
    }
    w->venc->bit_rate = vbit > 0 ? vbit : 8000000;
    w->venc->gop_size = fps;
    w->venc->color_range = AVCOL_RANGE_MPEG;
    w->venc->colorspace = AVCOL_SPC_BT470BG;
    if (w->fmt->oformat->flags & AVFMT_GLOBALHEADER) w->venc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (!strcmp(vc->name, "libx264")) av_opt_set(w->venc->priv_data, "preset", "veryfast", 0);
    if (avcodec_open2(w->venc, vc, NULL) < 0) { why = "the H.264 encoder does not open"; goto fail; }
    avcodec_parameters_from_context(w->vst->codecpar, w->venc);
    w->vst->time_base = w->venc->time_base;
    w->vframe = av_frame_alloc();
    w->vframe->format = w->venc->pix_fmt; w->vframe->width = width; w->vframe->height = height;
    if (av_frame_get_buffer(w->vframe, 0) < 0) { why = "no picture buffer"; goto fail; }
    if (has_audio) {
        const AVCodec *ac = avcodec_find_encoder(AV_CODEC_ID_AAC);
        if (!ac) { why = "no AAC encoder"; goto fail; }
        w->ast = avformat_new_stream(w->fmt, NULL);
        w->aenc = avcodec_alloc_context3(ac);
        w->aenc->sample_rate = rate;
        av_channel_layout_default(&w->aenc->ch_layout, channels);
        w->aenc->sample_fmt = AV_SAMPLE_FMT_FLTP;
        w->aenc->bit_rate = abit > 0 ? abit : 128000;
        w->aenc->time_base = (AVRational){1, rate};
        if (w->fmt->oformat->flags & AVFMT_GLOBALHEADER) w->aenc->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if (avcodec_open2(w->aenc, ac, NULL) < 0) { why = "the AAC encoder does not open"; goto fail; }
        avcodec_parameters_from_context(w->ast->codecpar, w->aenc);
        w->ast->time_base = w->aenc->time_base;
        w->aframe = av_frame_alloc();
        w->aframe->format = AV_SAMPLE_FMT_FLTP; w->aframe->nb_samples = w->aenc->frame_size ? w->aenc->frame_size : 1024; w->aframe->sample_rate = rate;
        av_channel_layout_copy(&w->aframe->ch_layout, &w->aenc->ch_layout);
        if (av_frame_get_buffer(w->aframe, 0) < 0) { why = "no sound buffer"; goto fail; }
        if (swr_alloc_set_opts2(&w->swr, &w->aenc->ch_layout, AV_SAMPLE_FMT_FLTP, rate, &w->aenc->ch_layout, AV_SAMPLE_FMT_S16, rate, 0, NULL) < 0 || swr_init(w->swr) < 0) { why = "no sample converter"; goto fail; }
    }
    if (avio_open(&w->fmt->pb, path, AVIO_FLAG_WRITE) < 0) { why = "the file cannot be created"; goto fail; }
    if (avformat_write_header(w->fmt, NULL) < 0) { why = "the MP4 header cannot be written"; goto fail; }
    w->pkt = av_packet_alloc();
    return w;
fail:
    if (err) snprintf(err, errn, "%s", why);
    ffw_free(w);
    return NULL;
}

int ffw_video(FfWriter *w, const uint8_t *nv12, int64_t index) {
    if (av_frame_make_writable(w->vframe) < 0) return -1;
    const uint8_t *Y = nv12, *UV = nv12 + (size_t)w->width * w->height;
    AVFrame *f = w->vframe;
    for (int y = 0; y < w->height; y++) memcpy(f->data[0] + (size_t)y * f->linesize[0], Y + (size_t)y * w->width, (size_t)w->width);
    if (f->format == AV_PIX_FMT_NV12)
        for (int y = 0; y < w->height / 2; y++) memcpy(f->data[1] + (size_t)y * f->linesize[1], UV + (size_t)y * w->width, (size_t)w->width);
    else                                                  /* planar 4:2:0 */
        for (int y = 0; y < w->height / 2; y++) for (int x = 0; x < w->width / 2; x++) {
            f->data[1][(size_t)y * f->linesize[1] + x] = UV[(size_t)y * w->width + 2 * x];
            f->data[2][(size_t)y * f->linesize[2] + x] = UV[(size_t)y * w->width + 2 * x + 1];
        }
    f->pts = index;
    if (avcodec_send_frame(w->venc, f) < 0) return -1;
    return drain(w, w->venc, w->vst);
}

static int audio_frame(FfWriter *w, int n) {
    if (av_frame_make_writable(w->aframe) < 0) return -1;
    const uint8_t *in[1] = {(const uint8_t *)w->pcm};
    if (swr_convert(w->swr, w->aframe->data, w->aframe->nb_samples, in, n) < 0) return -1;
    if (n < w->aframe->nb_samples)                        /* the last, short frame: silence after it */
        for (int c = 0; c < w->channels; c++) memset((float *)w->aframe->data[c] + n, 0, (size_t)(w->aframe->nb_samples - n) * sizeof(float));
    w->aframe->pts = w->audio_pts;
    w->audio_pts += w->aframe->nb_samples;
    if (avcodec_send_frame(w->aenc, w->aframe) < 0) return -1;
    return drain(w, w->aenc, w->ast);
}
int ffw_audio(FfWriter *w, const int16_t *pcm, int64_t frames) {
    if (!w->aenc) return 0;
    int fs = w->aframe->nb_samples;
    while (frames > 0) {
        int take = (int)(frames < fs - w->pcm_n ? frames : fs - w->pcm_n);
        if (w->pcm_cap < fs) { w->pcm_cap = fs; w->pcm = realloc(w->pcm, (size_t)fs * w->channels * sizeof(int16_t)); }
        memcpy(w->pcm + (size_t)w->pcm_n * w->channels, pcm, (size_t)take * w->channels * sizeof(int16_t));
        w->pcm_n += take; pcm += (size_t)take * w->channels; frames -= take;
        if (w->pcm_n == fs) { if (audio_frame(w, fs)) return -1; w->pcm_n = 0; }
    }
    return 0;
}

int ffw_finish(FfWriter *w) {
    int bad = 0;
    if (w->aenc && w->pcm_n) bad |= audio_frame(w, w->pcm_n);
    avcodec_send_frame(w->venc, NULL);
    bad |= drain(w, w->venc, w->vst);
    if (w->aenc) { avcodec_send_frame(w->aenc, NULL); bad |= drain(w, w->aenc, w->ast); }
    bad |= av_write_trailer(w->fmt) < 0;
    return bad ? -1 : 0;
}
