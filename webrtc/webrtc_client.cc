#include "webrtc_client.h"
#include <json/json.h>
#include "../signaling/signaling_client_ws.h" // 引入我们自己的信令客户端实现
#include <iostream>
#include <sstream>
#include "com/amazonaws/kinesis/video/webrtcclient/Include.h"
#include "time_debug.h"
// #include "receive_queue.h"

WebRTCClient::WebRTCClient() {}
WebRTCClient::~WebRTCClient() { Cleanup(); }

bool WebRTCClient::Initialize()
{
    if (is_initialized_) return true;
    
    STATUS ret = initKvsWebRtc();
    if (ret != STATUS_SUCCESS) {
        std::cerr << "Failed to initialize KVS WebRTC SDK." << std::endl;
        return false;
    }

    // 创建PeerConnection - 使用基本配置（兼容旧版本SDK）
    RtcConfiguration configuration = {};
    strncpy(configuration.iceServers[0].urls, "stun:stun.l.google.com:19302", MAX_ICE_CONFIG_URI_LEN);
    strncpy(configuration.iceServers[1].urls, "stun:stun1.l.google.com:19302", MAX_ICE_CONFIG_URI_LEN);

    // add STUN server
    // strncpy(configuration.iceServers[0].urls, "stun:47.76.195.140:3478", MAX_ICE_CONFIG_URI_LEN);
    // // add TURN server
    // strncpy(configuration.iceServers[1].urls, "turn:47.76.195.140:3478", MAX_ICE_CONFIG_URI_LEN);
    // strncpy(configuration.iceServers[1].username, "testuser", strlen("testuser") + 1);
    // strncpy(configuration.iceServers[1].credential, "testpassword", strlen("testpassword") + 1);
    
// typedef struct {
//     CHAR urls[MAX_ICE_CONFIG_URI_LEN + 1];              //!< URL of STUN/TURN Server
//     CHAR username[MAX_ICE_CONFIG_USER_NAME_LEN + 1];    //!< Username to be used with TURN server
//     CHAR credential[MAX_ICE_CONFIG_CREDENTIAL_LEN + 1]; //!< Password to be used with TURN server
// } RtcIceServer, *PRtcIceServer;

    
    // 设置基本的ICE传输策略
    configuration.iceTransportPolicy = ICE_TRANSPORT_POLICY_ALL;
    
    std::cout << "[CONFIG] Using STUN servers for ICE connectivity" << std::endl;
    std::cout << "[CONFIG] ICE transport policy: ALL (allows all candidate types)" << std::endl;
    
    ret = createPeerConnection(&configuration, &peer_connection_handle_);
    if (ret != STATUS_SUCCESS) {
        std::cerr << "Failed to create AWS PeerConnection. Error code: " << ret << std::endl;
        deinitKvsWebRtc();
        return false;
    }

    // 注册回调
    peerConnectionOnIceCandidate(peer_connection_handle_, (UINT64)this, onIceCandidate);
    peerConnectionOnConnectionStateChange(peer_connection_handle_, (UINT64)this, onConnectionStateChange);
    peerConnectionOnDataChannel(peer_connection_handle_, (UINT64)this, onDataChannel);

    // 工程师未作相关的发送端的处理。
    // ret = createDataChannel(peer_connection_handle_, (PCHAR)"touch_data", nullptr, &pDataChannel_);
    // if (ret != STATUS_SUCCESS) {
    //     std::cerr << "Failed to create DataChannel. Status: 0x" << std::hex << ret << std::endl;
    //     return false;
    // }
    // ret = createDataChannel(peer_connection_handle_, (PCHAR)"reset_data", nullptr, &pResetDataChannel_);
    // if (ret != STATUS_SUCCESS) {
    //     std::cerr << "Failed to create DataChannel. Status: 0x" << std::hex << ret << std::endl;
    //     return false;
    // }
    // touchThread_ = std::thread(&WebRTCClient::TouchThreadLoop, this);

    
    signaling_client_ = std::make_unique<WebSocketSignalingClient>();
    
    // 添加状态回调设置
    signaling_client_->SetStateCallback([this](bool connected, const std::string &message) {
        if (connected) {
            NotifyStateChange("signaling_connected", "Successfully connected to signaling server.");
        } else {
            NotifyStateChange("signaling_disconnected", "Disconnected from signaling server.");
        }
    });
    
    signaling_client_->SetMessageCallback([this](SignalingClient::MessageType type, const std::string &message) {
        this->HandleSignalingMessage(type, message);
    });

    // receiveQueue和decode初始化
    decoder = new Decoder();
    decoder->setQueue(&videoQueue, &audioQueue);
    decoder->run();

    is_initialized_ = true;
    std::cout << "WebRTCClient initialized. Waiting for offers to create session." << std::endl;
    return true;
}

void WebRTCClient::Cleanup() {
    if (!is_initialized_) return;
    std::cout << "Cleaning up WebRTC session..." << std::endl;
    
    // 停止连接保活
    StopKeepAlive();
    
    // 清理 WebRTC 资源
    if (peer_connection_handle_) {
        std::cout << "Freeing peer connection..." << std::endl;
        freePeerConnection(&peer_connection_handle_);
        peer_connection_handle_ = nullptr;
    }
    
    if (signaling_client_) {
        std::cout << "Closing signaling client..." << std::endl;
        signaling_client_->Close();
        signaling_client_.reset();
    }
    
    std::cout << "Deinitializing KVS WebRTC..." << std::endl;
    deinitKvsWebRtc();
    is_initialized_ = false;
    std::cout << "WebRTC cleanup complete." << std::endl;
}

bool WebRTCClient::ConnectAndRegister(const std::string &url, const std::string &room_id, const std::string &client_id, const std::string &client_name) {
    if (!signaling_client_) return false;
    std::cout << "WebRTCClient " << client_name << std::endl;
    signaling_client_->Register(room_id, client_id,client_name);
    return signaling_client_->Connect(url);
}

// 【重写】处理来自我们信令服务器的消息
void WebRTCClient::HandleSignalingMessage(SignalingClient::MessageType type, const std::string &message){
    Json::Value root;
    Json::Reader reader;
    if (!reader.parse(message, root)) { 
        std::cout << "[DEBUG] Failed to parse JSON message: " << message << std::endl;
        return; 
    }

    // 添加调试信息
    std::cout << "[DEBUG] HandleSignalingMessage - Type: " << (int)type << ", Message: " << message << std::endl;

    // 特别检查offer消息
    if (message.find("\"type\":\"offer\"") != std::string::npos) {
        std::cout << "[DEBUG] OFFER MESSAGE DETECTED!" << std::endl;
    }

    if (type == SignalingClient::MessageType::OFFER) {
        std::cout << "[DEBUG] Processing OFFER message..." << std::endl;
        
        // 尝试多种可能的JSON路径来提取SDP和发送者ID
        std::string sdp;
    //    std::string from_id;
        int from_id;
        
        // 提取发送者ID
        if (root.isMember("from") && root["from"].isInt()) {
            from_id = root["from"].asInt();
            std::cout << "[DEBUG] Found sender ID in root.from: !!!!!! " << from_id << std::endl;
        } else if (root.isMember("payload") && root["payload"].isObject() && 
                  root["payload"].isMember("from") && root["payload"]["from"].isString()) {
            from_id = root["payload"]["from"].asInt();
            std::cout << "[DEBUG] Found sender ID in payload.from: " << from_id << std::endl;
        } 
        // else if (root.isMember("from") && root["from"].isString()) {
        //     from_id = root["from"].asString();
        //     std::cout << "[DEBUG] Found sender ID in root.from: " << from_id << std::endl;
        // }
        
        // 提取SDP - 尝试多种可能的路径
        if (root.isMember("payload") && root["payload"].isObject() && 
            root["payload"].isMember("sdp") && root["payload"]["sdp"].isString()) {
            // 路径1: {"payload":{"sdp":"..."}}
            sdp = root["payload"]["sdp"].asString();
            std::cout << "[DEBUG] Found SDP in payload.sdp" << std::endl;
        } else if (root.isMember("sdp") && root["sdp"].isObject() &&
                  root["sdp"].isMember("sdp") && root["sdp"]["sdp"].isString()) {
            // 路径2: {"sdp":{"sdp":"..."}}
            sdp = root["sdp"]["sdp"].asString();
            std::cout << "[DEBUG] Found SDP in sdp.sdp" << std::endl;
        } else if (root.isMember("sdp") && root["sdp"].isString()) {
            // 路径2: {"sdp":{"sdp":"..."}}
            sdp = root["sdp"].asString();
            std::cout << "[DEBUG] Found SDP in sdp" << std::endl;
        } else {
            std::cout << "[ERROR] Could not find valid SDP in offer message!" << std::endl;
            std::cout << "[DEBUG] JSON structure: " << root << std::endl;
            return;
        }
        
        std::string str_from_id = std::to_string(from_id);
        if (!sdp.empty() && !str_from_id.empty()) {
            std::cout << "[DEBUG] Calling OnOfferReceived with SDP length: " << sdp.length() << std::endl;
            OnOfferReceived(sdp, str_from_id);
        } else {
            std::cout << "[ERROR] Missing SDP or sender ID in offer message" << std::endl;
        }

        // if (!sdp.empty() && !from_id.empty()) {
        //     std::cout << "[DEBUG] Calling OnOfferReceived with SDP length: " << sdp.length() << std::endl;
        //     OnOfferReceived(sdp, from_id);
        // } else {
        //     std::cout << "[ERROR] Missing SDP or sender ID in offer message" << std::endl;
        // }
    } else if (type == SignalingClient::MessageType::CANDIDATE) {
        // 处理ICE候选者 - 同样需要检查不同的JSON路径
        std::string candidate;
    //    std::string from_id;
        int from_id;

        // 提取发送者ID
        if (root.isMember("from") && root["from"].isInt()) {
            from_id = root["from"].asInt();
        } else if (root.isMember("payload") && root["payload"].isObject() && 
                  root["payload"].isMember("from") && root["payload"]["from"].isString()) {
            from_id = root["payload"]["from"].asInt();
        } 
        // else if (root.isMember("from") && root["from"].isString()) {
        //     from_id = root["from"].asString();
        //     std::cout << "[DEBUG] Found sender ID in root.from: " << from_id << std::endl;
        // }
        
        // 提取候选者信息
        if (root.isMember("candidate") && root["candidate"].isObject() && 
            root["candidate"].isMember("candidate") && root["candidate"]["candidate"].isString()) {
            candidate = root["candidate"]["candidate"].asString();
        } else if (root.isMember("payload") && root["payload"].isObject() && 
                  root["payload"].isMember("candidate") && root["payload"]["candidate"].isString()) {
            candidate = root["payload"]["candidate"].asString();
        } else if (root.isMember("candidate") && root["candidate"].isString()) {
            candidate = root["candidate"].asString();
        }
        
        if (!candidate.empty() && candidate.find(".local") == std::string::npos) {
            std::lock_guard<std::mutex> lock(candidate_mutex_);
            pending_ice_candidates_.push_back(candidate);
            std::cout << "[DEBUG] Added ICE candidate from " << from_id << std::endl;
        }
    }
}


void WebRTCClient::OnOfferReceived(const std::string &sdp, const std::string &remote_client_id)
{
    std::cout << "[INFO] OnOfferReceived function entered. Processing offer from: " << remote_client_id << std::endl;
    std::cout << "[DEBUG] Received SDP length: " << sdp.length() << std::endl;
    std::cout << "[DEBUG] Received SDP content:\n" << sdp << std::endl;
    
    if (peer_connection_handle_ == nullptr)
        return;

    this->remote_client_id_ = remote_client_id;

    // 按照 KVS Master 的正确流程：
    // 1. 先添加支持的编解码器和 transceiver（模拟 createSampleStreamingSession）
    STATUS ret = addSupportedCodec(peer_connection_handle_, RTC_CODEC_H264_PROFILE_42E01F_LEVEL_ASYMMETRY_ALLOWED_PACKETIZATION_MODE);
    ret = addSupportedCodec(peer_connection_handle_, RTC_CODEC_OPUS);
    
    // 添加视频 transceiver
    RtcRtpTransceiverInit videoRtpTransceiverInit = {};
    videoRtpTransceiverInit.direction = RTC_RTP_TRANSCEIVER_DIRECTION_SENDRECV;
    
    RtcMediaStreamTrack videoTrack = {};
    videoTrack.kind = MEDIA_STREAM_TRACK_KIND_VIDEO;
    videoTrack.codec = RTC_CODEC_H264_PROFILE_42E01F_LEVEL_ASYMMETRY_ALLOWED_PACKETIZATION_MODE;
    strcpy(videoTrack.streamId, "myKvsVideoStream");
    strcpy(videoTrack.trackId, "myVideoTrack");
    
    ret = addTransceiver(peer_connection_handle_, &videoTrack, &videoRtpTransceiverInit, &video_transceiver_);
    if (ret == STATUS_SUCCESS) {
        std::cout << "[INFO] Video transceiver added when processing offer." << std::endl;
    } else {
        std::cout << "[ERROR] Failed to add video transceiver. Error: 0x" << std::hex << ret << std::endl;
        return;
    }

    RtcRtpTransceiverInit audioRtpTransceiverInit = {};
    audioRtpTransceiverInit.direction = RTC_RTP_TRANSCEIVER_DIRECTION_SENDRECV;
    
    RtcMediaStreamTrack audioTrack = {};
    audioTrack.kind = MEDIA_STREAM_TRACK_KIND_AUDIO;
    audioTrack.codec = RTC_CODEC_OPUS;
    strcpy(audioTrack.streamId, "myKvsVideoStream");
    strcpy(audioTrack.trackId, "myAudioTrack");
    
    ret = addTransceiver(peer_connection_handle_, &audioTrack, &audioRtpTransceiverInit, &audio_transceiver_);
    if (ret == STATUS_SUCCESS) {
        std::cout << "[INFO] Audio transceiver added when processing offer." << std::endl;
    } else {
        std::cout << "[ERROR] Failed to add audio transceiver. Error: 0x" << std::hex << ret << std::endl;
        return;
    }

    // 1. 设置远端描述 (Offer)
    RtcSessionDescriptionInit offer;
    memset(&offer, 0, sizeof(RtcSessionDescriptionInit));
    offer.type = SDP_TYPE_OFFER;

    if (sdp.length() >= MAX_SESSION_DESCRIPTION_INIT_SDP_LEN) {
        std::cerr << "SDP too long: " << sdp.length() << " >= " << MAX_SESSION_DESCRIPTION_INIT_SDP_LEN << std::endl;
        return;
    }

    strncpy(offer.sdp, sdp.c_str(), MAX_SESSION_DESCRIPTION_INIT_SDP_LEN - 1);
    offer.sdp[MAX_SESSION_DESCRIPTION_INIT_SDP_LEN - 1] = '\0';

    ret = setRemoteDescription(peer_connection_handle_, &offer);
    if (ret != STATUS_SUCCESS)
    {
        std::cerr << "AWS: Failed to set remote description. Error: 0x" << std::hex << ret << std::endl;
        return;
    }
    std::cout << "[INFO] Set remote description successfully." << std::endl;
    
    // 2.2 设置本地描述（这会自动准备 Answer）
    RtcSessionDescriptionInit answer;
    memset(&answer, 0, sizeof(RtcSessionDescriptionInit));
    
    ret = setLocalDescription(peer_connection_handle_, &answer);
    if (ret != STATUS_SUCCESS) {
        std::cerr << "AWS: Failed to set local description. Error: 0x" << std::hex << ret << std::endl;
        return;
    }
    std::cout << "[INFO] Set local description successfully." << std::endl;

    // 2.3 创建 Answer
    ret = createAnswer(peer_connection_handle_, &answer);
    if (ret != STATUS_SUCCESS) {
        std::cerr << "AWS: Failed to create answer. Error: 0x" << std::hex << ret << std::endl;
        return;
    }
    std::cout << "[INFO] Answer created successfully." << std::endl;
    
    // 3. 注册帧回调（模拟 sampleReceiveAudioVideoFrame）
    if (video_transceiver_ != nullptr) {
        ret = transceiverOnFrame(video_transceiver_, (UINT64)this, WebRTCClient::onVideoFrameStatic);
        if (ret == STATUS_SUCCESS) {
            std::cout << "[INFO] Video frame callback registered successfully." << std::endl;
        } else {
            std::cout << "[WARN] Failed to register video frame callback. Error: 0x" << std::hex << ret << std::endl;
        }
    }

    if (audio_transceiver_ != nullptr) {
        ret = transceiverOnFrame(audio_transceiver_, (UINT64)this, WebRTCClient::onAudioFrameStatic);
        if (ret == STATUS_SUCCESS) {
            std::cout << "[INFO] Audio frame callback registered successfully." << std::endl;
        } else {
            std::cout << "[WARN] Failed to register audio frame callback. Error: 0x" << std::hex << ret << std::endl;
        }
    }
    
    // 4. 发送 Answer
    std::cout << "[INFO] Sending answer to peer..." << std::endl;
    if (signaling_client_)
    {
        signaling_client_->SendAnswer(answer.sdp, this->remote_client_id_);
    }
}

void WebRTCClient::NotifyStateChange(const std::string &state, const std::string &description) {
    if (state_change_callback_) {
        state_change_callback_(state, description);
    }
}

void WebRTCClient::onConnectionStateChange(UINT64 customData, RTC_PEER_CONNECTION_STATE newState) {
    WebRTCClient *client = (WebRTCClient *)customData;
    if (!client) return;

    const char* stateStr = "Unknown";
    switch (newState) {
        case RTC_PEER_CONNECTION_STATE_NEW: stateStr = "New"; break;
        case RTC_PEER_CONNECTION_STATE_CONNECTING: stateStr = "Connecting"; break;
        case RTC_PEER_CONNECTION_STATE_CONNECTED: stateStr = "Connected"; break;
        case RTC_PEER_CONNECTION_STATE_DISCONNECTED: stateStr = "Disconnected"; break;
        case RTC_PEER_CONNECTION_STATE_FAILED: stateStr = "Failed"; break;
        case RTC_PEER_CONNECTION_STATE_CLOSED: stateStr = "Closed"; break;
        case RTC_PEER_CONNECTION_STATE_NONE:;break;
        case RTC_PEER_CONNECTION_TOTAL_STATE_COUNT:;break;
    }
    std::cout << "[STATE CHANGE] PeerConnectionState: " << stateStr << std::endl;
    
    // 通知上层状态变化
    client->NotifyStateChange("PeerConnectionState", stateStr);
    
    // 当连接建立成功时，启动保活机制
    if (newState == RTC_PEER_CONNECTION_STATE_CONNECTED) {
        client->connection_established_ = true;
        client->StartKeepAlive();

        std::lock_guard<std::mutex> lock(client->touchMutex_);
        client->touchCondition_ = true;
        client->touchStartSend_.notify_one();

        std::cout << "[INFO] WebRTC connection established successfully" << std::endl;
    }
    
    // 处理连接断开
    if (newState == RTC_PEER_CONNECTION_STATE_DISCONNECTED || 
        newState == RTC_PEER_CONNECTION_STATE_FAILED) {
        std::cout << "[WARN] WebRTC connection lost. Stopping keepalive and preparing for cleanup." << std::endl;
        client->connection_established_ = false;
        client->StopKeepAlive();
    }
}

void WebRTCClient::onIceCandidate(UINT64 customData, PCHAR candidateJson) {
    WebRTCClient *client = (WebRTCClient *)customData;
    if (!client) return;
    
    // 首先处理待处理的远端ICE候选
    std::vector<std::string> candidates_to_process;
    {
        std::lock_guard<std::mutex> lock(client->candidate_mutex_);
        if (!client->pending_ice_candidates_.empty()) {
            candidates_to_process.swap(client->pending_ice_candidates_);
        }
    }
    
    // 添加远端ICE候选
    for (const auto& cand_line : candidates_to_process) {
        STATUS ret = addIceCandidate(client->peer_connection_handle_, (PCHAR)cand_line.c_str());
        if (ret == STATUS_SUCCESS) {
            std::cout << "[ICE] Successfully added remote ICE candidate: " << cand_line.substr(0, 50) << "..." << std::endl;
        } else {
            std::cout << "[ICE] Failed to add remote ICE candidate. Error: 0x" << std::hex << ret << std::endl;
        }
    }

    // 发送本地ICE候选给远端
    if (client->signaling_client_ && candidateJson != NULL) {
        std::cout << "[ICE] Sending local ICE candidate to remote peer" << std::endl;
        client->signaling_client_->SendCandidate(candidateJson, client->remote_client_id_);
    }
}

void WebRTCClient::onDataChannel(UINT64 customData, PRtcDataChannel pRtcDataChannel) {
    WebRTCClient *client = (WebRTCClient *)customData;
    if (client) {
        std::cout << "[INFO] Data channel received" << std::endl;
    }
}

void WebRTCClient::onVideoFrameStatic(UINT64 customData, PFrame pFrame) {
    WebRTCClient* self = reinterpret_cast<WebRTCClient*>(customData);
    self->onVideoFrame(customData, pFrame);
}

void WebRTCClient::onVideoFrame(UINT64 customData, PFrame pFrame) {
    static int frame_index = 0;    

    get_time(&ts_recv);

    // if(videoQueue.should_reset_decoder == 0){
    //     if(videoQueue.wait_new_frame == 0){
    //         videoQueue_push(&videoQueue, pFrame->frameData, pFrame->size);

    //     } else{
    //         if(pFrame->frameData[3] != 0x01 && (pFrame->frameData[4] & 0x1F) != 7) return;
    //         videoQueue.wait_new_frame = 0;
    //         std::cout << "continue push: videoReceiveQueue.wait_new_frame=" << videoQueue.wait_new_frame << 
    //        " videoReceiveQueue.wait_new_frame= " << videoQueue.wait_new_frame << std::endl;
    //     }
    // }

    // static uint64_t basePts = 0;
    // static auto startWallClock = std::chrono::steady_clock::now();

    // if (basePts == 0) {
    //     basePts = pFrame->presentationTs;
    //     startWallClock = std::chrono::steady_clock::now();
    // }

    // uint64_t deltaPts_us = (pFrame->presentationTs - basePts) / 10 / 90;
    // std::cout << "[Receiver] deltaPts_us: " << deltaPts_us << std::endl;
    // auto targetTime = startWallClock + std::chrono::microseconds(deltaPts_us);

    // auto now = std::chrono::steady_clock::now();

    // auto targetTime_us = std::chrono::duration_cast<std::chrono::microseconds>(targetTime.time_since_epoch()).count();
    // auto now_us = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
    // auto deltaUs = std::chrono::duration_cast<std::chrono::microseconds>(targetTime - now).count();

    // std::cout << "[Receiver] targetTime(us): " << targetTime_us
    //           << " now(us): " << now_us << std::endl;
    // std::cout << "[Receiver] deltaUs: " << deltaUs << std::endl;

    // 如果目标时间在未来，则睡眠到目标时间
    // if (deltaUs > 0) {
    //     std::this_thread::sleep_for(std::chrono::microseconds(deltaUs));
    // }
    // struct timespec ts_recv;

    // if(frame_index % 128 == 0){
    //     std::cout << "[Receiver] videoqueue " << videoQueue.count << " audioQueue " << audioQueue.count << std::endl;
    //     std::string filename = "rtp-packet-num-" + std::to_string(frame_index).insert(0, 4 - std::to_string(frame_index).length(), '0');

    //     std::cout << "[Receiver] RTP OnFrame: " << filename
    //             << "; size: " << pFrame->size << std::endl;
    // }

    
    videoQueue_push(&videoQueue, pFrame->frameData, pFrame->size);
    // static std::ofstream h264File("output.h264", std::ios::out | std::ios::binary | std::ios::app);
    // if (h264File.is_open()) {
    //     h264File.write(reinterpret_cast<char*>(pFrame->frameData), pFrame->size);
    // }

    // std::string filename = "rtp-packet-num-" + std::to_string(frame_index).insert(0, 4 - std::to_string(frame_index).length(), '0');

    // std::cout << "[Receiver] RTP OnFrame: " << filename
    //           << "; size: " << pFrame->size << std::endl;
    ++frame_index;
}

void WebRTCClient::onAudioFrameStatic(UINT64 customData, PFrame pFrame) {
    WebRTCClient* self = reinterpret_cast<WebRTCClient*>(customData);
    self->onAudioFrame(customData, pFrame);
}

#include <ogg/ogg.h>
#include <opus/opus.h>

static ogg_stream_state ogg_os;
static int ogg_initialized = 0;
static FILE* fout = NULL;
static int packet_no = 0;
static int64_t granule_pos = 0;

void init_ogg_file(const char* filename, int channels) {
    fout = fopen(filename, "wb");
    if (!fout) {
        perror("fopen");
        exit(1);
    }

    if (ogg_stream_init(&ogg_os, rand()) != 0) {
        fprintf(stderr, "ogg_stream_init failed\n");
        exit(1);
    }

    // 写 OpusHead
    unsigned char opus_header[19];
    opus_header[0] = 'O';
    opus_header[1] = 'p';
    opus_header[2] = 'u';
    opus_header[3] = 's';
    opus_header[4] = 'H';
    opus_header[5] = 'e';
    opus_header[6] = 'a';
    opus_header[7] = 'd';
    opus_header[8] = 1;
    opus_header[9] = (unsigned char)channels;
    opus_header[10] = 0;
    opus_header[11] = 0;
    opus_header[12] = 0x80;
    opus_header[13] = 0xbb;
    opus_header[14] = 0x00;
    opus_header[15] = 0x00;
    opus_header[16] = 0;
    opus_header[17] = 0;
    opus_header[18] = 0;

    ogg_packet pkt;
    pkt.packet = opus_header;
    pkt.bytes = sizeof(opus_header);
    pkt.b_o_s = 1;  // 开始流
    pkt.e_o_s = 0;
    pkt.granulepos = 0;
    pkt.packetno = packet_no++;
    ogg_stream_packetin(&ogg_os, &pkt);

    // flush header
    ogg_page og;
    while (ogg_stream_flush(&ogg_os, &og)) {
        fwrite(og.header, 1, og.header_len, fout);
        fwrite(og.body, 1, og.body_len, fout);
    }

    // 写 OpusTags 空标签
    const char* tags = "OpusTags\x00\x00\x00\x00";
    pkt.packet = (unsigned char*)tags;
    pkt.bytes = 8 + 4;
    pkt.b_o_s = 0;
    pkt.e_o_s = 0;
    pkt.granulepos = 0;
    pkt.packetno = packet_no++;
    ogg_stream_packetin(&ogg_os, &pkt);

    while (ogg_stream_flush(&ogg_os, &og)) {
        fwrite(og.header, 1, og.header_len, fout);
        fwrite(og.body, 1, og.body_len, fout);
    }
    ogg_initialized = 1;
}

// 写一帧裸 Opus
void write_opus_frame(const uint8_t* data, size_t size, int frame_size) {
    if (!ogg_initialized) return;

    ogg_packet pkt;
    pkt.packet = (unsigned char*)data;
    pkt.bytes = size;
    pkt.b_o_s = 0;
    pkt.e_o_s = 0;
    granule_pos += frame_size;
    pkt.granulepos = granule_pos;
    pkt.packetno = packet_no++;

    ogg_stream_packetin(&ogg_os, &pkt);

    ogg_page og;
    while (ogg_stream_pageout(&ogg_os, &og)) {
        fwrite(og.header, 1, og.header_len, fout);
        fwrite(og.body, 1, og.body_len, fout);
    }
}

void WebRTCClient::onAudioFrame(UINT64 customData, PFrame pFrame) {
    WebRTCClient *client = (WebRTCClient *)customData;

    // static uint64_t basePts = 0;
    // static auto startWallClock = std::chrono::steady_clock::now();

    // if (basePts == 0) {
    //     basePts = pFrame->presentationTs;
    //     startWallClock = std::chrono::steady_clock::now();
    // }

    // uint64_t deltaPts_us = (pFrame->presentationTs - basePts) / 10 / 48;
    // std::cout << "[Receiver] deltaPts_us: " << deltaPts_us << std::endl;
    // auto targetTime = startWallClock + std::chrono::microseconds(deltaPts_us);

    // auto now = std::chrono::steady_clock::now();

    // auto targetTime_us = std::chrono::duration_cast<std::chrono::microseconds>(targetTime.time_since_epoch()).count();
    // auto now_us = std::chrono::duration_cast<std::chrono::microseconds>(now.time_since_epoch()).count();
    // auto deltaUs = std::chrono::duration_cast<std::chrono::microseconds>(targetTime - now).count();

    // std::cout << "[Receiver] targetTime(us): " << targetTime_us
    //           << " now(us): " << now_us << std::endl;
    // std::cout << "[Receiver] deltaUs: " << deltaUs << std::endl;

    // 如果目标时间在未来，则睡眠到目标时间
    // if (deltaUs > 0) {
    //     std::this_thread::sleep_for(std::chrono::microseconds(deltaUs));
    // }
    // struct timespec ts_recv;

    static int frame_index = 0;  

    static auto start_time = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start_time);
    int time_index = elapsed.count() / 20;

    if(frame_index % 50 == 0){
        std::cout << "[Receiver] time_index " << time_index << " frame_index " << frame_index << std::endl;
    //     std::cout << "[Receiver] videoqueue " << videoQueue.count << " audioQueue " << audioQueue.count << std::endl;
    //     // std::string filename = "rtp-packet-num-" + std::to_string(frame_index).insert(0, 4 - std::to_string(frame_index).length(), '0');

    //     // std::cout << "[Receiver] RTP OnFrame: " << filename
    //     //         << "; size: " << pFrame->size << std::endl;
    }

    
    
    
    audioQueue_push(&audioQueue, pFrame->frameData, pFrame->size);

    if (!ogg_initialized) {
        init_ogg_file("output.opus", 2);
    }
    write_opus_frame(pFrame->frameData, pFrame->size, 960); // 960是 20ms @48kHz
    // static std::ofstream h264File("output.opus", std::ios::out | std::ios::binary | std::ios::app);
    // if (h264File.is_open()) {
    //     h264File.write(reinterpret_cast<char*>(pFrame->frameData), pFrame->size);
    // }

    ++frame_index;
}

void WebRTCClient::TouchThreadLoop() {
    std::unique_lock<std::mutex> lock(touchMutex_);

    static const uint8_t dataPackets[3][52] = {
        {0x0D, 0x51, 0x54, 0x29, 0xC9, 0x0F, 0x41, 0x89, 0x22, 0x02, 0x06, 0x31, 0xF8, 0x1B, 0x77, 0x06,
         0x21, 0x26, 0x14, 0x2F, 0x11, 0x11, 0x1C, 0x26, 0xFE, 0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
         0x05},
        {0x0D, 0x51, 0x54, 0x29, 0xC9, 0x0F, 0x41, 0x89, 0x22, 0x02, 0x06, 0x31, 0x0C, 0x1C, 0x8E, 0x06,
         0x21, 0x29, 0x14, 0x31, 0x11, 0x11, 0x23, 0x26, 0x04, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
         0x05},
        {0x0D, 0x51, 0x54, 0x29, 0xCA, 0x0F, 0x41, 0x89, 0x22, 0x02, 0x06, 0x31, 0x36, 0x1C, 0xC3, 0x06,
         0x21, 0x3D, 0x14, 0x3C, 0x11, 0x11, 0x23, 0x26, 0x05, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
         0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01,
         0x05}
    };

    while (true) {
        touchStartSend_.wait(lock, [this] { return touchCondition_; });

        std::cout << "[SenderThread] Start sending frames..." << std::endl;
        STATUS ret;
        while (1) {
            decoder->input_read();
            ret = dataChannelSend(pDataChannel_, TRUE, (PBYTE)decoder->input_dev->touch_out, sizeof(decoder->input_dev->touch_out));  // TRUE 表示是二进制数据
            ret = dataChannelSend(pDataChannel_, TRUE, (PBYTE)decoder->input_dev->mouse_out, sizeof(decoder->input_dev->mouse_out));
            ret = dataChannelSend(pDataChannel_, TRUE, (PBYTE)decoder->input_dev->keyboard_out, sizeof(decoder->input_dev->keyboard_out));

            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        touchCondition_ = false;  // 重置，防止重复触发
    }
}

void WebRTCClient::StartKeepAlive() {
    if (keepalive_thread_.joinable()) {
        return; // 已经启动
    }
    
    should_stop_keepalive_ = false;
    keepalive_thread_ = std::thread([this]() {
        std::cout << "[KEEPALIVE] Connection keepalive thread started." << std::endl;
        
        while (!should_stop_keepalive_ && connection_established_) {
            std::this_thread::sleep_for(std::chrono::seconds(5)); // 每5秒检查一次
            
            if (should_stop_keepalive_) break;
            
            // 简化的连接检查 - 只检查连接状态标志
            if (!connection_established_) {
                std::cout << "[KEEPALIVE] Connection lost, stopping keepalive." << std::endl;
                break;
            }
            
            
            // 可选：获取统计信息（如果需要的话）
            if (peer_connection_handle_) {
                PeerConnectionMetrics metrics;
                STATUS ret = peerConnectionGetMetrics(peer_connection_handle_, &metrics);
                if (ret == STATUS_SUCCESS) {
                    // 连接正常，继续监控
                } else {
                    std::cout << "[KEEPALIVE] Failed to get metrics, connection may be unstable." << std::endl;
                }
            }
        }
        
        std::cout << "[KEEPALIVE] Connection keepalive thread stopped." << std::endl;
    });
}

void WebRTCClient::StopKeepAlive() {
    should_stop_keepalive_ = true;
    connection_established_ = false;
    
    if (keepalive_thread_.joinable()) {
        std::cout << "[KEEPALIVE] Stopping keepalive thread..." << std::endl;
        keepalive_thread_.join();
        std::cout << "[KEEPALIVE] Keepalive thread stopped." << std::endl;
    }
}

