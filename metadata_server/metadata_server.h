#ifndef METADATA_SERVER_H
#define METADATA_SERVER_H

#include "../common/socket_helper.h"
#include "../common/protocol.h"
#include "../common/portable_threads.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <chrono>

struct StorageNodeInfo {
    std::string id;
    std::string ip;
    uint16_t port;
    uint64_t total_space = 0;
    uint64_t used_space = 0;
    std::chrono::steady_clock::time_point last_heartbeat;
    bool is_active = false;
    uint32_t chunk_count = 0;
};

struct ChunkInfo {
    std::string chunk_id;
    uint32_t chunk_index = 0;
    std::string checksum; // SHA-256
    std::vector<std::string> storage_nodes; // Node IDs storing this chunk
};

struct FileInfo {
    std::string filename;
    uint64_t size = 0;
    std::vector<ChunkInfo> chunks;
    bool is_complete = false; // Set to true after client completes upload

    FileInfo() : size(0), is_complete(false) {}
    FileInfo(std::string fn, uint64_t s, std::vector<ChunkInfo> c, bool ic)
        : filename(std::move(fn)), size(s), chunks(std::move(c)), is_complete(ic) {}
};

class MetadataServer {
public:
    MetadataServer();
    ~MetadataServer();

    bool init(const std::string& config_file);
    void start();
    void stop();

private:
    // Threads
    void client_listener_loop();
    void heartbeat_listener_loop();
    void failure_detector_loop();
    
    // Static helper function callbacks for PortableThread
    static void client_thread_helper(void* arg) {
        reinterpret_cast<MetadataServer*>(arg)->client_listener_loop();
    }
    static void heartbeat_thread_helper(void* arg) {
        reinterpret_cast<MetadataServer*>(arg)->heartbeat_listener_loop();
    }
    static void failure_detector_helper(void* arg) {
        reinterpret_cast<MetadataServer*>(arg)->failure_detector_loop();
    }
    
    // Connection Handlers
    void handle_client(TcpSocket socket);
    void handle_heartbeat_connection(TcpSocket socket);

    // Static helper callbacks for connection loops
    struct ClientHandlerArgs {
        MetadataServer* server;
        TcpSocket socket;
    };
    static void client_handler_helper(void* arg) {
        ClientHandlerArgs* args = reinterpret_cast<ClientHandlerArgs*>(arg);
        args->server->handle_client(std::move(args->socket));
        delete args;
    }

    struct HeartbeatHandlerArgs {
        MetadataServer* server;
        TcpSocket socket;
    };
    static void heartbeat_handler_helper(void* arg) {
        HeartbeatHandlerArgs* args = reinterpret_cast<HeartbeatHandlerArgs*>(arg);
        args->server->handle_heartbeat_connection(std::move(args->socket));
        delete args;
    }

    // Message Processing (Clients)
    void process_client_upload_req(ByteStream& req, TcpSocket& socket);
    void process_client_upload_success(ByteStream& req, TcpSocket& socket);
    void process_client_download_req(ByteStream& req, TcpSocket& socket);
    void process_client_list_req(ByteStream& req, TcpSocket& socket);
    void process_client_info_req(ByteStream& req, TcpSocket& socket);
    void process_client_storage_req(ByteStream& req, TcpSocket& socket);

    // Helper functions
    bool load_metadata();
    void save_metadata();
    std::vector<std::string> select_storage_nodes_for_chunk();
    void print_active_nodes();

    std::string m_ip;
    uint16_t m_client_port = 9000;
    uint16_t m_heartbeat_port = 9001;
    std::string m_db_file = "metadata.db";

    bool m_running = false;

    // Mutexes for thread-safe access
    PortableMutex m_metadata_mutex;
    PortableMutex m_nodes_mutex;

    // Database tables
    std::unordered_map<std::string, FileInfo> m_files;
    std::unordered_map<std::string, StorageNodeInfo> m_nodes;

    // Server listening sockets
    TcpServerSocket m_client_server_socket;
    TcpServerSocket m_heartbeat_server_socket;

    // Threads
    PortableThread m_client_thread;
    PortableThread m_heartbeat_thread;
    PortableThread m_failure_detector_thread;
};

#endif // METADATA_SERVER_H
