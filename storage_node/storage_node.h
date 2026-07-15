#ifndef STORAGE_NODE_H
#define STORAGE_NODE_H

#include "../common/socket_helper.h"
#include "../common/protocol.h"
#include "../common/portable_threads.h"
#include <string>
#include <atomic>

class StorageNode {
public:
    StorageNode();
    ~StorageNode();

    bool init(const std::string& node_id, const std::string& config_file);
    void start();
    void stop();

private:
    void listener_loop();
    void heartbeat_loop();
    
    // Static helper function callbacks for PortableThread
    static void listener_thread_helper(void* arg) {
        reinterpret_cast<StorageNode*>(arg)->listener_loop();
    }
    static void heartbeat_thread_helper(void* arg) {
        reinterpret_cast<StorageNode*>(arg)->heartbeat_loop();
    }

    void handle_client(TcpSocket socket);
    void process_write_chunk(ByteStream& req, TcpSocket& socket);
    void process_read_chunk(ByteStream& req, TcpSocket& socket);

    // Static helper callbacks for connection loops
    struct ClientHandlerArgs {
        StorageNode* node;
        TcpSocket socket;
    };
    static void client_handler_helper(void* arg) {
        ClientHandlerArgs* args = reinterpret_cast<ClientHandlerArgs*>(arg);
        args->node->handle_client(std::move(args->socket));
        delete args;
    }

    // Helpers
    uint64_t calculate_used_space();
    bool ensure_directory_exists(const std::string& path);

    std::string m_node_id;
    std::string m_ip;
    uint16_t m_port = 0;
    std::string m_storage_dir;

    std::string m_mds_ip;
    uint16_t m_mds_heartbeat_port = 9001;

    std::atomic<bool> m_running;
    uint64_t m_total_space = 100 * 1024 * 1024; // Mock capacity: 100 MB

    TcpServerSocket m_server_socket;
    PortableThread m_listener_thread;
    PortableThread m_heartbeat_thread;
};

#endif // STORAGE_NODE_H
