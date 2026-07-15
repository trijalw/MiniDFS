#ifndef CLIENT_H
#define CLIENT_H

#include "../common/socket_helper.h"
#include "../common/protocol.h"
#include <string>
#include <vector>

struct ClientReplicaNode {
    std::string id;
    std::string ip;
    uint16_t port;
    bool is_active;
};

struct ClientChunkInfo {
    std::string chunk_id;
    uint32_t chunk_index;
    std::string checksum;
    std::vector<ClientReplicaNode> replicas;
};

class Client {
public:
    Client();
    ~Client();

    bool init(const std::string& config_file);
    
    void upload_file(const std::string& local_filepath);
    void download_file(const std::string& filename, const std::string& local_destpath = "");
    void list_files();
    void file_info(const std::string& filename);
    void storage_info();

private:
    bool connect_to_mds(TcpSocket& socket);
    std::string get_basename(const std::string& path);
    void print_progress(uint32_t current, uint32_t total);

    // Write chunk helper with retries
    bool write_chunk_to_node(const std::string& ip, uint16_t port, const std::string& chunk_id, 
                             const std::vector<uint8_t>& data, const std::string& checksum);

    // Read chunk helper
    bool read_chunk_from_node(const std::string& ip, uint16_t port, const std::string& chunk_id,
                              std::vector<uint8_t>& data, std::string& checksum);

    std::string m_mds_ip;
    uint16_t m_mds_port = 9000;
};

#endif // CLIENT_H
