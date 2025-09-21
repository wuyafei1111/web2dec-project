#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <alsa/asoundlib.h>
#include <opus/opus.h>
#include "receive_queue.h"

// #define PCM_DEVICE "plughw:rockchiprk809,0" //板子
#define PCM_DEVICE "plughw:rockchiphdmi,0" //显示器
#define MAX_PCM_SIZE (5760 * 2) // 每帧最多能解采样（48kHz，Opus最大帧大小120ms = 5760 samples *2通道）
#define OPUS_PACKET_SIZE 1024

typedef struct{
    snd_pcm_t *pcm_handle;
    snd_pcm_uframes_t frames;
    int channels;
    int sample_rate;
    snd_pcm_format_t format;
    OpusDecoder *audioDecoder;
    AudioQueue *audioQueue;
}pcm_player_t;


int pcm_player_init(pcm_player_t *player);
void pcm_player_deinit(pcm_player_t *player);
void *audio_thread(void* arg);