#include <iostream>
extern "C" {
#include "receive_queue.h"
#include "audio_pcm.h"
#include "input_stream.h"
}

typedef struct DecoderCtx DecoderCtx;

class Decoder {
public:
    Decoder();
    ~Decoder();
    void setQueue(VideoReceiveQueue* videoQueue, AudioQueue* audioQueue);
    void run();
    void input_read();
    InputState* input_dev;

private:
    pthread_t audio_tid;
    DecoderCtx* dec;
    pcm_player_t* audio_dec;
};
