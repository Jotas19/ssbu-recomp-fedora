/* Movie demuxing and decoding on FFmpeg for nnmovie_mf.c (Linux port). See ff_reader.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include "ff_reader.h"

#define MAX_TRACKS 8

typedef struct {
    AVCodecContext *dec;
    AVPacket **q;                     /* demuxed packets of this track not yet sent to its decoder (ring of qcap) */
    int qh, qn, qcap;
    int selected, flushed, eos;
    struct SwsContext *sws;
    int sws_w, sws_h, sws_fmt;
    SwrContext *swr;
    FfTrackInfo info;
} Trk;

struct FfReader {
    const uint8_t *data;
    size_t size, pos;
    AVIOContext *io;
    AVFormatContext *fmt;
    int ntracks;
    Trk t[MAX_TRACKS];
    int demux_eof;
    AVFrame *frame;
    AVPacket *pkt;
};

static int io_read(void *opaque, uint8_t *buf, int n) {
    FfReader *r = opaque;
    size_t left = r->size - r->pos;
    if (!left) return AVERROR_EOF;
    if ((size_t)n > left) n = (int)left;
    memcpy(buf, r->data + r->pos, (size_t)n);
    r->pos += (size_t)n;
    return n;
}
static int64_t io_seek(void *opaque, int64_t off, int whence) {
    FfReader *r = opaque;
    if (whence & AVSEEK_SIZE) return (int64_t)r->size;
    int64_t base = (whence & 3) == SEEK_CUR ? (int64_t)r->pos : (whence & 3) == SEEK_END ? (int64_t)r->size : 0;
    int64_t p = base + off;
    if (p < 0 || p > (int64_t)r->size) return -1;
    r->pos = (size_t)p;
    return p;
}

static void queue_clear(Trk *t) {
    while (t->qn) { av_packet_free(&t->q[t->qh]); t->qh = (t->qh + 1) % t->qcap; t->qn--; }
    t->qh = 0;
}
static void queue_push(Trk *t, AVPacket *p) {
    if (t->qn == t->qcap) {
        int cap = t->qcap ? t->qcap * 2 : 256;
        AVPacket **q = malloc((size_t)cap * sizeof *q);
        for (int k = 0; k < t->qn; k++) q[k] = t->q[(t->qh + k) % t->qcap];
        free(t->q); t->q = q; t->qcap = cap; t->qh = 0;
    }
    t->q[(t->qh + t->qn) % t->qcap] = p;
    t->qn++;
}
static AVPacket *queue_pop(Trk *t) {
    AVPacket *p = t->q[t->qh];
    t->qh = (t->qh + 1) % t->qcap; t->qn--;
    return p;
}

static const char *mime_of(const AVCodecParameters *p) {
    switch (p->codec_id) {
    case AV_CODEC_ID_VP9: return "video/x-vnd.on2.vp9";
    case AV_CODEC_ID_VP8: return "video/x-vnd.on2.vp8";
    case AV_CODEC_ID_H264: return "video/avc";
    case AV_CODEC_ID_HEVC: return "video/hevc";
    case AV_CODEC_ID_VORBIS: return "audio/vorbis";
    case AV_CODEC_ID_OPUS: return "audio/opus";
    case AV_CODEC_ID_AAC: return "audio/mp4a-latm";
    case AV_CODEC_ID_MP3: return "audio/mpeg";
    case AV_CODEC_ID_PCM_S16LE: return "audio/raw";
    default: return p->codec_type == AVMEDIA_TYPE_VIDEO ? "video/unknown" : p->codec_type == AVMEDIA_TYPE_AUDIO ? "audio/unknown" : "application/octet-stream";
    }
}

FfReader *ffr_open(const uint8_t *data, size_t size, const char *name, char *err, size_t errn) {
    FfReader *r = calloc(1, sizeof *r);
    const char *why = "";
    r->data = data; r->size = size;
    uint8_t *iobuf = av_malloc(65536);
    r->io = avio_alloc_context(iobuf, 65536, 0, r, io_read, NULL, io_seek);
    r->fmt = avformat_alloc_context();
    r->fmt->pb = r->io;
    r->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&r->fmt, name, NULL, NULL) < 0) { why = "not a container FFmpeg reads"; r->fmt = NULL; goto fail; }
    if (avformat_find_stream_info(r->fmt, NULL) < 0) { why = "no stream information"; goto fail; }
    r->ntracks = (int)r->fmt->nb_streams < MAX_TRACKS ? (int)r->fmt->nb_streams : MAX_TRACKS;
    for (int i = 0; i < r->ntracks; i++) {
        AVStream *st = r->fmt->streams[i];
        const AVCodecParameters *p = st->codecpar;
        FfTrackInfo *ti = &r->t[i].info;
        ti->kind = p->codec_type == AVMEDIA_TYPE_VIDEO ? 0 : p->codec_type == AVMEDIA_TYPE_AUDIO ? 1 : 2;
        snprintf(ti->mime, sizeof ti->mime, "%s", mime_of(p));
        ti->w = p->width; ti->h = p->height;
        ti->rate = p->sample_rate; ti->ch = p->ch_layout.nb_channels;
        AVRational fr = st->avg_frame_rate.num ? st->avg_frame_rate : st->r_frame_rate;
        ti->fps = fr.den ? av_q2d(fr) : 0.0;
        st->discard = AVDISCARD_ALL;                      /* the game selects what it decodes */
    }
    r->frame = av_frame_alloc();
    r->pkt = av_packet_alloc();
    return r;
fail:
    if (err) snprintf(err, errn, "%s", why);
    ffr_close(r);
    return NULL;
}

void ffr_close(FfReader *r) {
    if (!r) return;
    for (int i = 0; i < MAX_TRACKS; i++) {
        queue_clear(&r->t[i]);
        free(r->t[i].q);
        avcodec_free_context(&r->t[i].dec);
        sws_freeContext(r->t[i].sws);
        swr_free(&r->t[i].swr);
    }
    if (r->fmt) avformat_close_input(&r->fmt);
    if (r->io) { av_freep(&r->io->buffer); avio_context_free(&r->io); }
    av_frame_free(&r->frame);
    av_packet_free(&r->pkt);
    free(r);
}
int ffr_track_count(const FfReader *r) { return r->ntracks; }
void ffr_track_info(const FfReader *r, int i, FfTrackInfo *out) { *out = r->t[i].info; }
int64_t ffr_duration_us(const FfReader *r) { return r->fmt && r->fmt->duration > 0 ? r->fmt->duration * 1000000 / AV_TIME_BASE : 0; }

int ffr_select(FfReader *r, int i, int on) {
    if (i < 0 || i >= r->ntracks) return -1;
    Trk *t = &r->t[i];
    AVStream *st = r->fmt->streams[i];
    queue_clear(t);
    t->eos = t->flushed = 0;
    if (!on) { avcodec_free_context(&t->dec); t->selected = 0; st->discard = AVDISCARD_ALL; return 0; }
    if (t->info.kind == 2) { t->selected = 1; st->discard = AVDISCARD_DEFAULT; return 0; }
    if (!t->dec) {
        const AVCodec *c = avcodec_find_decoder(st->codecpar->codec_id);
        if (!c) return -1;
        t->dec = avcodec_alloc_context3(c);
        avcodec_parameters_to_context(t->dec, st->codecpar);
        t->dec->pkt_timebase = st->time_base;
        if (t->info.kind == 0) { t->dec->thread_count = 0; t->dec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE; }
        if (avcodec_open2(t->dec, c, NULL) < 0) { avcodec_free_context(&t->dec); return -1; }
    }
    t->selected = 1;
    st->discard = AVDISCARD_DEFAULT;
    return 0;
}

/* demuxes one packet into the queue of its (selected) track; 0 = a packet was read, 1 = end of the file */
static int demux_one(FfReader *r) {
    if (r->demux_eof) return 1;
    int e = av_read_frame(r->fmt, r->pkt);
    if (e < 0) { r->demux_eof = 1; return 1; }
    int s = r->pkt->stream_index;
    if (s >= 0 && s < r->ntracks && r->t[s].selected && r->t[s].dec) queue_push(&r->t[s], av_packet_clone(r->pkt));
    av_packet_unref(r->pkt);
    return 0;
}

static FfSample *convert_video(Trk *t, const AVFrame *f) {
    int w = f->width, h = f->height;
    if (w <= 0 || h <= 0) return NULL;
    if (!t->sws || t->sws_w != w || t->sws_h != h || t->sws_fmt != f->format) {
        sws_freeContext(t->sws);
        t->sws = sws_getContext(w, h, (enum AVPixelFormat)f->format, w, h, AV_PIX_FMT_NV12, SWS_POINT, NULL, NULL, NULL);
        t->sws_w = w; t->sws_h = h; t->sws_fmt = f->format;
        if (!t->sws) return NULL;
    }
    t->info.w = w; t->info.h = h;
    size_t ysize = (size_t)w * h, uvrows = (size_t)(h + 1) / 2;
    FfSample *s = malloc(sizeof *s);
    s->len = ysize + (size_t)w * uvrows;
    s->data = malloc(s->len + 64);
    uint8_t *dst[4] = {s->data, s->data + ysize, NULL, NULL};
    int stride[4] = {w, w, 0, 0};
    sws_scale(t->sws, (const uint8_t *const *)f->data, f->linesize, 0, h, dst, stride);
    return s;
}
static FfSample *convert_audio(Trk *t, const AVFrame *f) {
    int ch = f->ch_layout.nb_channels;
    if (ch <= 0 || f->nb_samples <= 0) return NULL;
    if (!t->swr) {
        if (swr_alloc_set_opts2(&t->swr, &f->ch_layout, AV_SAMPLE_FMT_S16, f->sample_rate, &f->ch_layout, (enum AVSampleFormat)f->format, f->sample_rate, 0, NULL) < 0 || swr_init(t->swr) < 0) { swr_free(&t->swr); return NULL; }
        t->info.rate = f->sample_rate; t->info.ch = ch;
    }
    FfSample *s = malloc(sizeof *s);
    s->data = malloc((size_t)f->nb_samples * ch * 2 + 64);
    uint8_t *out[1] = {s->data};
    int n = swr_convert(t->swr, out, f->nb_samples, (const uint8_t **)f->extended_data, f->nb_samples);
    s->len = n > 0 ? (size_t)n * ch * 2 : 0;
    return s;
}

int ffr_read(FfReader *r, int i, FfSample **out, int64_t *time100ns) {
    *out = NULL;
    if (i < 0 || i >= r->ntracks) return -1;
    Trk *t = &r->t[i];
    if (!t->selected || !t->dec) return 1;
    if (t->eos) return 1;
    AVStream *st = r->fmt->streams[i];
    for (int guard = 0; guard < 100000; guard++) {
        int e = avcodec_receive_frame(t->dec, r->frame);
        if (e == 0) {
            int64_t pts = r->frame->best_effort_timestamp != AV_NOPTS_VALUE ? r->frame->best_effort_timestamp : r->frame->pts;
            *time100ns = pts == AV_NOPTS_VALUE ? 0 : av_rescale_q(pts, st->time_base, (AVRational){1, 10000000});
            FfSample *s = t->info.kind == 0 ? convert_video(t, r->frame) : convert_audio(t, r->frame);
            av_frame_unref(r->frame);
            if (!s) continue;
            *out = s;
            return 0;
        }
        if (e == AVERROR_EOF) { t->eos = 1; return 1; }
        if (e != AVERROR(EAGAIN)) return -1;
        /* the decoder wants input */
        while (!t->qn && !r->demux_eof) demux_one(r);
        if (t->qn) {
            AVPacket *p = queue_pop(t);
            e = avcodec_send_packet(t->dec, p);
            av_packet_free(&p);
            if (e < 0 && e != AVERROR(EAGAIN) && e != AVERROR_INVALIDDATA) return -1;
        } else if (!t->flushed) { avcodec_send_packet(t->dec, NULL); t->flushed = 1; }
        else { t->eos = 1; return 1; }
    }
    return -1;
}

int ffr_seek(FfReader *r, int64_t time100ns) {
    int64_t ts = av_rescale_q(time100ns, (AVRational){1, 10000000}, AV_TIME_BASE_Q);
    int e = av_seek_frame(r->fmt, -1, ts, AVSEEK_FLAG_BACKWARD);
    r->demux_eof = 0;
    for (int i = 0; i < r->ntracks; i++) {
        Trk *t = &r->t[i];
        queue_clear(t);
        if (t->dec) avcodec_flush_buffers(t->dec);
        t->eos = t->flushed = 0;
    }
    return e < 0 ? -1 : 0;
}

void ffr_sample_free(FfSample *s) { if (s) { free(s->data); free(s); } }
