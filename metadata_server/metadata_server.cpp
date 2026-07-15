#include "metadata_server.h"
#include "../common/config.h"
#include "../common/logger.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <thread>

MetadataServer::MetadataServer() : m_running(false) {}

MetadataServer::~MetadataServer() {
    stop();
}

bool MetadataServer::init(const std::string& config_file) {
    auto& config = Config::get_instance();
    if (!config.load(config_file)) {
        std::cerr << "MetadataServer Init Error: Could not load config file " << config_file << std::endl;
        return false;
    }

    // Initialize Logger
    std::string log_file = config.get("LOG_FILE", "logs/minidfs.log");
    Logger::get_instance().init(log_file);

    m_ip = config.get("METADATA_SERVER_IP", "127.0.0.1");
    m_client_port = static_cast<uint16_t>(config.get_int("METADATA_SERVER_PORT", 9000));
    m_heartbeat_port = static_cast<uint16_t>(config.get_int("HEARTBEAT_PORT", 9001));
    m_db_file = config.get("METADATA_DB", "metadata.db");

    Logger::get_instance().info("Initializing Metadata Server on IP: " + m_ip + " Ports: Client=" + std::to_string(m_client_port) + ", Heartbeat=" + std::to_string(m_heartbeat_port));

    // Pre-populate configured storage nodes
    for (int i = 1; i <= 3; ++i) {
        std::string prefix = "NODE" + std::to_string(i) + "_";
        std::string id = config.get(prefix + "ID");
        std::string ip = config.get(prefix + "IP");
        int port = config.get_int(prefix + "PORT", 0);
        std::string dir = config.get(prefix + "DIR");

        if (!id.empty() && !ip.empty() && port != 0) {
            StorageNodeInfo node;
            node.id = id;
            node.ip = ip;
            node.port = static_cast<uint16_t>(port);
            node.is_active = false;
            node.last_heartbeat = std::chrono::steady_clock::now() - std::chrono::hours(1); // Long time ago
            node.chunk_count = 0;

            m_nodes[id] = node;
            Logger::get_instance().info("Configured Storage Node: " + id + " (" + ip + ":" + std::to_string(port) + ")");
        }
    }

    // Load persisted metadata
    if (!load_metadata()) {
        Logger::get_instance().error("Failed to load metadata database");
        return false;
    }
    Logger::get_instance().info("Successfully loaded metadata database. Loaded " + std::to_string(m_files.size()) + " files.");

    return true;
}

void MetadataServer::start() {
    if (!init_network()) {
        Logger::get_instance().error("Failed to initialize networking subsystem");
        return;
    }

    m_running = true;

    // Start client listening socket
    if (!m_client_server_socket.listen_on(m_client_port, "0.0.0.0")) {
        Logger::get_instance().error("Failed to bind client listener on port " + std::to_string(m_client_port));
        return;
    }

    // Start heartbeat listening socket
    if (!m_heartbeat_server_socket.listen_on(m_heartbeat_port, "0.0.0.0")) {
        Logger::get_instance().error("Failed to bind heartbeat listener on port " + std::to_string(m_heartbeat_port));
        return;
    }

    Logger::get_instance().info("Metadata Server running. Listening for clients and storage nodes.");

    // Launch worker threads
    m_client_thread.start(&MetadataServer::client_thread_helper, this);
    m_heartbeat_thread.start(&MetadataServer::heartbeat_thread_helper, this);
    m_failure_detector_thread.start(&MetadataServer::failure_detector_helper, this);
}

void MetadataServer::stop() {
    if (!m_running) return;
    
    Logger::get_instance().info("Stopping Metadata Server...");
    m_running = false;

    m_client_server_socket.close_socket();
    m_heartbeat_server_socket.close_socket();

    if (m_client_thread.joinable()) m_client_thread.join();
    if (m_heartbeat_thread.joinable()) m_heartbeat_thread.join();
    if (m_failure_detector_thread.joinable()) m_failure_detector_thread.join();

    cleanup_network();
    Logger::get_instance().info("Metadata Server stopped.");
}

void MetadataServer::client_listener_loop() {
    while (m_running) {
        TcpSocket client_socket;
        if (m_client_server_socket.accept_client(client_socket)) {
            Logger::get_instance().info("New client connected.");
            PortableThread handler;
            handler.start(&MetadataServer::client_handler_helper, new ClientHandlerArgs{this, std::move(client_socket)});
            handler.detach();
        }
    }
}

void MetadataServer::heartbeat_listener_loop() {
    while (m_running) {
        TcpSocket node_socket;
        if (m_heartbeat_server_socket.accept_client(node_socket)) {
            PortableThread handler;
            handler.start(&MetadataServer::heartbeat_handler_helper, new HeartbeatHandlerArgs{this, std::move(node_socket)});
            handler.detach();
        }
    }
}

void MetadataServer::failure_detector_loop() {
    while (m_running) {
        portable_sleep(2);
        
        PortableLockGuard lock(m_nodes_mutex);
        auto now = std::chrono::steady_clock::now();
        for (auto& pair : m_nodes) {
            StorageNodeInfo& node = pair.second;
            if (node.is_active) {
                auto seconds_since_hb = std::chrono::duration_cast<std::chrono::seconds>(now - node.last_heartbeat).count();
                if (seconds_since_hb > 15) {
                    node.is_active = false;
                    Logger::get_instance().warn("Storage Node '" + node.id + "' failed! No heartbeat for " + std::to_string(seconds_since_hb) + " seconds.");
                }
            }
        }
    }
}

void MetadataServer::handle_client(TcpSocket socket) {
    while (m_running) {
        MsgHeader header;
        if (!socket.recv_all(&header, sizeof(header))) {
            Logger::get_instance().info("Client disconnected.");
            break;
        }

        if (header.magic != MDFS_MAGIC) {
            Logger::get_instance().warn("Invalid packet magic from client.");
            break;
        }

        std::vector<uint8_t> payload(header.payload_size);
        if (header.payload_size > 0) {
            if (!socket.recv_all(payload.data(), header.payload_size)) {
                Logger::get_instance().warn("Failed to read complete payload from client.");
                break;
            }
        }

        ByteStream req(payload);

        switch (header.msg_type) {
            case MSG_UPLOAD_REQ:
                process_client_upload_req(req, socket);
                break;
            case MSG_UPLOAD_SUCCESS:
                process_client_upload_success(req, socket);
                break;
            case MSG_DOWNLOAD_REQ:
                process_client_download_req(req, socket);
                break;
            case MSG_LIST_REQ:
                process_client_list_req(req, socket);
                break;
            case MSG_INFO_REQ:
                process_client_info_req(req, socket);
                break;
            case MSG_STORAGE_REQ:
                process_client_storage_req(req, socket);
                break;
            default:
                Logger::get_instance().warn("Unknown message type received: " + std::to_string(header.msg_type));
                break;
        }
    }
}

void MetadataServer::handle_heartbeat_connection(TcpSocket socket) {
    std::string registered_node_id = "";
    Logger::get_instance().info("Heartbeat connection established.");

    while (m_running) {
        MsgHeader header;
        if (!socket.recv_all(&header, sizeof(header))) {
            Logger::get_instance().info("Heartbeat connection closed by storage node " + (registered_node_id.empty() ? "" : "'" + registered_node_id + "'") + ".");
            break;
        }

        if (header.magic != MDFS_MAGIC) {
            Logger::get_instance().warn("Invalid packet magic in heartbeat.");
            break;
        }

        std::vector<uint8_t> payload(header.payload_size);
        if (header.payload_size > 0) {
            if (!socket.recv_all(payload.data(), header.payload_size)) {
                Logger::get_instance().warn("Failed to read heartbeat payload.");
                break;
            }
        }

        ByteStream req(payload);
        ByteStream resp;

        if (header.msg_type == MSG_REGISTER_NODE) {
            std::string id = req.read_string();
            std::string ip = req.read_string();
            uint16_t port = req.read_uint16();
            uint64_t total_space = req.read_uint64();
            uint64_t used_space = req.read_uint64();

            {
                PortableLockGuard lock(m_nodes_mutex);
                registered_node_id = id;
                auto& node = m_nodes[id];
                node.id = id;
                node.ip = ip;
                node.port = port;
                node.total_space = total_space;
                node.used_space = used_space;
                node.last_heartbeat = std::chrono::steady_clock::now();
                node.is_active = true;
            }

            Logger::get_instance().info("Registered Storage Node '" + id + "' (" + ip + ":" + std::to_string(port) + ") [Total: " + std::to_string(total_space / (1024 * 1024)) + "MB, Used: " + std::to_string(used_space / (1024 * 1024)) + "MB]");

            resp.write_uint8(0); // OK
            MsgHeader resp_header{MDFS_MAGIC, MSG_REGISTER_NODE_RESP, static_cast<uint32_t>(resp.data.size())};
            socket.send_all(&resp_header, sizeof(resp_header));
            socket.send_all(resp.data.data(), resp.data.size());

        } else if (header.msg_type == MSG_HEARTBEAT) {
            std::string id = req.read_string();
            uint64_t total_space = req.read_uint64();
            uint64_t used_space = req.read_uint64();

            {
                PortableLockGuard lock(m_nodes_mutex);
                auto it = m_nodes.find(id);
                if (it != m_nodes.end()) {
                    it->second.total_space = total_space;
                    it->second.used_space = used_space;
                    it->second.last_heartbeat = std::chrono::steady_clock::now();
                    it->second.is_active = true;
                }
            }

            resp.write_uint8(0); // OK
            MsgHeader resp_header{MDFS_MAGIC, MSG_HEARTBEAT_RESP, static_cast<uint32_t>(resp.data.size())};
            socket.send_all(&resp_header, sizeof(resp_header));
            socket.send_all(resp.data.data(), resp.data.size());
        }
    }

    // If connection dropped, mark immediately as inactive
    if (!registered_node_id.empty()) {
        PortableLockGuard lock(m_nodes_mutex);
        auto it = m_nodes.find(registered_node_id);
        if (it != m_nodes.end()) {
            it->second.is_active = false;
            Logger::get_instance().warn("Storage Node '" + registered_node_id + "' connection closed. Marked as inactive.");
        }
    }
}

void MetadataServer::process_client_upload_req(ByteStream& req, TcpSocket& socket) {
    std::string filename = req.read_string();
    uint64_t filesize = req.read_uint64();

    Logger::get_instance().info("Received Upload Request for file '" + filename + "' (" + std::to_string(filesize) + " bytes)");

    PortableLockGuard lock(m_metadata_mutex);

    // Calculate number of chunks (1 MB size)
    const uint64_t chunk_size = 1024 * 1024;
    uint32_t num_chunks = static_cast<uint32_t>((filesize + chunk_size - 1) / chunk_size);
    if (filesize == 0) num_chunks = 0;

    FileInfo file_info;
    file_info.filename = filename;
    file_info.size = filesize;
    file_info.is_complete = false;

    bool allocation_success = true;
    for (uint32_t i = 0; i < num_chunks; ++i) {
        std::vector<std::string> allocated_nodes = select_storage_nodes_for_chunk();
        if (allocated_nodes.size() < 2) {
            allocation_success = false;
            break;
        }

        ChunkInfo chunk;
        chunk.chunk_id = filename + "_chunk_" + std::to_string(i);
        chunk.chunk_index = i;
        chunk.checksum = ""; // Client calculates checksum and updates later
        chunk.storage_nodes = allocated_nodes;

        file_info.chunks.push_back(chunk);
    }

    ByteStream resp;
    if (!allocation_success) {
        Logger::get_instance().error("Failed to allocate storage nodes for '" + filename + "' (insufficient active nodes)");
        resp.write_uint8(1); // Status: Error (not enough active nodes)
    } else {
        // Save temp file info
        m_files[filename] = file_info;

        resp.write_uint8(0); // Status: Success
        resp.write_uint32(num_chunks);
        for (const auto& chunk : file_info.chunks) {
            resp.write_string(chunk.chunk_id);
            resp.write_uint32(chunk.chunk_index);
            resp.write_uint32(static_cast<uint32_t>(chunk.storage_nodes.size()));
            for (const auto& node_id : chunk.storage_nodes) {
                // Get node IP and Port
                PortableLockGuard n_lock(m_nodes_mutex);
                auto& node = m_nodes[node_id];
                resp.write_string(node.id);
                resp.write_string(node.ip);
                resp.write_uint16(node.port);
            }
        }
    }

    MsgHeader resp_header{MDFS_MAGIC, MSG_UPLOAD_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_header, sizeof(resp_header));
    socket.send_all(resp.data.data(), resp.data.size());
}

void MetadataServer::process_client_upload_success(ByteStream& req, TcpSocket& socket) {
    std::string filename = req.read_string();
    uint32_t num_chunks = req.read_uint32();

    Logger::get_instance().info("Client reports Upload Success for '" + filename + "' with " + std::to_string(num_chunks) + " chunks");

    PortableLockGuard lock(m_metadata_mutex);
    auto it = m_files.find(filename);
    
    ByteStream resp;
    if (it != m_files.end() && it->second.chunks.size() == num_chunks) {
        // Update chunk checksums from client report
        for (uint32_t i = 0; i < num_chunks; ++i) {
            std::string chunk_id = req.read_string();
            std::string checksum = req.read_string();
            if (i < it->second.chunks.size() && it->second.chunks[i].chunk_id == chunk_id) {
                it->second.chunks[i].checksum = checksum;
            }
        }

        it->second.is_complete = true;
        save_metadata();
        resp.write_uint8(0); // OK
        Logger::get_instance().info("Committed file '" + filename + "' to database.");
    } else {
        resp.write_uint8(1); // Error
        Logger::get_instance().error("Upload success report mismatch for file '" + filename + "'");
    }

    MsgHeader resp_header{MDFS_MAGIC, MSG_UPLOAD_SUCCESS_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_header, sizeof(resp_header));
    socket.send_all(resp.data.data(), resp.data.size());
}

void MetadataServer::process_client_download_req(ByteStream& req, TcpSocket& socket) {
    std::string filename = req.read_string();
    Logger::get_instance().info("Received Download Request for file '" + filename + "'");

    PortableLockGuard lock(m_metadata_mutex);
    auto it = m_files.find(filename);

    ByteStream resp;
    if (it == m_files.end() || !it->second.is_complete) {
        Logger::get_instance().error("Download fail: file '" + filename + "' not found or incomplete");
        resp.write_uint8(1); // Error: Not found
    } else {
        resp.write_uint8(0); // Success
        resp.write_uint64(it->second.size);
        resp.write_uint32(static_cast<uint32_t>(it->second.chunks.size()));

        for (const auto& chunk : it->second.chunks) {
            resp.write_string(chunk.chunk_id);
            resp.write_uint32(chunk.chunk_index);
            resp.write_string(chunk.checksum);
            resp.write_uint32(static_cast<uint32_t>(chunk.storage_nodes.size()));

            for (const auto& node_id : chunk.storage_nodes) {
                PortableLockGuard n_lock(m_nodes_mutex);
                auto& node = m_nodes[node_id];
                resp.write_string(node.id);
                resp.write_string(node.ip);
                resp.write_uint16(node.port);
                resp.write_uint8(node.is_active ? 1 : 0);
            }
        }
    }

    MsgHeader resp_header{MDFS_MAGIC, MSG_DOWNLOAD_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_header, sizeof(resp_header));
    socket.send_all(resp.data.data(), resp.data.size());
}

void MetadataServer::process_client_list_req(ByteStream& /*req*/, TcpSocket& socket) {
    Logger::get_instance().info("Received List Request");
    PortableLockGuard lock(m_metadata_mutex);

    std::vector<FileInfo> complete_files;
    for (const auto& pair : m_files) {
        if (pair.second.is_complete) {
            complete_files.push_back(pair.second);
        }
    }

    ByteStream resp;
    resp.write_uint32(static_cast<uint32_t>(complete_files.size()));
    for (const auto& f : complete_files) {
        resp.write_string(f.filename);
        resp.write_uint64(f.size);
    }

    MsgHeader resp_header{MDFS_MAGIC, MSG_LIST_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_header, sizeof(resp_header));
    socket.send_all(resp.data.data(), resp.data.size());
}

void MetadataServer::process_client_info_req(ByteStream& req, TcpSocket& socket) {
    std::string filename = req.read_string();
    Logger::get_instance().info("Received Info Request for '" + filename + "'");

    PortableLockGuard lock(m_metadata_mutex);
    auto it = m_files.find(filename);

    ByteStream resp;
    if (it == m_files.end() || !it->second.is_complete) {
        resp.write_uint8(1); // Error
    } else {
        resp.write_uint8(0); // OK
        resp.write_string(it->second.filename);
        resp.write_uint64(it->second.size);
        resp.write_uint32(static_cast<uint32_t>(it->second.chunks.size()));

        for (const auto& chunk : it->second.chunks) {
            resp.write_string(chunk.chunk_id);
            resp.write_uint32(chunk.chunk_index);
            resp.write_string(chunk.checksum);
            resp.write_uint32(static_cast<uint32_t>(chunk.storage_nodes.size()));
            for (const auto& node_id : chunk.storage_nodes) {
                resp.write_string(node_id);
            }
        }
    }

    MsgHeader resp_header{MDFS_MAGIC, MSG_INFO_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_header, sizeof(resp_header));
    socket.send_all(resp.data.data(), resp.data.size());
}

void MetadataServer::process_client_storage_req(ByteStream& /*req*/, TcpSocket& socket) {
    Logger::get_instance().info("Received Storage Info Request");
    PortableLockGuard lock(m_nodes_mutex);

    ByteStream resp;
    resp.write_uint32(static_cast<uint32_t>(m_nodes.size()));
    for (const auto& pair : m_nodes) {
        const auto& node = pair.second;
        resp.write_string(node.id);
        resp.write_string(node.ip);
        resp.write_uint16(node.port);
        resp.write_uint8(node.is_active ? 1 : 0);
        resp.write_uint64(node.total_space);
        resp.write_uint64(node.used_space);
        resp.write_uint32(node.chunk_count);
    }

    MsgHeader resp_header{MDFS_MAGIC, MSG_STORAGE_RESP, static_cast<uint32_t>(resp.data.size())};
    socket.send_all(&resp_header, sizeof(resp_header));
    socket.send_all(resp.data.data(), resp.data.size());
}

std::vector<std::string> MetadataServer::select_storage_nodes_for_chunk() {
    PortableLockGuard lock(m_nodes_mutex);
    std::vector<StorageNodeInfo*> active_nodes;
    for (auto& pair : m_nodes) {
        if (pair.second.is_active) {
            active_nodes.push_back(&pair.second);
        }
    }

    if (active_nodes.size() < 2) {
        return {};
    }

    // Load Balance: sort by number of chunks first, then by used space
    std::sort(active_nodes.begin(), active_nodes.end(), [](const StorageNodeInfo* a, const StorageNodeInfo* b) {
        if (a->chunk_count != b->chunk_count) {
            return a->chunk_count < b->chunk_count;
        }
        return a->used_space < b->used_space;
    });

    // Allocate the two least loaded nodes
    active_nodes[0]->chunk_count++;
    active_nodes[1]->chunk_count++;

    return {active_nodes[0]->id, active_nodes[1]->id};
}

bool MetadataServer::load_metadata() {
    PortableLockGuard lock(m_metadata_mutex);
    std::ifstream file(m_db_file);
    if (!file.is_open()) {
        return true; // No file is fine, starts empty
    }

    m_files.clear();
    std::string line;
    FileInfo* current_file = nullptr;

    while (std::getline(file, line)) {
        if (line.empty() || line[0] == '#') continue;

        std::vector<std::string> tokens;
        std::stringstream ss(line);
        std::string token;
        while (std::getline(ss, token, '|')) {
            tokens.push_back(token);
        }

        if (tokens.empty()) continue;

        if (tokens[0] == "FILE") {
            if (tokens.size() < 4) continue;
            std::string filename = tokens[1];
            uint64_t size = std::stoull(tokens[2]);
            bool is_complete = (tokens[3] == "1");

            m_files[filename] = FileInfo{filename, size, {}, is_complete};
            current_file = &m_files[filename];
        } else if (tokens[0] == "CHUNK") {
            if (!current_file) continue;
            if (tokens.size() < 5) continue;

            ChunkInfo chunk;
            chunk.chunk_id = tokens[1];
            chunk.chunk_index = std::stoul(tokens[2]);
            chunk.checksum = tokens[3];

            std::stringstream rss(tokens[4]);
            std::string node_id;
            while (std::getline(rss, node_id, ',')) {
                if (!node_id.empty()) {
                    chunk.storage_nodes.push_back(node_id);
                }
            }
            current_file->chunks.push_back(chunk);
        }
    }

    // Rebuild chunk count allocations
    for (auto& pair : m_nodes) {
        pair.second.chunk_count = 0;
    }
    for (const auto& pair : m_files) {
        if (pair.second.is_complete) {
            for (const auto& chunk : pair.second.chunks) {
                for (const auto& node_id : chunk.storage_nodes) {
                    auto it = m_nodes.find(node_id);
                    if (it != m_nodes.end()) {
                        it->second.chunk_count++;
                    }
                }
            }
        }
    }

    return true;
}

void MetadataServer::save_metadata() {
    std::ofstream file(m_db_file, std::ios::out | std::ios::trunc);
    if (!file.is_open()) {
        Logger::get_instance().error("Failed to open database file " + m_db_file + " for saving.");
        return;
    }

    file << "# MiniDFS Metadata Database\n";
    file << "# Format:\n";
    file << "# FILE|filename|size|is_complete\n";
    file << "# CHUNK|chunk_id|chunk_index|checksum|node1,node2,...\n";

    for (const auto& pair : m_files) {
        const auto& f = pair.second;
        if (!f.is_complete) continue; // Only save fully completed uploads

        file << "FILE|" << f.filename << "|" << f.size << "|" << (f.is_complete ? "1" : "0") << "\n";
        for (const auto& chunk : f.chunks) {
            file << "CHUNK|" << chunk.chunk_id << "|" << chunk.chunk_index << "|" << chunk.checksum << "|";
            for (size_t i = 0; i < chunk.storage_nodes.size(); ++i) {
                file << chunk.storage_nodes[i];
                if (i < chunk.storage_nodes.size() - 1) {
                    file << ",";
                }
            }
            file << "\n";
        }
    }
}
