#include "Decoder.hpp"
extern "C" {
#include "mpi_dec_my.h"
}

Decoder::Decoder() {
    dec = (DecoderCtx*)malloc(sizeof(DecoderCtx));
    if (decoder_init(dec) != MPP_OK) {
        mpp_log("init failed\n");
        return;
    }
    mpp_log("mpp ininit finish");

    audio_dec = (pcm_player_t*)malloc(sizeof(pcm_player_t));
    if (pcm_player_init(audio_dec) != 0) {
        return;
    }

    input_dev = (InputState*)malloc(sizeof(InputState));
    if (input_init(input_dev) != 0) {
        return;
    }
}

Decoder::~Decoder() {
    pthread_join(dec->thd, NULL);
    printf("decode join finish\n");

    decoder_deinit(dec);
}

void Decoder::setQueue(VideoReceiveQueue* videoQueue, AudioQueue* audioQueue){
    pthread_mutex_init(&videoQueue->mutex, NULL);
    pthread_cond_init(&videoQueue->cond, NULL);
    pthread_mutex_init(&audioQueue->mutex, NULL);
    pthread_cond_init(&audioQueue->cond, NULL);

    videoQueue->need_reset_decoder = false;
    videoQueue->need_reset_decoder = false;
    videoQueue->reset_mutex = PTHREAD_MUTEX_INITIALIZER;
    videoQueue->reset_cond = PTHREAD_COND_INITIALIZER;

    dec->loop.videoReceiveQueue = videoQueue;
    audio_dec->audioQueue = audioQueue;
}

void Decoder::run() {
    int ret = MPP_OK;
    ret = pthread_create(&dec->thd, &dec->attr, thread_decode, dec);  // 创建新线程执行 thread_decode 函数
    if (ret) {
        mpp_err("failed to create thread for input ret %d\n", ret);
    }

    ret = pthread_create(&audio_tid, NULL, audio_thread, audio_dec);  // 创建新线程执行 thread_decode 函数
    if (ret) {
        mpp_err("failed to create thread for input ret %d\n", ret);
    }

    return;
}

void Decoder::input_read() {
    // mouse_input_event(input_dev);
    // touch_input_event(input_dev);
    input_stream(input_dev);
}