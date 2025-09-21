#pragma once

#include <pthread.h>   // pthread_mutex_t, pthread_cond_t
#include <stdint.h>    // uint8_t
#include <stddef.h>    // size_t

#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <errno.h>
#include <string.h>
#include "time_debug.h"
#include <stdbool.h>

#define TIME_FORMAT "[%ld.%06ld] "  // 秒.微秒
#define PRINT_TS(name, ts) \
    printf("%s: " TIME_FORMAT "\n", name, ts.tv_sec, ts.tv_nsec / 1000)

#define MAX_VIDEO_FRAME 64
#define MAX_AUDIO_FRAME 32
// #define MAX_PKT_SIZE (1024 * 1024)
#define MAX_VIDEO_SIZE (200 * 1024)
#define MAX_AUDIO_SIZE 1024

// typedef struct {
//     pthread_mutex_t mutex;
//     pthread_cond_t  cond;
//     uint8_t* buffers[MAX_RECEIVE_SIZE];  // 固定大小环形缓冲区
//     size_t sizes[MAX_RECEIVE_SIZE];
//     int head;
//     int tail;
//     int count;
// }ReceiveQueue;

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t  cond;
    uint8_t buffers[MAX_AUDIO_FRAME][MAX_AUDIO_SIZE]; // 固定缓冲区
    size_t sizes[MAX_AUDIO_FRAME];
    int head;
    int tail;
    int count;
}AudioQueue;

typedef struct {
    pthread_mutex_t mutex;
    pthread_cond_t  cond;
    uint8_t buffers[MAX_VIDEO_FRAME][MAX_VIDEO_SIZE]; // 固定缓冲区
    size_t sizes[MAX_VIDEO_FRAME];
    int head;
    int tail;
    int count;
    int should_reset_decoder;
    int wait_new_frame;

    volatile bool need_reset_decoder;
    volatile bool decoder_restarting;
    pthread_mutex_t reset_mutex;
    pthread_cond_t reset_cond;

}VideoReceiveQueue;

void videoQueue_push(VideoReceiveQueue* q, const uint8_t* data, size_t size);
uint8_t* videoQueue_pop(VideoReceiveQueue* q, size_t* out_size);
// int videoQueue_pop(VideoReceiveQueue* q, uint8_t* out_buf, size_t* out_size);
void audioQueue_push(AudioQueue* q, const uint8_t* data, size_t size);
int audioQueue_pop(AudioQueue* q, uint8_t* out_buf, size_t* out_size);

void get_time(struct timespec* ts);
uint64_t time_diff_us(struct timespec* start, struct timespec* end);