#include "receive_queue.h"

void videoQueue_push(VideoReceiveQueue* q, const uint8_t* data, size_t size) {
    if (size > MAX_VIDEO_SIZE) {
        fprintf(stderr, "NALU too large, discarded\n");
        return;
    }
    pthread_mutex_lock(&q->mutex);

    if (q->count == MAX_VIDEO_FRAME) {
        pthread_mutex_lock(&q->reset_mutex);
        // q->head = q->tail = q->count = 0;
        q->need_reset_decoder = true;

        pthread_cond_signal(&q->cond);
        pthread_mutex_unlock(&q->mutex);
        printf("[Queue full]: cleared on new frame start\n");
        pthread_mutex_unlock(&q->reset_mutex);

        // 等待解码线程完成重启
        pthread_mutex_lock(&q->reset_mutex);
        while (q->decoder_restarting) {
            printf("[Queue full]: wait decoder_restarting\n");
            pthread_cond_wait(&q->reset_cond, &q->reset_mutex);
        }
        pthread_mutex_unlock(&q->reset_mutex);
        return;
    }

    // if (q->count == MAX_RECEIVE_SIZE) {
    //     // 队列已满
    //     if (size >= 4 && data[3] == 0x01 && (data[4] & 0x1F) != 7) {
    //         // 如果是新帧，清空队列
    //         q->head = q->tail = q->count = 0;
    //         q->should_reset_decoder = 1;
    //         printf("Queue full, cleared on new frame start\n");
    //     } else {
    //         // 否则丢弃
    //         pthread_mutex_unlock(&q->mutex);
    //         return;
    //     }
    // }

    memcpy(q->buffers[q->tail], data, size);
    q->sizes[q->tail] = size;

    q->tail = (q->tail + 1) % MAX_VIDEO_FRAME;
    q->count++;

    pthread_cond_signal(&q->cond);
    pthread_mutex_unlock(&q->mutex);
}

// int videoQueue_pop(VideoReceiveQueue* q, uint8_t* out_buf, size_t* out_size) {
//     pthread_mutex_lock(&q->mutex);
//     while (q->count == 0)
//         pthread_cond_wait(&q->cond, &q->mutex);

//     uint8_t* src = q->buffers[q->head];
//     *out_size = q->sizes[q->head];
//     memcpy(out_buf, src, *out_size);

//     q->head = (q->head + 1) % MAX_RECEIVE_SIZE;
//     q->count--;

//     pthread_cond_broadcast(&q->cond);
//     pthread_mutex_unlock(&q->mutex);
//     return 0;
// }

uint8_t* videoQueue_pop(VideoReceiveQueue* q, size_t* out_size) {
    pthread_mutex_lock(&q->mutex);
    while (q->count == 0)
        pthread_cond_wait(&q->cond, &q->mutex);

    uint8_t* ptr = q->buffers[q->head];
    *out_size = q->sizes[q->head];

    q->head = (q->head + 1) % MAX_VIDEO_FRAME;
    q->count--;

    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->mutex);
    return ptr;
}


void audioQueue_push(AudioQueue* q, const uint8_t* data, size_t size) {
    if (size > MAX_VIDEO_SIZE) {
        fprintf(stderr, "NALU too large, discarded\n");
        return;
    }
    pthread_mutex_lock(&q->mutex);

    if (q->count == MAX_AUDIO_FRAME) {
        q->head = 0;
        q->tail = 0;
        q->count = 0;
    }

    memcpy(q->buffers[q->tail], data, size);
    q->sizes[q->tail] = size;

    q->tail = (q->tail + 1) % MAX_AUDIO_FRAME;
    q->count++;

    pthread_cond_signal(&q->cond);
    pthread_mutex_unlock(&q->mutex);
}

int audioQueue_pop(AudioQueue* q, uint8_t* out_buf, size_t* out_size) {
    struct timespec ts;
    int timeout_ms = 40;

    pthread_mutex_lock(&q->mutex);
    // while (q->count == 0)
    //     pthread_cond_wait(&q->cond, &q->mutex);

    // 获取当前时间
    clock_gettime(CLOCK_REALTIME, &ts);
    // 加上超时时间返回
    ts.tv_nsec += (timeout_ms % 1000) * 1000000;
    if (ts.tv_nsec >= 1000000000) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000;
    }
    while (q->count == 0) {
        int ret = pthread_cond_timedwait(&q->cond, &q->mutex, &ts);
        if (ret == ETIMEDOUT) {
            // 超时，没有数据
            pthread_mutex_unlock(&q->mutex);
            return -1;
        }
    }

    uint8_t* src = q->buffers[q->head];
    *out_size = q->sizes[q->head];
    memcpy(out_buf, src, *out_size);

    q->head = (q->head + 1) % MAX_AUDIO_FRAME;
    q->count--;

    pthread_cond_broadcast(&q->cond);
    pthread_mutex_unlock(&q->mutex);
    return 0;
}

// 获取当前时间
void get_time(struct timespec* ts) {
    clock_gettime(CLOCK_MONOTONIC, ts); // 不受系统时间跳变影响
}

// 计算两个时间差（单位：微秒）
uint64_t time_diff_us(struct timespec* start, struct timespec* end) {
    return (end->tv_sec - start->tv_sec) * 1000000 +
           (end->tv_nsec - start->tv_nsec) / 1000;
}
