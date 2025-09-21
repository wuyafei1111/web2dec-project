#include "webrtc/webrtc_client.h"
#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include "time_debug.h"
// 定义信令服务器的地址和房间号
// const std::string DEFAULT_SIGNALING_SERVER_URL = "ws://192.168.0.119:8080"; //liang self ip
// const std::string DEFAULT_SIGNALING_SERVER_URL = "ws://192.168.0.103:8080"; // ipv4地址必须以103结尾 --- todo ------
const std::string DEFAULT_SIGNALING_SERVER_URL = "ws://192.168.0.115:8080"; // myself ip
const std::string DEFAULT_ROOM_ID = "test_room_123";
const std::string DEFAULT_CLIENT_ID ="456";
const std::string DEFAULT_CLIENT_NAME = "dhah";


struct timespec ts_recv = {0};
struct timespec ts_mpp_in = {0};
struct timespec ts_drm_in = {0};
struct timespec ts_drm_done = {0};

void print_usage(const char* prog_name)
{
    std::cerr << "Usage: " << prog_name << " [options]" << std::endl;
    std::cerr << "Options:" << std::endl;
    std::cerr << "  -s, --server URL     Signaling server URL (default: " << DEFAULT_SIGNALING_SERVER_URL << ")" << std::endl;
    std::cerr << "  -r, --room ID        Room ID to join (default: " << DEFAULT_ROOM_ID << ")" << std::endl;
    std::cerr << "  -c, --client ID      Client ID for this instance (REQUIRED, must be a number)" << std::endl; // <<--【修改】
    std::cerr << "  -n, --client NAME      Client ID for this instance (default: " << DEFAULT_CLIENT_NAME << ")" << std::endl;
    std::cerr << "  -h, --help           Show this help message" << std::endl;
}

int main(int argc, char *argv[])
{
    std::string signaling_server_url = DEFAULT_SIGNALING_SERVER_URL;
    std::string room_id = DEFAULT_ROOM_ID;
    std::string client_id = DEFAULT_CLIENT_ID;
    std::string client_name = DEFAULT_CLIENT_NAME;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "-h") || (arg == "--help")) {
            print_usage(argv[0]);
            return 0;
        } else if ((arg == "-s") || (arg == "--server")) {
            if (i + 1 < argc) { // 确保后面还有一个参数
                signaling_server_url = argv[++i];
            }
        } else if ((arg == "-r") || (arg == "--room")) {
            if (i + 1 < argc) {
                room_id = argv[++i];
            }
        } else if ((arg == "-c") || (arg == "--client")) {
            if (i + 1 < argc) {
                client_id = argv[++i];
            }
        }else if ((arg == "-n") || (arg == "--name")) {
            if (i + 1 < argc) {
                client_name = argv[++i];
            }    
        }
    }

        // --- 【核心修改】检查 Client ID 是否被提供 ---
    if (client_id.empty()) {
        std::cerr << "Error: Client ID is required." << std::endl;
        print_usage(argv[0]);
        return -1; // 错误退出
    }

    // （可选但推荐）检查 Client ID 是否是纯数字
    try {
        std::stoi(client_id);
    } catch (const std::exception& e) {
        std::cerr << "Error: Client ID must be a valid number. Provided: '" << client_id << "'" << std::endl;
        return -1;
    }

    // 打印将要使用的配置
    std::cout << "--- Configuration ---" << std::endl;
    std::cout << "Signaling Server: " << signaling_server_url << std::endl;
    std::cout << "Room ID:          " << room_id << std::endl;
    std::cout << "Client ID:        " << client_id << std::endl;
    std::cout << "---------------------" << std::endl;

    // 1. 创建WebRTCClient实例
    auto webrtc_client = std::make_unique<WebRTCClient>();

    // 2. 设置状态变化回调，用于观察P2P连接状态
    webrtc_client->SetStateChangeCallback([](const std::string &state, const std::string &description)
                                          {
        std::cout << "[STATE CHANGE] " << state << ": " << description << std::endl;
        // 当看到 "PeerConnectionState: Connected" 时，表示P2P连接成功！
        if (state == "PeerConnectionState" && description == "Connected") {
            std::cout << "****************************************" << std::endl;
            std::cout << "** P2P Connection Established! Test Success!  **" << std::endl;
            std::cout << "****************************************" << std::endl;
        } });

    // 3. 初始化WebRTCClient (这会同时初始化AWS SDK和内部的信令客户端)
    if (!webrtc_client->Initialize())
    {
        std::cerr << "Failed to initialize WebRTCClient." << std::endl;
        return -1;
    }

    // 4. 连接到信令服务器并注册
    // (我们将在下一步中把 ConnectAndRegister 函数添加到 WebRTCClient 类中)
    std::cout << "main " << client_name << std::endl;
    if (!webrtc_client->ConnectAndRegister(signaling_server_url, room_id, client_id, client_name))
    {
        std::cerr << "Failed to connect to signaling server or register." << std::endl;
        return -1;
    }

    std::cout << "Client is running. Waiting for an offer from a peer..." << std::endl;
    std::cout << "Join room '" << room_id << "' with client ID '" << client_id << "' to send an offer." << std::endl;

    // 5. 保持主线程运行，以便后台的WebSocket线程可以持续工作
    while (true)
    {
        std::this_thread::sleep_for(std::chrono::seconds(5));
    }

    return 0;
}
