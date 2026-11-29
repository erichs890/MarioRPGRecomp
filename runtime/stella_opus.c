/* stella_opus.c — decodificador Opus sobre a libavcodec do FFmpeg (arquivo próprio do stella-recomp, GPL-3.0).
 *
 * Por que existe. A música do Super Mario RPG é Opus: o CRI Atom entrega os pacotes a
 * nn::codec::HardwareOpusMultiStreamDecoder (nnaudio.c). O runtime herdado decodifica com a libopus, carregada em
 * tempo de execução (libopus-0.dll); sem essa DLL, a música sai em silêncio (os efeitos, que são de outro formato,
 * tocam). Como o FFmpeg já é dependência do projeto (vídeos), usamos o decodificador Opus dele como reserva: assim a
 * música toca sem instalar mais nada.
 *
 * Como a libavcodec espera Opus: um contexto com "extradata" no formato do cabeçalho OpusHead do Ogg (RFC 7845, 5.1)
 * e depois um pacote por chamada. O OpusHead diz quantos canais, quantos fluxos, quantos deles estéreo e o mapa
 * canal -> fluxo: exatamente os parâmetros de Initialize() do console.
 *
 *     "OpusHead" | versão 1 | canais | pre-skip (u16) | taxa (u32) | ganho (u16) | família do mapa
 *                                                      [ | fluxos | fluxos estéreo | mapa[canais] ]   (família != 0)
 *
 * Família 0 = mono/estéreo num fluxo só; família 255 = mapa livre, sem reordenar canais (a 1 reordenaria para a
 * ordem do Vorbis, que não é a do console). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>

typedef struct { AVCodecContext *cc; AVPacket *pkt; AVFrame *fr; int channels; } StellaOpus;

void stella_opus_close(void *h) {
    StellaOpus *o = h;
    if (!o) return;
    avcodec_free_context(&o->cc);
    av_packet_free(&o->pkt);
    av_frame_free(&o->fr);
    free(o);
}

/* Abre um decodificador. `mapping` tem `channels` bytes (pode ser NULL para mono/estéreo simples). NULL se falhar. */
void *stella_opus_open(int rate, int channels, int streams, int coupled, const uint8_t *mapping) {
    const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_OPUS);
    if (!codec || channels < 1 || channels > 8) return NULL;
    StellaOpus *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    o->channels = channels;
    o->cc = avcodec_alloc_context3(codec);
    o->pkt = av_packet_alloc();
    o->fr = av_frame_alloc();
    int simple = channels <= 2 && streams == 1 && coupled == channels - 1;
    int n = 19 + (simple ? 0 : 2 + channels);
    uint8_t *ex = o->cc ? av_mallocz((size_t)n + AV_INPUT_BUFFER_PADDING_SIZE) : NULL;
    if (!o->cc || !o->pkt || !o->fr || !ex) { av_free(ex); stella_opus_close(o); return NULL; }
    memcpy(ex, "OpusHead", 8);
    ex[8] = 1;
    ex[9] = (uint8_t)channels;
    /* pre-skip 0: o console não descarta amostras iniciais (quem cuida disso é o CRI) */
    ex[12] = (uint8_t)rate; ex[13] = (uint8_t)(rate >> 8); ex[14] = (uint8_t)(rate >> 16); ex[15] = (uint8_t)(rate >> 24);
    ex[18] = simple ? 0 : 255;
    if (!simple) {
        ex[19] = (uint8_t)streams; ex[20] = (uint8_t)coupled;
        for (int i = 0; i < channels; i++) ex[21 + i] = mapping ? mapping[i] : (uint8_t)i;
    }
    o->cc->extradata = ex;
    o->cc->extradata_size = n;
    o->cc->sample_rate = 48000;                    /* o Opus sempre decodifica a 48 kHz; `rate` é só informativo */
    av_channel_layout_default(&o->cc->ch_layout, channels);
    if (avcodec_open2(o->cc, codec, NULL) < 0) { stella_opus_close(o); return NULL; }
    return o;
}

void stella_opus_reset(void *h) { StellaOpus *o = h; if (o) avcodec_flush_buffers(o->cc); }

/* Decodifica um pacote para PCM de 16 bits intercalado. Devolve o número de quadros (amostras por canal), ou < 0. */
int stella_opus_decode(void *h, const uint8_t *data, int len, int16_t *pcm, int max_frames) {
    StellaOpus *o = h;
    if (!o || len <= 0) return -1;
    if (av_new_packet(o->pkt, len) < 0) return -1;         /* cópia: a libavcodec exige bytes de folga depois dos dados */
    memcpy(o->pkt->data, data, (size_t)len);
    int r = avcodec_send_packet(o->cc, o->pkt);
    av_packet_unref(o->pkt);
    if (r < 0) return -1;
    int total = 0;
    while (avcodec_receive_frame(o->cc, o->fr) >= 0) {
        int n = o->fr->nb_samples, ch = o->fr->ch_layout.nb_channels < o->channels ? o->fr->ch_layout.nb_channels : o->channels;
        if (n > max_frames - total) n = max_frames - total;
        for (int i = 0; i < n; i++)
            for (int c = 0; c < o->channels; c++) {
                int16_t v = 0;
                if (c < ch) switch (o->fr->format) {
                    case AV_SAMPLE_FMT_FLTP: case AV_SAMPLE_FMT_FLT: {
                        float f = o->fr->format == AV_SAMPLE_FMT_FLTP ? ((const float *)o->fr->extended_data[c])[i] : ((const float *)o->fr->extended_data[0])[i * ch + c];
                        f *= 32767.0f;
                        v = (int16_t)(f > 32767.0f ? 32767 : f < -32768.0f ? -32768 : f);
                        break; }
                    case AV_SAMPLE_FMT_S16P: v = ((const int16_t *)o->fr->extended_data[c])[i]; break;
                    case AV_SAMPLE_FMT_S16: v = ((const int16_t *)o->fr->extended_data[0])[i * ch + c]; break;
                    default: break;
                }
                pcm[(total + i) * o->channels + c] = v;
            }
        total += n;
        av_frame_unref(o->fr);
    }
    return total;
}
