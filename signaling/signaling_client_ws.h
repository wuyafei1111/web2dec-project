#pragma once
#include "signaling_client.h"
#include <libwebsockets.h>
#include <json/json.h>
#include <thread>
#include <mutex>
#include <queue>
#include <atomic>
#include <unordered_map>

/**
 * @brief 基于WebSocket的信令客户端实现 (为适配AWS C SDK修改版)
 * * 该类实现了SignalingClient接口，使用libwebsockets库
 * 与WebSocket信令服务器通信
 */
class WebSocketSignalingClient : public SignalingClient
{
public:
    WebSocketSignalingClient();
    ~WebSocketSignalingClient() override;

    // --- SignalingClient接口实现 ---

    // [无改动] 生命周期和状态管理
    bool Connect(const std::string &url) override;
    void Close() override;
    bool Register(const std::string &room_id, const std::string &client_id = "", const std::string &client_name = "") override;
    bool SendLeave() override;
    void SetStateCallback(StateCallback callback) override;
    void SetMessageCallback(MessageCallback callback) override;
    bool IsConnected() const override;
    std::string GetRoomId() const override;
    std::string GetClientId() const override;
    std::string GetClientName() const override;

    // 【核心修改】重写(override)基类中被修改的函数

    /**
     * @brief 发送SDP Offer (实现适配C接口的版本)
     */
    bool SendOffer(const char *sdp, const std::string &target_id = "") override;

    /**
     * @brief 发送SDP Answer (实现适配C接口的版本)
     */
    bool SendAnswer(const char *sdp, const std::string &target_id = "") override;

    /**
     * @brief 发送ICE候选 (实现适配C接口的版本)
     */
    bool SendCandidate(const char *candidate_json, const std::string &target_id = "") override;

private:
    /**
     * @brief 消息结构体
     * [无改动] 内部依然使用Json::Value来处理，更方便
     */
    struct Message
    {
        MessageType type;
        Json::Value content;
        std::string target_id;
    };

    // [无改动] 所有私有方法和成员变量保持不变
    // 它们的实现细节被完美地封装起来了

    bool StartWebSocketThread();
    void StopWebSocketThread();
    bool ParseServerUrl(const std::string &url);
    bool CreateWebSocketConnection();

    // 这个私有SendMessage现在是内部实现细节
    bool SendMessage(MessageType type, const Json::Value &content, const std::string &target_id = "");

    void HandleReceivedMessage(const std::string &message);
    void TryReconnect();

    static int WebSocketCallback(struct lws *wsi, enum lws_callback_reasons reason,
                                 void *user, void *in, size_t len);
    static std::string MessageTypeToString(MessageType type);
    static MessageType StringToMessageType(const std::string &type_str);

    // WebSocket相关
    std::string scheme_;
    std::string host_;
    int port_;
    std::string path_;
    struct lws_context *context_;
    struct lws *websocket_connection_;
    struct lws_protocols protocols_[2];
    std::thread websocket_thread_;
    std::atomic<bool> should_exit_;

    // 连接状态
    std::atomic<bool> is_connected_;
    std::atomic<bool> is_connecting_;
    std::atomic<bool> should_reconnect_;
    int reconnect_attempts_;
    static const int max_reconnect_attempts_ = 5;

    // 消息队列
    std::queue<Message> message_queue_;
    std::mutex message_queue_mutex_;

    // 房间和客户端信息
    std::string room_id_;
    std::string client_id_;
    std::string client_name_;
    
    mutable std::mutex info_mutex_;

    // 回调函数
    StateCallback state_callback_;
    MessageCallback message_callback_;
    std::mutex callback_mutex_;

 
};