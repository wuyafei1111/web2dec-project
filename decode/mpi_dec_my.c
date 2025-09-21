#include "mpi_dec_my.h"
typedef struct DecoderCtx DecoderCtx;

uint32_t find_nv12_overlay_plane(int drm_fd, uint32_t crtc_mask) {
    drmModePlaneRes* plane_res = drmModeGetPlaneResources(drm_fd);
    if (!plane_res) {
        perror("drmModeGetPlaneResources failed");
        return 0;
    }

    uint32_t plane_id = 0;

    for (uint32_t i = 0; i < plane_res->count_planes; i++) {
        drmModePlane* plane = drmModeGetPlane(drm_fd, plane_res->planes[i]);
        if (!plane) continue;

        if (!(plane->possible_crtcs & crtc_mask)) {
            drmModeFreePlane(plane);
            continue;
        }

        drmModePlane* plane_info = drmModeGetPlane(drm_fd, plane->plane_id);

        // 检查格式列表
        for (uint32_t j = 0; j < plane_info->count_formats; j++) {
            if (plane_info->formats[j] == DRM_FORMAT_NV12) {
                plane_id = plane->plane_id;
                drmModeFreePlane(plane);
                drmModeFreePlane(plane_info);
                goto out;
            }
        }
        drmModeFreePlane(plane);
        drmModeFreePlane(plane_info);
    }

out:
    drmModeFreePlaneResources(plane_res);
    return plane_id;
}

void drm_init(DrmContext* drm) {
    system("systemctl isolate multi-user.target");
    drm->crtc_active = 0;
    drm->drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);  // 打开驱动节点
    if (drm->drm_fd < 0) {
        perror("open /dev/dri/card0 failed");
        exit(1);
    }

    drm->resources = drmModeGetResources(drm->drm_fd);
    for (int i = 0; i < drm->resources->count_connectors; i++) {
        drm->connector = drmModeGetConnector(drm->drm_fd, drm->resources->connectors[i]);
        if (drm->connector->connection == DRM_MODE_CONNECTED) {
            break;
        }
        drmModeFreeConnector(drm->connector);
    }

    // 获取编码器（给crtc，crtc是一个arm->hdmi的中间模块），mode是显示器的参数如分辨率
    drm->encoder = drmModeGetEncoder(drm->drm_fd, drm->connector->encoder_id);
    drm->crtc_id = drm->encoder->crtc_id;
    drm->mode = drm->connector->modes[0];

    drm->nv12_plane_id = find_nv12_overlay_plane(drm->drm_fd, 1); // 你的 crtc_mask = 1 << crtc_index
    if (!drm->nv12_plane_id) {
        fprintf(stderr, "No NV12 overlay plane found!\n");
        exit(1);
    }
}

uint32_t create_dummy_rgb_fb(DrmContext* drm, uint32_t width, uint32_t height) {
    struct drm_mode_create_dumb creq = {  // 分配简单的线性内存块，CPU 直接 mmap 后可读写
        .width = width,
        .height = height,
        .bpp = 32
    };
    if (ioctl(drm->drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &creq) < 0) {
        perror("DRM_IOCTL_MODE_CREATE_DUMB failed");
        return 0;
    }

    uint32_t fb_id = 0;
    if (drmModeAddFB(drm->drm_fd, width, height, 24, 32, creq.pitch, creq.handle, &fb_id)) {
        perror("drmModeAddFB failed");
        return 0;
    }
    return fb_id;
}

void drm_display_frame(DrmContext* drm, MppFrame frame) {
    MppBuffer buf = mpp_frame_get_buffer(frame);  // 拿到帧的buffer
    int dmabuf_fd = mpp_buffer_get_fd(buf);  // 转成 dmabuf 文件描述符

    struct drm_prime_handle prime = { .fd = dmabuf_fd, .handle = 0 };  
    if (ioctl(drm->drm_fd, DRM_IOCTL_PRIME_FD_TO_HANDLE, &prime) < 0) {  // 转换成DRM内部可识别的GEM handle，才能操作显示
        perror("DRM_IOCTL_PRIME_FD_TO_HANDLE failed");
        return;
    }

    uint32_t width = mpp_frame_get_width(frame);
    uint32_t height = mpp_frame_get_height(frame);
    uint32_t w_align = mpp_frame_get_hor_stride(frame);
    uint32_t h_align = mpp_frame_get_ver_stride(frame);  // RKMPP 提供的 API
    // mppframe是NV12 单物理 buffer，但在 DRM 里是双 plane 显示
    // （Framebuffer Object） 的 ID， handles是plane通道个数，pitches 是「行对齐跨度」,offsets 决定 UV plane 开始位置，Y刚好占stride * height
    uint32_t fb_id = 0, handles[4] = {prime.handle, prime.handle}, pitches[4] = {w_align, w_align}, offsets[4] = {0, w_align * h_align};

    // 注册给 DRM 做显示输出
    if (drmModeAddFB2(drm->drm_fd, width, height, DRM_FORMAT_NV12, handles, pitches, offsets, &fb_id, 0)) {  // MPP_FMT_YUV420SP
        perror("drmModeAddFB2 failed");
        return;
    }
    // 🌟 1️⃣ 【只需要一次】用 Primary Plane 点亮 CRTC
    if (!drm->crtc_active) {
        // 这里示例用 dumb buffer 做个 RGB framebuffer
        uint32_t rgb_fb_id = create_dummy_rgb_fb(drm, DISPLAYER_WEIGHT, DISPLAYER_HEIGHT);
        if (!rgb_fb_id) {
            fprintf(stderr, "Failed to create dummy RGB FB\n");
            return;
        }

        if (drmModeSetCrtc(drm->drm_fd, drm->crtc_id, rgb_fb_id,
            0, 0, &drm->connector->connector_id, 1, &drm->mode)) {
            perror("drmModeSetCrtc failed (RGB)");
            return;
        }
        drm->crtc_active = 1;
    }

    // 屏幕物理分辨率 (比如 2560x1600 = 16:10)
    uint32_t screen_w = DISPLAYER_WEIGHT;
    uint32_t screen_h = DISPLAYER_HEIGHT;
    // 输入帧分辨率 (比如 1920x1080 = 16:9)
    float video_w = width;
    float video_h = height;
    // 屏幕/视频的宽高比
    float screen_aspect = (float)screen_w / screen_h;
    float video_aspect  = video_w / video_h;
    // 目标显示区域
    uint32_t dst_x = 0, dst_y = 0, dst_w = 0, dst_h = 0;

    if (video_aspect > screen_aspect) {
        // 视频比屏幕更宽 → 以屏幕宽度为准
        dst_w = screen_w;
        dst_h = (uint32_t)(screen_w / video_aspect);
        dst_x = 0;
        dst_y = (screen_h - dst_h) / 2;  // 上下居中 → 黑边在上下
    } else {
        // 视频比屏幕更高 → 以屏幕高度为准
        dst_h = screen_h;
        dst_w = (uint32_t)(screen_h * video_aspect);
        dst_x = (screen_w - dst_w) / 2;  // 左右居中 → 黑边在左右
        dst_y = 0;
    }

    if (drmModeSetPlane(drm->drm_fd, drm->nv12_plane_id, drm->crtc_id, fb_id, 0,
        dst_x, dst_y, dst_w, dst_h,            // 屏幕显示区域
        0 << 16, 0 << 16, width << 16, height << 16)) {  // 输入源裁剪区域
        perror("drmModeSetPlane failed");
        return;
    }

    // 🌟 2️⃣ 用 Overlay Plane 绑定 NV12 Framebuffer
    // uint32_t plane_id = drm->nv12_plane_id;

    // if (drmModeSetPlane(drm->drm_fd, drm->nv12_plane_id, drm->crtc_id, fb_id, 0,
    //     0, 0, DISPLAYER_WEIGHT, DISPLAYER_HEIGHT,  // CRTC 上的位置和大小
    //     0 << 16, 0 << 16, width << 16, height << 16)) { // 转换成 16.16 固定点
    //     perror("drmModeSetPlane failed");
    //     return;
    // }
}

int dec_simple(MpiDecLoopData *data, DrmContext* drm)
{
    get_time(&ts_mpp_in);
    // uint8_t *buf;
    // PRINT_TS("Before MPP Decode", ts_mpp_in);
    
reset_again:
    pthread_mutex_lock(&data->videoReceiveQueue->reset_mutex);
    if (data->videoReceiveQueue->need_reset_decoder) {
        data->videoReceiveQueue->decoder_restarting = true;
        pthread_mutex_unlock(&data->videoReceiveQueue->reset_mutex);

        mpp_log("resetting decoder...");
        // if(buf){
        //     free(buf);
        //     buf = NULL;
        // }
        // 先停用旧的
        data->mpi->reset(data->ctx);   // 可选，先停解码器
        mpp_destroy(data->ctx);  // 必须

        // 清理配套资源
        mpp_dec_cfg_deinit(data->cfg);
        dec_buf_mgr_deinit(data->buf_mgr);

        // 重建
        mpp_create(&data->ctx, &data->mpi);
        mpp_init(data->ctx, MPP_CTX_DEC, data->current_codec);  // 换编码类型
        mpp_dec_cfg_init(&data->cfg);
        data->mpi->control(data->ctx, MPP_DEC_GET_CFG, data->cfg);
        mpp_dec_cfg_set_u32(data->cfg, "base:split_parse", 1);
        data->mpi->control(data->ctx, MPP_DEC_SET_CFG, data->cfg);
        dec_buf_mgr_init(&data->buf_mgr);

        // 重置队列
        pthread_mutex_lock(&data->videoReceiveQueue->mutex);
        data->videoReceiveQueue->head = data->videoReceiveQueue->tail = data->videoReceiveQueue->count = 0;
        pthread_mutex_unlock(&data->videoReceiveQueue->mutex);

        pthread_mutex_lock(&data->videoReceiveQueue->reset_mutex);
        data->videoReceiveQueue->need_reset_decoder = false;
        data->videoReceiveQueue->decoder_restarting = false;
        pthread_cond_broadcast(&data->videoReceiveQueue->reset_cond);  // 唤醒所有等待线程
        pthread_mutex_unlock(&data->videoReceiveQueue->reset_mutex);
    } else {
        pthread_mutex_unlock(&data->videoReceiveQueue->reset_mutex);
    }

    size_t size;
    uint8_t* buf = videoQueue_pop(data->videoReceiveQueue, &size);
    // buf = malloc(MAX_VIDEO_SIZE);
    // videoQueue_pop(data->videoReceiveQueue, buf, &size);

    RK_U32 pkt_done = 0;
    RK_U32 pkt_eos  = 0;
    MPP_RET ret = MPP_OK;
    MppCtx ctx  = data->ctx;
    MppApi *mpi = data->mpi;
    MppPacket packet = data->packet;
    RK_U32 quiet = data->quiet;

    mpp_packet_init(&packet, buf, size);
    mpp_packet_set_data(packet, buf);
    mpp_packet_set_size(packet, size);

    // setup eos flag
    if (pkt_eos)
        mpp_packet_set_eos(packet);

    do {
        if(data->videoReceiveQueue->need_reset_decoder) mpp_log("here2");
        if(data->videoReceiveQueue->need_reset_decoder) goto reset_again;
        RK_U32 frm_eos = 0;
        RK_S32 times = 30;
        // send the packet first if packet is not done
        if (!pkt_done) {
            ret = mpi->decode_put_packet(ctx, packet);  // 发送 packet（压缩数据包）给解码器
            if (MPP_OK == ret) {
                pkt_done = 1;
                if (!data->first_pkt)
                    data->first_pkt = mpp_time();
            }
        }
        // then get all available frame and release
        do {
            RK_S32 get_frm = 0;
            MppFrame frame = NULL;

        try_again:  //C 语言中的标签，表示一个goto可跳转的位置
            if(data->videoReceiveQueue->need_reset_decoder) mpp_log("here3");
            if(data->videoReceiveQueue->need_reset_decoder) goto reset_again;
            ret = mpi->decode_get_frame(ctx, &frame);  // 从解码器中 获取一帧已解码的视频帧（MppFrame）
            if (MPP_ERR_TIMEOUT == ret) {
                if (times > 0) {
                    times--;
                    msleep(1);
                    goto try_again;
                }
                mpp_err("%p decode_get_frame failed too much time\n", ctx);
            }
            if (ret) {
                mpp_err("%p decode_get_frame failed ret %d\n", ret, ctx);
                break;
            }

            if (frame) {  // frame = 0x0，输入一个压缩数据包；但需要更多的压缩数据才能生成完整的一帧；
                if (mpp_frame_get_info_change(frame)) {  // 输出帧的图像信息是否发生变化,根据新的 width / height / stride / buf_size 分配新的
                    RK_U32 width = mpp_frame_get_width(frame);  // 获取解码器期望输出帧的实际属性
                    RK_U32 height = mpp_frame_get_height(frame);
                    RK_U32 hor_stride = mpp_frame_get_hor_stride(frame);
                    RK_U32 ver_stride = mpp_frame_get_ver_stride(frame);
                    RK_U32 buf_size = mpp_frame_get_buf_size(frame);
                    MppBufferGroup grp = NULL;

                    mpp_log_q(quiet, "%p decode_get_frame get info changed found\n", ctx);
                    mpp_log_q(quiet, "%p decoder require buffer w:h [%d:%d] stride [%d:%d] buf_size %d",
                              ctx, width, height, hor_stride, ver_stride, buf_size);

                    grp = dec_buf_mgr_setup(data->buf_mgr, buf_size, 24, MPP_DEC_BUF_HALF_INT);  // 申请 24 个buf_size大的输出帧缓存池
                    /* Set buffer to mpp decoder */
                    ret = mpi->control(ctx, MPP_DEC_SET_EXT_BUF_GROUP, grp);
                    if (ret) {
                        mpp_err("%p set buffer group failed ret %d\n", ctx, ret);
                        break;
                    }
                    data->frm_grp = grp;

                    /*
                     * All buffer group config done. Set info change ready to let
                     * decoder continue decoding
                     */
                    ret = mpi->control(ctx, MPP_DEC_SET_INFO_CHANGE_READY, NULL);
                    if (ret) {
                        mpp_err("%p info change ready failed ret %d\n", ctx, ret);
                        break;
                    }
                } else {
                    char log_buf[256];  // 基础信息记录和输出
                    RK_S32 log_size = sizeof(log_buf) - 1;
                    RK_S32 log_len = 0;
                    RK_U32 err_info = mpp_frame_get_errinfo(frame);
                    RK_U32 discard = mpp_frame_get_discard(frame);

                    if (!data->first_frm)
                        data->first_frm = mpp_time();

                    log_len += snprintf(log_buf + log_len, log_size - log_len,
                                        "decode get frame %d", data->frame_count);

                    if (mpp_frame_has_meta(frame)) {
                        MppMeta meta = mpp_frame_get_meta(frame);
                        RK_S32 temporal_id = 0;

                        mpp_meta_get_s32(meta, KEY_TEMPORAL_ID, &temporal_id);

                        log_len += snprintf(log_buf + log_len, log_size - log_len,
                                            " tid %d", temporal_id);
                    }

                    if (err_info || discard) {
                        log_len += snprintf(log_buf + log_len, log_size - log_len,
                                            " err %x discard %x", err_info, discard);
                        mpp_log_q(quiet, "%p %s\n", ctx, log_buf);
                    }
                    // mpp_log_q(quiet, "%p %s\n", ctx, log_buf);

                    data->frame_count++;
                    if (!err_info)  // 写出 YUV
                    {
                        get_time(&ts_drm_in);
                        drm_display_frame(drm, frame);
                        get_time(&ts_drm_done);
                        
                        // printf("\n=== Time Cost (us) ===\n");
                        // printf("WebRTC -> MPP In      : %lu us\n", time_diff_us(&ts_recv, &ts_mpp_in));
                        // printf("MPP In -> DRM In      : %lu us\n", time_diff_us(&ts_mpp_in, &ts_drm_in));
                        // printf("DRM In -> DRM Done    : %lu us\n", time_diff_us(&ts_drm_in, &ts_drm_done));
                        // printf("Total (WebRTC->DRM)   : %lu us\n", time_diff_us(&ts_recv, &ts_drm_done));
                    }
                }  // 检查是否是最后一帧、释放资源
                frm_eos = mpp_frame_get_eos(frame);
                mpp_frame_deinit(&frame);
                get_frm = 1;
            }
            // try get runtime frame memory usage 获取当前内存使用量
            if (data->frm_grp) {
                size_t usage = mpp_buffer_group_usage(data->frm_grp);
                if (usage > data->max_usage)
                    data->max_usage = usage;
            }
            if(data->frame_count - data->last_checkpoint_frame >= 50){
                RK_S64 t_e = mpp_time();  // 获取结束时间，计算性能
                data->elapsed_time = t_e - data->t_s;
                data->frame_rate = (float)50 * 1000000 / data->elapsed_time;
                data->delay = data->first_frm - data->first_pkt;
                mpp_log("decode %d frames time %lld ms delay %3d ms fps %3.2f\n",
                        data->frame_count, (RK_S64)(data->elapsed_time / 1000),
                        (RK_S32)(data->delay / 1000), data->frame_rate);
                data->t_s = t_e;
                data->last_checkpoint_frame = data->frame_count;
            }

            // if last packet is send but last frame is not found continue 最后一个数据包等待帧解码完
            if (pkt_eos && pkt_done && !frm_eos) {
                msleep(1);
                continue;
            }

            if (frm_eos) {  // 最后一帧退出循环
                mpp_log_q(quiet, "%p found last packet\n", ctx);
                break;
            }

            if (get_frm)  // 拿到了一帧 get_frm=1，那就不结束，进入下一轮继续解码
                continue;
            break;
        } while (1);
        
        if (pkt_done)
            break;

        msleep(1);
    } while (1);
    // free(buf);
    // buf = NULL;
    return ret;
}


void *thread_decode(void *arg)
{
    // MpiDecLoopData *data = (MpiDecLoopData *)arg;
    DecoderCtx* dec = (DecoderCtx*)arg;
    MpiDecLoopData* data = &dec->loop;
    DrmContext* drm = &dec->displayctr.drm;
    data->t_s = mpp_time();  // 获取当前时间戳

    while (!data->loop_end)
        dec_simple(data, drm);

    return NULL;
}

MPP_RET decoder_init(DecoderCtx *dec)
{
    mpp_log("mpp start ininit");
    MPP_RET ret = MPP_OK;

    memset(dec, 0, sizeof(DecoderCtx));

    dec->loop.loop_end       = 0;
    dec->loop.frame_count    = 0;
    dec->loop.quiet          = 0;

    // === 线程属性 ===
    pthread_attr_init(&dec->attr);

    // === Buffer Manager ===
    ret = dec_buf_mgr_init(&dec->loop.buf_mgr);
    if (ret) return ret;

    // === MPP Core ===
    ret = mpp_create(&dec->loop.ctx, &dec->loop.mpi);
    if (ret) return ret;

    ret = mpp_packet_init(&dec->loop.packet, NULL, 0);
    if (ret) return ret;

    dec->loop.current_codec = MPP_VIDEO_CodingAVC;  // MPP_VIDEO_CodingAVC 或 MPP_VIDEO_CodingHEVC
    // ret = mpp_init(dec->loop.ctx, MPP_CTX_DEC, MPP_VIDEO_CodingAVC);
    ret = mpp_init(dec->loop.ctx, MPP_CTX_DEC, dec->loop.current_codec);  // h265
    if (ret) return ret;

    // === Config ===
    mpp_dec_cfg_init(&dec->loop.cfg);

    ret = dec->loop.mpi->control(dec->loop.ctx, MPP_DEC_GET_CFG, dec->loop.cfg);
    if (ret) return ret;

    ret = mpp_dec_cfg_set_u32(dec->loop.cfg, "base:split_parse", 1);
    if (ret) return ret;

    ret = dec->loop.mpi->control(dec->loop.ctx, MPP_DEC_SET_CFG, dec->loop.cfg);
    if (ret) return ret;

    pthread_attr_setdetachstate(&dec->attr, PTHREAD_CREATE_JOINABLE);

    drm_init(&dec->displayctr.drm);
    return MPP_OK;
}

void decoder_deinit(DecoderCtx *dec)
{
    // drm_deinit
    drmModeFreeEncoder(dec->displayctr.drm.encoder);
    drmModeFreeConnector(dec->displayctr.drm.connector);
    drmModeFreeResources(dec->displayctr.drm.resources);
    close(dec->displayctr.drm.drm_fd);
    system("systemctl isolate graphical.target");

    if (dec->loop.packet) {
        mpp_packet_deinit(&dec->loop.packet);
        dec->loop.packet = NULL;
    }

    if (dec->loop.frame) {
        mpp_frame_deinit(&dec->loop.frame);
        dec->loop.frame = NULL;
    }

    if (dec->loop.ctx) {
        mpp_destroy(dec->loop.ctx);
        dec->loop.ctx = NULL;
    }

    if (dec->loop.buf_mgr) {
        dec_buf_mgr_deinit(dec->loop.buf_mgr);
        dec->loop.buf_mgr = NULL;
    }

    if (dec->loop.cfg) {
        mpp_dec_cfg_deinit(dec->loop.cfg);
        dec->loop.cfg = NULL;
    }

    pthread_attr_destroy(&dec->attr);
}

