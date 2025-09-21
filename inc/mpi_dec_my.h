#include "rk_mpi.h"
#include "mpp_frame.h"
#include "mpp_mem.h"
#include "mpp_env.h"
#include "mpp_time.h"
#include "mpp_common.h"
#include "mpi_dec_utils.h"

#include <fcntl.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <sys/ioctl.h>
#include <drm_fourcc.h>
#include <string.h>
#include <stdlib.h>

#include "receive_queue.h"

#define MAX_QUEUE_SIZE 32
#define DISPLAYER_WEIGHT 2560
#define DISPLAYER_HEIGHT 1600

typedef struct {
    int drm_fd;
    drmModeRes* resources;
    drmModeConnector* connector;
    drmModeEncoder* encoder;
    uint32_t crtc_id;
    uint32_t nv12_plane_id;
    int crtc_active;
    drmModeModeInfo mode;  // 模式信息
} DrmContext;

typedef struct {
    DrmContext drm;
} DisplayContext;

typedef struct {
    MppCtx          ctx;
    MppApi          *mpi;
    RK_U32          quiet;

    /* end of stream flag when set quit the loop */
    RK_U32          loop_end;

    /* input and output */
    DecBufMgr       buf_mgr;
    MppBufferGroup  frm_grp;
    MppPacket       packet;
    MppFrame        frame;

    RK_S32          frame_count;
    RK_S32          last_checkpoint_frame;

    RK_S64          first_pkt;
    RK_S64          first_frm;

    size_t          max_usage;
    float           frame_rate;
    RK_S64          elapsed_time;
    RK_S64          delay;

    MppDecCfg cfg;
    RK_S64 t_s;
    RK_S32 current_codec;

    VideoReceiveQueue* videoReceiveQueue;

} MpiDecLoopData;

struct DecoderCtx{
    // === 线程控制 ===
    pthread_t thd;
    pthread_attr_t attr;

    // === 主要解码循环上下文 ===
    MpiDecLoopData loop;
    DisplayContext displayctr;
};


MPP_RET decoder_init(struct DecoderCtx *dec);
void drm_init(DrmContext* drm);
void decoder_deinit(struct DecoderCtx *dec);

uint32_t find_nv12_overlay_plane(int drm_fd, uint32_t crtc_mask);
uint32_t create_dummy_rgb_fb(DrmContext* drm, uint32_t width, uint32_t height);
void drm_display_frame(DrmContext* drm, MppFrame frame);

void *thread_decode(void *arg);
int dec_simple(MpiDecLoopData *data, DrmContext* drm);
