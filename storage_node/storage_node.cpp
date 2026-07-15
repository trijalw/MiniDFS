#include "storage_node.h"
#include "../common/config.h"
#include "../common/logger.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <vector>
#include <cstring>
#include <chrono>

#ifdef _WIN32
    #include <windows.h>
    #include <direct.h>
#else
    #include <dirent.h>
    #include <sys/stat.h>
    #include <sys/types.h>
    #include <unistd.h>
#endif

StorageNode::StorageNode() : m_running(false) {}

StorageNode::~StorageNode() {
    stop();
}

bool StorageNode::init(const std::string& node_id, const std::string& config_file) {
    m_node_id = node_id;
    auto& config = Config::get_instance();
    if (!config.load(config_file)) {
        std::cerr << "StorageNode Init Error: Could not load config file " << config_file << std::endl;
        return false;
    }

    // Initialize Logger
    std::string log_file = config.get("LOG_FILE", "logs/minidfs.log");
    Logger::get_instance().init(log_file);

    std::string prefix = m_node_id + "_";
    for (char& c : prefix) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    m_ip = config.get(prefix + "IP", "127.0.0.1");
    m_port = static_cast<uint16_t>(config.get_int(prefix + "PORT", 0));
    m_storage_dir = config.get(prefix + "DIR", "storage/" + m_node_id);

    m_mds_ip = config.get("METADATA_SERVER_IP", "127.0.0.1");
    m_mds_heartbeat_port = static_cast<uint16_t>(config.get_int("HEARTBEAT_PORT", 9001));

    if (m_port == 0) {
        Logger::get_instance().error("Invalid configuration for storage node " + m_node_id);
        return false;
    }

    Logger::get_instance().info("Initializing Storage Node '" + m_node_id + "' on IP: " + m_ip + " Port: " + std::to_string(m_port));

    // Ensure storage directory exists
    if (!ensure_directory_exists(m_storage_dir)) {
        Logger::get_instance().error("Failed to create storage directory: " + m_storage_dir);
        return false;
    }

    return true;
}

void StorageNode::start() {
    if (!init_network()) {
        Logger::get_instance().error("Failed to initialize networking subsystem");
        return;
    }

    m_running = true;

    // Start local server socket for client reads/writes
    if (!m_server_socket.listen_on(m_port, "0.0.0.0")) {
        Logger::get_instance().error("Failed to bind storage node listener on port " + std::to_string(m_port));
        return;
    }

    Logger::get_instance().info("Storage Node '" + m_node_id + "' running. Listening for clients.");

    m_listener_thread.start(&StorageNode::listener_thread_helper, this);
    m_heartbeat_thread.start(&StorageNode::heartbeat_thread_helper, this);
}

void StorageNode::stop() {
    if (!m_running) return;

    Logger::get_instance().info("Stopping Storage Node '" + m_node_id + "'...");
    m_running = false;

    m_server_socket.close_socket();

    if (m_listener_thread.joinable()) m_listener_thread.join();
    if (m_heartbeat_thread.joinable()) m_heartbeat_thread.join();

    cleanup_network();
    Logger::get_instance().info("Storage Node '" + m_node_id + "' stopped.");
}

void StorageNode::listener_loop() {
    while (m_running) {
        TcpSocket client_socket;
        if (m_server_socket.accept_client(client_socket)) {
            Logger::get_instance().info("Client connected to storage node.");
            PortableThread handler;
            handler.start(&StorageNode::client_handler_helper, new ClientHandlerArgs{this, std::move(client_socket)});
            handler.detach();
        }
    }
}

void StorageNode::heartbeat_loop() {
    while (m_running) {
        TcpSocket mds_socket;
        Logger::get_instance().info("Connecting to Metadata Server heartbeat port " + std::to_string(m_mds_heartbeat_port) + "...");
        
        if (!mds_socket.connect_to(m_mds_ip, m_mds_heartbeat_port)) {
            Logger::get_instance().warn("Failed to connect to Metadata Server. Retrying in 5 seconds...");
            portable_sleep(5);
            continue;
        }

        Logger::get_instance().info("Connected to Metadata Server. Registering node...");

        // Send registration
        ByteStream reg_stream;
        reg_stream.write_string(m_node_id);
        reg_stream.write_string(m_ip);
        reg_stream.write_uint16(m_port);
        reg_stream.write_uint64(m_total_space);
        reg_stream.write_uint64(calculate_used_space());

        MsgHeader reg_header{MDFS_MAGIC, MSG_REGISTER_NODE, static_cast<uint32_t>(reg_stream.data.size())};
        if (!mds_socket.send_all(&reg_header, sizeof(reg_header)) || 
            !mds_socket.send_all(reg_stream.data.data(), reg_stream.data.size())) {
            Logger::get_instance().error("Failed to send node registration.");
            continue;
        }

        // Wait for registration response
        MsgHeader reg_resp_header;
        if (!mds_socket.recv_all(&reg_resp_header, sizeof(reg_resp_header))) {
            Logger::get_instance().error("Failed to receive registration response header.");
            continue;
        }

        std::vector<uint8_t> payload(reg_resp_header.payload_size);
        if (reg_resp_header.payload_size > 0) {
            mds_socket.recv_all(payload.data(), reg_resp_header.payload_size);
        }

        if (reg_resp_header.msg_type != MSG_REGISTER_NODE_RESP) {
            Logger::get_instance().error("Registration rejected by Metadata Server.");
            continue;
        }

        Logger::get_instance().info("Node registered successfully. Starting periodic heartbeat (5s).");

        // Loop to send heartbeats every 5 seconds
        while (m_running) {
            portable_sleep(5);
            if (!m_running) break;

            ByteStream hb_stream;
            hb_stream.write_string(m_node_id);
            hb_stream.write_uint64(m_total_space);
            hb_stream.write_uint64(calculate_used_space());

            MsgHeader hb_header{MDFS_MAGIC, MSG_HEARTBEAT, static_cast<uint32_t>(hb_stream.data.size())};
            
            if (!mds_socket.send_all(&hb_header, sizeof(hb_header)) ||
                !mds_socket.send_all(hb_stream.data.data(), hb_stream.data.size())) {
                Logger::get_instance().warn("Failed to send heartbeat. Disconnected.");
                break;
            }

            MsgHeader hb_resp_header;
            if (!mds_socket.recv_all(&hb_resp_header, sizeof(hb_resp_header))) {
                Logger::get_instance().warn("Failed to receive heartbeat ACK.");
                break;
            }

            std::vector<uint8_t> ack_payload(hb_resp_header.payload_size);
            if (hb_resp_header.payload_size > 0) {
                mds_socket.recv_all(ack_payload.data(), hb_resp_header.payload_size);
            }
        }
    }
}

void StorageNode::handle_client(TcpSocket socket) {
    while (m_running) {
        MsgHeader header;
        if (!socket.recv_all(&header, sizeof(header))) {
            break; // Client disconnected
        }

        if (header.magic != MDFS_MAGIC) {
            Logger::get_instance().warn("Invalid packet magic from client.");
            break;
        }

        std::vector<uint8_t> payload(header.payload_size);
        if (header.payload_size > 0) {
            if (!socket.recv_all(payload.data(), header.payload_size)) {
                Logger::get_instance().warn("Failed to read payload from client.");
                break;
            }
        }

        ByteStream req(payload);

        switch (header.msg_type) {
            case MSG_WRITE_CHUNK:
                process_write_chunk(req, socket);
                break;
            case MSG_READ_CHUNK:
                process_read_chunk(req, socket);
                break;
            default:
                Logger::get_instance().warn("Storage Node: Unknown message type " + std::to_string(header.msg_type));
                break;
        }
    }
}

void StorageNode::process_write_chunk(ByteStream& req, TcpSocket& socket) {
    std::string chunk_id = req.read_string();
    uint32_t size = req.read_uint32();
    std::string checksum = req.read_string();

    Logger::get_instance().info("Received Write Chunk: " + chunk_id + " Size: " + std::to_string(size) + " Checksum: " + checksum);

    std::vector<uint8_t> chunk_data(size);
    if (!req.read_bytes(chunk_data.data(), size)) {
        Logger::get_instance().error("Failed to parse chunk data from payload.");
        ByteStream resp;
        resp.write_uint8(1); // Status: Error
        MsgHeader resp_hdr{MDFS_MAGIC, MSG_WRITE_CHUNK_RESP, static_cast<uint32_t>(resp.data.size())};
        socket.send_all(&resp_hdr, sizeof(resp_hdr));
        socket.send_all(resp.data.data(), resp.data.size());
        return;
    }

    std::string chunk_path = m_storage_dir + "/" + chunk_id + ".chunk";
    std::string meta_path = m_storage_dir + "/" + chunk_id + ".meta";

    // Write chunk file (binary)
    std::ofstream chunk_file(chunk_path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!chunk_file.is_open()) {
        Logger::get_instance().error("Failed to create chunk file: " + chunk_path);
        ByteStream resp;
        resp.write_uint8(1); // Error
        MsgHeader resp_hdr{MDFS_MAGIC, MSG_WRITE_CHUNK_RESP, static_cast<uint32_t>(resp.data.size())};
        socket.send_all(&resp_hdr, sizeof(resp_hdr));
        socket.send_all(resp.data.data(), resp.data.size());
        return;
    }
    chunk_file.write(reinterpret_cast<const char*>(chunk_data.data()), size);
    chunk_file.close();

    // Write checksum file (text)
    std::ofstream meta_file(meta_path, std::ios::out | std::ios::trunc);
    if (meta_file.is_open()) {
        meta_file << checksum << std::endl;
        meta_file.close();
    }

    Logger::get_instance().info("Saved chunk " + chunk_id + " to disk.");

    ByteStream resp;
    resp.write_uint8(0); // OK
    MsgHeader resp_hdr{MDFS_MAGIC, MSG_WRITE_CHUNK_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_hdr, sizeof(resp_hdr));
    socket.send_all(resp.data.data(), resp.data.size());
}

void StorageNode::process_read_chunk(ByteStream& req, TcpSocket& socket) {
    std::string chunk_id = req.read_string();
    Logger::get_instance().info("Received Read Chunk Request for " + chunk_id);

    std::string chunk_path = m_storage_dir + "/" + chunk_id + ".chunk";
    std::string meta_path = m_storage_dir + "/" + chunk_id + ".meta";

    std::ifstream chunk_file(chunk_path, std::ios::in | std::ios::binary | std::ios::ate);
    std::ifstream meta_file(meta_path);

    ByteStream resp;
    if (!chunk_file.is_open() || !meta_file.is_open()) {
        Logger::get_instance().error("Chunk " + chunk_id + " not found on disk.");
        resp.write_uint8(1); // Status: Error (not found)
    } else {
        uint32_t size = static_cast<uint32_t>(chunk_file.tellg());
        chunk_file.seekg(0, std::ios::beg);

        std::vector<uint8_t> chunk_data(size);
        chunk_file.read(reinterpret_cast<char*>(chunk_data.data()), size);
        chunk_file.close();

        std::string checksum;
        meta_file >> checksum;
        meta_file.close();

        resp.write_uint8(0); // Status: Success
        resp.write_string(checksum);
        resp.write_uint32(size);
        resp.write_bytes(chunk_data.data(), size);
    }

    MsgHeader resp_hdr{MDFS_MAGIC, MSG_READ_CHUNK_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_hdr, sizeof(resp_hdr));
    socket.send_all(resp.data.data(), resp.data.size());
}

uint64_t StorageNode::calculate_used_space() {
    uint64_t size = 0;
#ifdef _WIN32
    std::string search_path = m_storage_dir + "\\*";
    WIN32_FIND_DATAA fd;
    HANDLE hFind = FindFirstFileA(search_path.c_str(), &fd);
    if (hFind != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                uint64_t file_size = fd.nFileSizeHigh;
                file_size <<= 32;
                file_size |= fd.nFileSizeLow;
                size += file_size;
            }
        } while (FindNextFileA(hFind, &fd));
        FindClose(hFind);
    }
#else
    DIR* dp = opendir(m_storage_dir.c_str());
    if (dp != nullptr) {
        struct dirent* entry;
        while ((entry = readdir(dp)) != nullptr) {
            std::string filename = entry->d_name;
            if (filename != "." && filename != "..") {
                std::string full_path = m_storage_dir + "/" + filename;
                struct stat st;
                if (stat(full_path.c_str(), &st) == 0) {
                    if (S_ISREG(st.st_mode)) {
                        size += st.st_size;
                    }
                }
            }
        }
        closedir(dp);
    }
#endif
    return size;
}

bool StorageNode::ensure_directory_exists(const std::string& path) {
    size_t pos = 0;
    do {
        pos = path.find_first_of("/\\", pos + 1);
        std::string sub_path = path.substr(0, pos);
#ifdef _WIN32
        _mkdir(sub_path.c_str());
#else
        mkdir(sub_path.c_str(), 0777);
#endif
    } while (pos != std::string::npos);
    return true;
}
