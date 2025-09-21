#pragma once
#include <functional>
#include <string>
#include <memory>

/**
 * @brief 信令客户端接口类 (为适配AWS C SDK修改版)
 * * 该类定义了信令客户端的通用接口，用于与您自定义的信令服务器通信。
 * 它的公共接口被修改以方便地接收来自AWS C SDK的C风格数据。
 */
class SignalingClient
{
public:
    // 消息类型枚举保持不变
    enum class MessageType
    {
        REGISTER,
        OFFER,
        ANSWER,
        CANDIDATE,
        LEAVE,
        ERROR
    };

    // 状态和消息回调函数类型保持不变
    using StateCallback = std::function<void(bool connected, const std::string &message)>;
    using MessageCallback = std::function<void(MessageType type, const std::string &message)>;

    virtual ~SignalingClient() = default;

    // Connect, Close, Register等生命周期和信息管理函数保持不变
    virtual bool Connect(const std::string &url) = 0;
    virtual void Close() = 0;
    virtual bool Register(const std::string &room_id, const std::string &client_id = "", const std::string &client_name = "") = 0;
    virtual bool IsConnected() const = 0;
    virtual std::string GetRoomId() const = 0;
    virtual std::string GetClientId() const = 0;
    virtual std::string GetClientName() const = 0;
    virtual void SetStateCallback(StateCallback callback) = 0;
    virtual void SetMessageCallback(MessageCallback callback) = 0;
    virtual bool SendLeave() = 0;

    // 【核心修改】以下三个函数的参数类型被修改，以适配C SDK

    /**
     * @brief 发送SDP Offer (适配C接口)
     * @param sdp 一个指向SDP字符串的C风格指针 (const char*)
     * @param target_id 目标客户端ID
     * @return 是否成功发送
     */
    virtual bool SendOffer(const char *sdp, const std::string &target_id = "") = 0;

    /**
     * @brief 发送SDP Answer (适配C接口)
     * @param sdp 一个指向SDP字符串的C风格指针 (const char*)
     * @param target_id 目标客户端ID
     * @return 是否成功发送
     */
    virtual bool SendAnswer(const char *sdp, const std::string &target_id = "") = 0;

    /**
     * @brief 发送ICE候选 (适配C接口)
     * @param candidate_json 一个指向包含ICE Candidate信息的JSON字符串的C风格指针
     * @param target_id 目标客户端ID
     * @return 是否成功发送
     */
    virtual bool SendCandidate(const char *candidate_json, const std::string &target_id = "") = 0;
};
