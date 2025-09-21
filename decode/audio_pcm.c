#include "audio_pcm.h"
// typedef struct pcm_player_t pcm_player_t;


////////////////////////////////////////////////////////////////////////////////////////

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <alsa/asoundlib.h>
#include <opus/opus.h>
#include <pthread.h>
#include <unistd.h>

// ================= WAV 文件写入 =================
// 参考：https://web.archive.org/web/20220331084710/https://www.topherlee.com/software/pcm-tut-wavformat.html
//      https://blog.csdn.net/weixin_44121522/article/details/120307492

static FILE* wav_out = NULL;
static uint64_t wav_data_bytes = 0;   // 已写入的 PCM 字节数（64-bit）
static uint64_t wav_sample_count = 0; // 已写入的 PCM 帧数（每帧 = 所有通道的一个样本）
static int wav_sample_rate = 48000;
static int wav_channels = 2;
static int wav_update_interval_seconds = 1; // 每秒更新一次 header
static uint64_t wav_samples_since_update = 0;

static void write_le_u16(FILE* f, uint16_t v) {
    uint8_t b[2];
    b[0] = v & 0xff;
    b[1] = (v >> 8) & 0xff;
    fwrite(b, 1, 2, f);
}
static void write_le_u32(FILE* f, uint32_t v) {
    uint8_t b[4];
    b[0] = v & 0xff;
    b[1] = (v >> 8) & 0xff;
    b[2] = (v >> 16) & 0xff;
    b[3] = (v >> 24) & 0xff;
    fwrite(b, 1, 4, f);
}

// 初始化 WAV（写占位 header）
void init_wav_file(const char* filename, int sample_rate, int channels) {
    wav_out = fopen(filename, "wb+"); // 可读写，便于回写 header
    if (!wav_out) {
        perror("fopen wav");
        exit(1);
    }
    wav_sample_rate = sample_rate;
    wav_channels = channels;
    wav_data_bytes = 0;
    wav_sample_count = 0;
    wav_samples_since_update = 0;

    // 写 WAV header（占位）
    // "RIFF"
    fwrite("RIFF", 1, 4, wav_out);
    write_le_u32(wav_out, 0); // riff size placeholder
    fwrite("WAVE", 1, 4, wav_out);

    // fmt chunk
    fwrite("fmt ", 1, 4, wav_out);
    write_le_u32(wav_out, 16);          // subchunk1 size
    write_le_u16(wav_out, 1);           // PCM format
    write_le_u16(wav_out, (uint16_t)channels);
    write_le_u32(wav_out, (uint32_t)sample_rate);
    write_le_u32(wav_out, (uint32_t)(sample_rate * channels * 2)); // byte rate
    write_le_u16(wav_out, (uint16_t)(channels * 2));               // block align
    write_le_u16(wav_out, 16);                                    // bits per sample

    // data chunk header
    fwrite("data", 1, 4, wav_out);
    write_le_u32(wav_out, 0); // data size placeholder

    fflush(wav_out);
    // optionally fsync(fileno(wav_out));
}

// 更新 WAV 头（回填 riff/data size），供运行时周期性调用
void update_wav_header() {
    if (!wav_out) return;

    uint32_t data_size32 = (wav_data_bytes > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (uint32_t)wav_data_bytes;
    uint32_t riff_size = 36 + data_size32;

    // 回写 riff size
    if (fseek(wav_out, 4, SEEK_SET) == 0) {
        write_le_u32(wav_out, riff_size);
    }
    // 回写 data size
    if (fseek(wav_out, 40, SEEK_SET) == 0) {
        write_le_u32(wav_out, data_size32);
    }

    fflush(wav_out);
    // optionally fsync(fileno(wav_out));
    // 恢复文件指针到末尾，继续写数据
    fseek(wav_out, 0, SEEK_END);
    wav_samples_since_update = 0;
}

// 写一帧 PCM（float -> int16），并周期性更新 header
void write_wav_frame(const float* pcm, int frames, int channels) {
    if (!wav_out) return;
    if (frames <= 0) return;

    size_t samples = (size_t)frames * (size_t)channels;
    // 为了效率，可以重用缓冲区；这里为了简单用 malloc/free
    int16_t* buf16 = (int16_t*)malloc(samples * sizeof(int16_t));
    if (!buf16) return;

    for (size_t i = 0; i < samples; ++i) {
        float s = pcm[i];
        if (s > 1.0f) s = 1.0f;
        else if (s < -1.0f) s = -1.0f;
        int32_t tmp = (int32_t) (s * 32767.0f + (s >= 0 ? 0.5f : -0.5f)); // 四舍五入
        if (tmp > 32767) tmp = 32767;
        if (tmp < -32768) tmp = -32768;
        buf16[i] = (int16_t)tmp;
    }

    size_t written = fwrite(buf16, sizeof(int16_t), samples, wav_out);
    if (written != samples) {
        // 写入异常，可记录错误
        perror("fwrite wav");
    }
    free(buf16);

    wav_data_bytes += written * sizeof(int16_t);
    wav_sample_count += frames;
    wav_samples_since_update += frames;

    // 每隔约 wav_update_interval_seconds 秒更新一次 header，
    // 以便在录制过程中播放器能识别时长。
    if (wav_samples_since_update >= (uint64_t)wav_sample_rate * (uint64_t)wav_update_interval_seconds) {
        update_wav_header();
    }
}

// 关闭并最终回写 header
void close_wav_file() {
    if (!wav_out) return;

    // 最终回写 header（注意超 4GB 的情况：需要 RF64，未实现）
    update_wav_header();

    fclose(wav_out);
    wav_out = NULL;
    wav_data_bytes = 0;
    wav_sample_count = 0;
    wav_samples_since_update = 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////////




// 初始化 ALSA 播放器
int pcm_player_init(pcm_player_t *player)
{
    printf("init start\n");

    int err;
    snd_pcm_hw_params_t *params;
    player->frames = 960;  // 每次写入 960 pcm帧
    player->channels = 2;
    player->sample_rate = 48000;
    // player->format = SND_PCM_FORMAT_S16_LE;
    player->format = SND_PCM_FORMAT_FLOAT_LE;

    player->audioDecoder = opus_decoder_create(player->sample_rate, 2, &err);
    if (err != OPUS_OK) {
        fprintf(stderr, "Failed to create Opus decoder: %s\n", opus_strerror(err));
        return -1;
    }

    if ((err = snd_pcm_open(&player->pcm_handle, PCM_DEVICE, SND_PCM_STREAM_PLAYBACK, 0)) < 0) {
        fprintf(stderr, "ALSA: Cannot open audio device %s (%s)\n", PCM_DEVICE, snd_strerror(err));
        return -1;
    }

    snd_pcm_hw_params_malloc(&params);
    snd_pcm_hw_params_any(player->pcm_handle, params);
    snd_pcm_hw_params_set_access(player->pcm_handle, params, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(player->pcm_handle, params, player->format);
    snd_pcm_hw_params_set_channels(player->pcm_handle, params, player->channels);
    snd_pcm_hw_params_set_rate(player->pcm_handle, params, player->sample_rate, 0);

    snd_pcm_hw_params_set_period_size(player->pcm_handle, params, player->frames, 0);
    snd_pcm_hw_params_set_buffer_size(player->pcm_handle, params, player->frames * 2); // 缓冲 4 帧

    if ((err = snd_pcm_hw_params(player->pcm_handle, params)) < 0) {
        fprintf(stderr, "Unable to set HW parameters: %s\n", snd_strerror(err));
        snd_pcm_hw_params_free(params);
        return -1;
    }
    snd_pcm_hw_params_free(params);
    printf("init finish\n");
    return 0;
}

void pcm_player_deinit(pcm_player_t *player)
{
    opus_decoder_destroy(player->audioDecoder);

    snd_pcm_drain(player->pcm_handle);
    snd_pcm_close(player->pcm_handle);
}


void *audio_thread(void* arg) {
    uint8_t *buf = malloc(OPUS_PACKET_SIZE);
    // int16_t pcm[MAX_PCM_SIZE];
    float pcm[MAX_PCM_SIZE];
    pcm_player_t* audio_dec = (pcm_player_t*)arg;
    int frameSize;
    static int audio_frame_count = 0;



    // 打开 WAV 文件保存解码结果
    init_wav_file("output.wav", 48000, audio_dec->channels);



    while (audio_dec->audioQueue->count < 3) {
        usleep(1000);
    }

    while(1){
        size_t size = 0;
        if (audioQueue_pop(audio_dec->audioQueue, buf, &size) == 0 && size > 0) {
            // 有正常数据，解码
            frameSize = opus_decode_float(
                audio_dec->audioDecoder,
                buf,
                size,
                pcm,
                MAX_PCM_SIZE / audio_dec->channels,
                0
            );
        } else {
            // 没有数据，走 PLC（丢包隐藏）
            frameSize = opus_decode_float(
                audio_dec->audioDecoder,
                NULL, 0,  // 输入 NULL 表示丢包
                pcm,
                audio_dec->frames,
                0
            );
            printf("[Receiver] add null AudioFrame, audioQueue count %d\n", audio_dec->audioQueue->count);
        }

        // int frameSize = opus_decode(
        //     audio_dec->audioDecoder,
        //     buf,
        //     size,
        //     pcm,
        //     MAX_PCM_SIZE / audio_dec->channels,  // 每通道最大采样数（单位是 sample，不是字节）
        //     0  // 不使用FEC
        // );

        if (frameSize < 0) {
            fprintf(stderr, "Opus decode error: %s\n", opus_strerror(frameSize));
        } 
        // 计算总帧数：frameSize 是每通道采样数，双通道时一帧样本大小是 4 字节（2字节 × 2通道）
        int channels = audio_dec->channels;
        int bytes_per_sample = 2; // 16bit PCM = 2字节
        int total_frames = frameSize; // ALSA 用 frame 数单位（每帧 = 所有通道的一个样本）
        int total_bytes = total_frames * channels * bytes_per_sample;

        
        // if (++audio_frame_count % 10 == 0) { // 每20帧打印一次
        //     int print_frames = frameSize < 10 ? frameSize : 10;  // 只打印前 10 帧
        //     printf("Decoded PCM samples (first %d frames):\n", print_frames);
        //     for (int i = 0; i < print_frames; i++) {
        //         printf("Frame %2d: ", i);
        //         for (int ch = 0; ch < channels; ch++) {
        //             printf("% .3f ", pcm[i*channels + ch]);
        //         }
        //         printf("\n");
        //     }
        // }

        if (++audio_frame_count % 100 == 0) { // 每20帧打印一次
            printf("audioQueue count %d, Decoded %ld bytes-> %d bytes of PCM (%d frames)\n", audio_dec->audioQueue->count, 
                size, total_bytes, total_frames);
        }
        

        // ===== 保存到 WAV 文件 =====
        write_wav_frame(pcm, total_frames, channels);


        int err = snd_pcm_writei(audio_dec->pcm_handle, pcm, total_frames);
        if (err == -EPIPE) {
            fprintf(stderr, "ALSA underrun occurred, recovering...\n");
            snd_pcm_prepare(audio_dec->pcm_handle);
        } else if (err < 0) {
            fprintf(stderr, "ALSA write error: %s\n", snd_strerror(err));
        }
    }
    free(buf); // 使用零拷贝就不需要释放malloc分配的内存了
    // 退出时关闭文件
    close_wav_file();
    return NULL;
}
