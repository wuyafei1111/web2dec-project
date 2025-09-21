#pragma once

#include <fstream>
#include <iostream>
#include <string>
#include <memory>
#include <functional>
#include <atomic>
#include <vector>   // <<-- 【1. 确保包含 <vector>】
#include <mutex>    // <<-- 【2. 确保包含 <mutex>】
#include <thread>
#include <condition_variable>

#include "../signaling/signaling_client.h"
#include "Decoder.hpp"

extern "C" {
#include <com/amazonaws/kinesis/video/webrtcclient/Include.h>
}


class WebRTCClient
{
public:
    WebRTCClient();
    ~WebRTCClient();

    bool Initialize();
    void Cleanup();
    bool ConnectAndRegister(const std::string &url, const std::string &room_id, const std::string &client_id, const std::string &client_name);

    bool IsConnected() const { return connection_established_; }

    // 设置状态变化回调函数
    using StateChangeCallback = std::function<void(const std::string &state, const std::string &description)>;
    void SetStateChangeCallback(StateChangeCallback callback) { state_change_callback_ = std::move(callback); }

private:
    // 新增
    AudioQueue audioQueue = {0};
    VideoReceiveQueue videoQueue = {0};
    Decoder* decoder;
    PRtcDataChannel pDataChannel_ = nullptr;
    PRtcDataChannel pResetDataChannel_ = nullptr;

    std::condition_variable touchStartSend_;
    std::mutex touchMutex_;
    bool touchCondition_ = false;
    std::thread touchThread_;
    void TouchThreadLoop();

    // 处理从我们自己的信令服务器收到的消息
    void HandleSignalingMessage(SignalingClient::MessageType type, const std::string &message);
    void OnOfferReceived(const std::string &sdp, const std::string &remote_client_id);

    // 通知上层状态变化
    void NotifyStateChange(const std::string &state, const std::string &description);

    static void onIceCandidate(UINT64 customData, PCHAR candidateJson);
    static void onConnectionStateChange(UINT64 customData, RTC_PEER_CONNECTION_STATE newState);
    static void onDataChannel(UINT64 customData, PRtcDataChannel pRtcDataChannel);
    static void onVideoFrameStatic(UINT64 customData, PFrame pFrame);
    void onVideoFrame(UINT64 customData, PFrame pFrame);
    static void onAudioFrameStatic(UINT64 customData, PFrame pFrame);
    void onAudioFrame(UINT64 customData, PFrame pFrame);
    

    // 我们的信令客户端实例，保持不变
    std::unique_ptr<SignalingClient> signaling_client_;
    PRtcPeerConnection peer_connection_handle_ = nullptr; 

    // Transceiver 指针
    PRtcRtpTransceiver video_transceiver_ = nullptr;
    PRtcRtpTransceiver audio_transceiver_ = nullptr;

    std::string remote_client_id_;
    std::atomic<bool> is_initialized_{false};

    std::vector<std::string> pending_ice_candidates_;
    std::mutex candidate_mutex_;

    std::atomic<bool> connection_established_{false};
    std::thread keepalive_thread_;
    std::atomic<bool> should_stop_keepalive_{false};

    // 状态回调和标志位，保持不变
    StateChangeCallback state_change_callback_;
    
    // 连接保活函数
    void StartKeepAlive();
    void StopKeepAlive();
};