#include "client.h"
#include "../common/config.h"
#include "../common/logger.h"
#include "../common/sha256.h"
#include <iostream>
#include <fstream>
#include <sstream>
#include <cstring>
#include <iomanip>

Client::Client() {}

Client::~Client() {}

bool Client::init(const std::string& config_file) {
    auto& config = Config::get_instance();
    if (!config.load(config_file)) {
        std::cerr << "Client Init Error: Could not load config file " << config_file << std::endl;
        return false;
    }

    m_mds_ip = config.get("METADATA_SERVER_IP", "127.0.0.1");
    m_mds_port = static_cast<uint16_t>(config.get_int("METADATA_SERVER_PORT", 9000));
    
    // Also init network
    if (!init_network()) {
        std::cerr << "Client Error: Failed to initialize network subsystem." << std::endl;
        return false;
    }

    return true;
}

bool Client::connect_to_mds(TcpSocket& socket) {
    if (!socket.connect_to(m_mds_ip, m_mds_port)) {
        Logger::get_instance().error("Failed to connect to Metadata Server at " + m_mds_ip + ":" + std::to_string(m_mds_port));
        return false;
    }
    return true;
}

std::string Client::get_basename(const std::string& path) {
    size_t last_slash = path.find_last_of("/\\");
    if (last_slash == std::string::npos) {
        return path;
    }
    return path.substr(last_slash + 1);
}

void Client::print_progress(uint32_t current, uint32_t total) {
    if (total == 0) return;
    int bar_width = 30;
    float progress = static_cast<float>(current) / total;
    std::cout << "\rProgress: [";
    int pos = static_cast<int>(bar_width * progress);
    for (int i = 0; i < bar_width; ++i) {
        if (i < pos) std::cout << "=";
        else if (i == pos) std::cout << ">";
        else std::cout << " ";
    }
    std::cout << "] " << static_cast<int>(progress * 100.0) << "% (" << current << "/" << total << " chunks)" << std::flush;
    if (current == total) {
        std::cout << std::endl;
    }
}

bool Client::write_chunk_to_node(const std::string& ip, uint16_t port, const std::string& chunk_id, 
                                 const std::vector<uint8_t>& data, const std::string& checksum) {
    int retries = 3;
    while (retries > 0) {
        TcpSocket socket;
        if (!socket.connect_to(ip, port)) {
            retries--;
            Logger::get_instance().warn("Failed to connect to Storage Node " + ip + ":" + std::to_string(port) + ". Retrying... (" + std::to_string(retries) + " remaining)");
            continue;
        }

        ByteStream req;
        req.write_string(chunk_id);
        req.write_uint32(static_cast<uint32_t>(data.size()));
        req.write_string(checksum);
        req.write_bytes(data.data(), data.size());

        MsgHeader header{MDFS_MAGIC, MSG_WRITE_CHUNK, static_cast<uint32_t>(req.data.size())};
        if (!socket.send_all(&header, sizeof(header)) || !socket.send_all(req.data.data(), req.data.size())) {
            retries--;
            Logger::get_instance().warn("Failed to send chunk " + chunk_id + " to node. Retrying... (" + std::to_string(retries) + " remaining)");
            continue;
        }

        MsgHeader resp_hdr;
        if (!socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
            retries--;
            Logger::get_instance().warn("Failed to read response header from node. Retrying... (" + std::to_string(retries) + " remaining)");
            continue;
        }

        std::vector<uint8_t> payload(resp_hdr.payload_size);
        if (resp_hdr.payload_size > 0) {
            socket.recv_all(payload.data(), resp_hdr.payload_size);
        }

        if (resp_hdr.msg_type != MSG_WRITE_CHUNK_RESP || payload.empty() || payload[0] != 0) {
            retries--;
            Logger::get_instance().warn("Storage Node returned write error. Retrying... (" + std::to_string(retries) + " remaining)");
            continue;
        }

        return true; // Success
    }
    return false; // Failed after retries
}

bool Client::read_chunk_from_node(const std::string& ip, uint16_t port, const std::string& chunk_id,
                                 std::vector<uint8_t>& data, std::string& checksum) {
    TcpSocket socket;
    if (!socket.connect_to(ip, port)) {
        return false;
    }

    ByteStream req;
    req.write_string(chunk_id);

    MsgHeader header{MDFS_MAGIC, MSG_READ_CHUNK, static_cast<uint32_t>(req.data.size())};
    if (!socket.send_all(&header, sizeof(header)) || !socket.send_all(req.data.data(), req.data.size())) {
        return false;
    }

    MsgHeader resp_hdr;
    if (!socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
        return false;
    }

    std::vector<uint8_t> payload(resp_hdr.payload_size);
    if (resp_hdr.payload_size > 0) {
        if (!socket.recv_all(payload.data(), resp_hdr.payload_size)) {
            return false;
        }
    }

    if (resp_hdr.msg_type != MSG_READ_CHUNK_RESP || payload.empty() || payload[0] != 0) {
        return false;
    }

    ByteStream resp(payload);
    uint8_t status = resp.read_uint8(); // Skip status (already checked)
    (void)status;
    checksum = resp.read_string();
    uint32_t size = resp.read_uint32();

    data.resize(size);
    return resp.read_bytes(data.data(), size);
}

void Client::upload_file(const std::string& local_filepath) {
    std::ifstream file(local_filepath, std::ios::in | std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        std::cerr << "Error: Could not open local file " << local_filepath << std::endl;
        return;
    }

    uint64_t filesize = static_cast<uint64_t>(file.tellg());
    file.seekg(0, std::ios::beg);

    std::string filename = get_basename(local_filepath);

    TcpSocket mds_socket;
    if (!connect_to_mds(mds_socket)) {
        return;
    }

    Logger::get_instance().info("Requesting upload metadata for '" + filename + "' (" + std::to_string(filesize) + " bytes)...");

    // Send upload request
    ByteStream req;
    req.write_string(filename);
    req.write_uint64(filesize);

    MsgHeader header{MDFS_MAGIC, MSG_UPLOAD_REQ, static_cast<uint32_t>(req.data.size())};
    if (!mds_socket.send_all(&header, sizeof(header)) || !mds_socket.send_all(req.data.data(), req.data.size())) {
        std::cerr << "Error: Failed to send upload request to Metadata Server." << std::endl;
        return;
    }

    // Read upload response
    MsgHeader resp_hdr;
    if (!mds_socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
        std::cerr << "Error: Failed to receive upload response from Metadata Server." << std::endl;
        return;
    }

    std::vector<uint8_t> payload(resp_hdr.payload_size);
    if (resp_hdr.payload_size > 0) {
        mds_socket.recv_all(payload.data(), resp_hdr.payload_size);
    }

    if (resp_hdr.msg_type != MSG_UPLOAD_RESP || payload.empty() || payload[0] != 0) {
        std::cerr << "Error: Metadata Server rejected upload request (possibly not enough active storage nodes)." << std::endl;
        return;
    }

    ByteStream resp(payload);
    uint8_t status = resp.read_uint8(); // Skip status
    (void)status;
    uint32_t num_chunks = resp.read_uint32();

    struct ChunkAlloc {
        std::string chunk_id;
        uint32_t chunk_index;
        struct Node {
            std::string id;
            std::string ip;
            uint16_t port;
        };
        std::vector<Node> nodes;
    };

    std::vector<ChunkAlloc> allocations(num_chunks);
    for (uint32_t i = 0; i < num_chunks; ++i) {
        allocations[i].chunk_id = resp.read_string();
        allocations[i].chunk_index = resp.read_uint32();
        uint32_t num_nodes = resp.read_uint32();
        for (uint32_t j = 0; j < num_nodes; ++j) {
            ChunkAlloc::Node n;
            n.id = resp.read_string();
            n.ip = resp.read_string();
            n.port = resp.read_uint16();
            allocations[i].nodes.push_back(n);
        }
    }

    Logger::get_instance().info("Start uploading " + std::to_string(num_chunks) + " chunks...");

    const size_t chunk_capacity = 1024 * 1024; // 1 MB
    std::vector<uint8_t> chunk_buffer(chunk_capacity);
    
    struct ChunkChecksumReport {
        std::string chunk_id;
        std::string checksum;
    };
    std::vector<ChunkChecksumReport> checksum_reports;

    bool upload_success = true;
    print_progress(0, num_chunks);

    for (uint32_t i = 0; i < num_chunks; ++i) {
        file.read(reinterpret_cast<char*>(chunk_buffer.data()), chunk_capacity);
        size_t bytes_read = static_cast<size_t>(file.gcount());
        
        std::vector<uint8_t> actual_data(chunk_buffer.begin(), chunk_buffer.begin() + bytes_read);
        std::string hash = SHA256::hash_data(actual_data.data(), bytes_read);

        const auto& alloc = allocations[i];

        // Upload to allocated storage nodes
        bool primary_ok = write_chunk_to_node(alloc.nodes[0].ip, alloc.nodes[0].port, alloc.chunk_id, actual_data, hash);
        bool replica_ok = write_chunk_to_node(alloc.nodes[1].ip, alloc.nodes[1].port, alloc.chunk_id, actual_data, hash);

        if (!primary_ok && !replica_ok) {
            Logger::get_instance().error("Failed to upload chunk " + alloc.chunk_id + " to both allocated nodes!");
            upload_success = false;
            break;
        } else if (!primary_ok) {
            Logger::get_instance().warn("Failed to upload chunk " + alloc.chunk_id + " to primary node (" + alloc.nodes[0].id + "), but replica node (" + alloc.nodes[1].id + ") succeeded.");
        } else if (!replica_ok) {
            Logger::get_instance().warn("Failed to upload chunk " + alloc.chunk_id + " to replica node (" + alloc.nodes[1].id + "), but primary node (" + alloc.nodes[0].id + ") succeeded.");
        }

        checksum_reports.push_back({alloc.chunk_id, hash});
        print_progress(i + 1, num_chunks);
    }

    file.close();

    if (!upload_success) {
        std::cerr << "Upload Failed. Chunk storage failed." << std::endl;
        return;
    }

    // Report success and checksums to Metadata Server
    ByteStream report_stream;
    report_stream.write_string(filename);
    report_stream.write_uint32(num_chunks);
    for (const auto& rep : checksum_reports) {
        report_stream.write_string(rep.chunk_id);
        report_stream.write_string(rep.checksum);
    }

    MsgHeader finalize_hdr{MDFS_MAGIC, MSG_UPLOAD_SUCCESS, static_cast<uint32_t>(report_stream.data.size())};
    if (!mds_socket.send_all(&finalize_hdr, sizeof(finalize_hdr)) || 
        !mds_socket.send_all(report_stream.data.data(), report_stream.data.size())) {
        std::cerr << "Error: Failed to finalize upload with Metadata Server." << std::endl;
        return;
    }

    MsgHeader finalize_resp_hdr;
    if (!mds_socket.recv_all(&finalize_resp_hdr, sizeof(finalize_resp_hdr))) {
        std::cerr << "Error: Failed to receive finalization ACK." << std::endl;
        return;
    }

    std::vector<uint8_t> finalize_payload(finalize_resp_hdr.payload_size);
    if (finalize_resp_hdr.payload_size > 0) {
        mds_socket.recv_all(finalize_payload.data(), finalize_resp_hdr.payload_size);
    }

    if (finalize_resp_hdr.msg_type != MSG_UPLOAD_SUCCESS_RESP || finalize_payload.empty() || finalize_payload[0] != 0) {
        std::cerr << "Error: Metadata Server failed to commit upload." << std::endl;
        return;
    }

    std::cout << "Successfully uploaded file '" << filename << "' (" << filesize << " bytes)." << std::endl;
}

void Client::download_file(const std::string& filename, const std::string& local_destpath) {
    TcpSocket mds_socket;
    if (!connect_to_mds(mds_socket)) {
        return;
    }

    Logger::get_instance().info("Requesting download metadata for '" + filename + "'...");

    ByteStream req;
    req.write_string(filename);

    MsgHeader header{MDFS_MAGIC, MSG_DOWNLOAD_REQ, static_cast<uint32_t>(req.data.size())};
    if (!mds_socket.send_all(&header, sizeof(header)) || !mds_socket.send_all(req.data.data(), req.data.size())) {
        std::cerr << "Error: Failed to send download request to Metadata Server." << std::endl;
        return;
    }

    MsgHeader resp_hdr;
    if (!mds_socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
        std::cerr << "Error: Failed to receive download metadata." << std::endl;
        return;
    }

    std::vector<uint8_t> payload(resp_hdr.payload_size);
    if (resp_hdr.payload_size > 0) {
        mds_socket.recv_all(payload.data(), resp_hdr.payload_size);
    }

    if (resp_hdr.msg_type != MSG_DOWNLOAD_RESP || payload.empty() || payload[0] != 0) {
        std::cerr << "Error: File '" << filename << "' not found or incomplete on MiniDFS." << std::endl;
        return;
    }

    ByteStream resp(payload);
    uint8_t status = resp.read_uint8(); // Skip status
    (void)status;
    uint64_t filesize = resp.read_uint64();
    uint32_t num_chunks = resp.read_uint32();

    struct ChunkMetadata {
        std::string chunk_id;
        uint32_t chunk_index;
        std::string expected_checksum;
        struct Node {
            std::string id;
            std::string ip;
            uint16_t port;
            bool is_active;
        };
        std::vector<Node> nodes;
    };

    std::vector<ChunkMetadata> chunks(num_chunks);
    for (uint32_t i = 0; i < num_chunks; ++i) {
        chunks[i].chunk_id = resp.read_string();
        chunks[i].chunk_index = resp.read_uint32();
        chunks[i].expected_checksum = resp.read_string();
        uint32_t num_nodes = resp.read_uint32();
        for (uint32_t j = 0; j < num_nodes; ++j) {
            ChunkMetadata::Node n;
            n.id = resp.read_string();
            n.ip = resp.read_string();
            n.port = resp.read_uint16();
            n.is_active = (resp.read_uint8() == 1);
            chunks[i].nodes.push_back(n);
        }
    }

    std::string dest_path = local_destpath.empty() ? filename : local_destpath;
    
    // Create / truncate destination file first
    std::ofstream init_file(dest_path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!init_file.is_open()) {
        std::cerr << "Error: Could not open local path '" << dest_path << "' for writing." << std::endl;
        return;
    }
    init_file.close();

    Logger::get_instance().info("Start downloading " + std::to_string(num_chunks) + " chunks...");

    bool download_success = true;
    for (uint32_t i = 0; i < num_chunks; ++i) {
        const auto& chunk_meta = chunks[i];
        bool chunk_retrieved = false;
        std::vector<uint8_t> chunk_data;

        // Try replicas in sequence
        for (const auto& node : chunk_meta.nodes) {
            Logger::get_instance().info("Attempting to retrieve chunk " + chunk_meta.chunk_id + " from node '" + node.id + "'...");
            std::string chunk_hash;
            
            if (read_chunk_from_node(node.ip, node.port, chunk_meta.chunk_id, chunk_data, chunk_hash)) {
                // Verify hash
                std::string actual_hash = SHA256::hash_data(chunk_data.data(), chunk_data.size());
                if (actual_hash == chunk_meta.expected_checksum) {
                    chunk_retrieved = true;
                    Logger::get_instance().info("Successfully retrieved and verified chunk " + chunk_meta.chunk_id + " from node '" + node.id + "'");
                    break;
                } else {
                    Logger::get_instance().error("Data corruption! Checksum mismatch for chunk " + chunk_meta.chunk_id + " from node '" + node.id + "'. Trying next replica...");
                }
            } else {
                Logger::get_instance().warn("Failed to connect/read chunk " + chunk_meta.chunk_id + " from node '" + node.id + "' (" + node.ip + ":" + std::to_string(node.port) + ")");
            }
        }

        if (!chunk_retrieved) {
            std::cerr << "Error: Failed to download chunk " << chunk_meta.chunk_id << " from all available replicas. Download aborted." << std::endl;
            download_success = false;
            break;
        }

        // Write chunk at its specific offset in the file
        std::fstream write_file(dest_path, std::ios::in | std::ios::out | std::ios::binary);
        if (!write_file.is_open()) {
            std::cerr << "Error: Failed to write to output file " << dest_path << std::endl;
            download_success = false;
            break;
        }
        write_file.seekp(static_cast<uint64_t>(chunk_meta.chunk_index) * 1024 * 1024, std::ios::beg);
        write_file.write(reinterpret_cast<const char*>(chunk_data.data()), chunk_data.size());
        write_file.close();
    }

    if (download_success) {
        std::cout << "Successfully downloaded and reconstructed file '" << filename << "' (" << filesize << " bytes) to '" << dest_path << "'." << std::endl;
    } else {
        // Cleanup partially written file
        std::remove(dest_path.c_str());
    }
}

void Client::list_files() {
    TcpSocket mds_socket;
    if (!connect_to_mds(mds_socket)) {
        return;
    }

    MsgHeader header{MDFS_MAGIC, MSG_LIST_REQ, 0};
    if (!mds_socket.send_all(&header, sizeof(header))) {
        std::cerr << "Error: Failed to query Metadata Server." << std::endl;
        return;
    }

    MsgHeader resp_hdr;
    if (!mds_socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
        std::cerr << "Error: Failed to receive list data." << std::endl;
        return;
    }

    std::vector<uint8_t> payload(resp_hdr.payload_size);
    if (resp_hdr.payload_size > 0) {
        mds_socket.recv_all(payload.data(), resp_hdr.payload_size);
    }

    ByteStream resp(payload);
    uint32_t num_files = resp.read_uint32();

    std::cout << std::left << std::setw(30) << "Filename" << std::setw(15) << "Size (Bytes)" << std::endl;
    std::cout << std::string(45, '-') << std::endl;

    for (uint32_t i = 0; i < num_files; ++i) {
        std::string name = resp.read_string();
        uint64_t size = resp.read_uint64();
        std::cout << std::left << std::setw(30) << name << std::setw(15) << size << std::endl;
    }
}

void Client::file_info(const std::string& filename) {
    TcpSocket mds_socket;
    if (!connect_to_mds(mds_socket)) {
        return;
    }

    ByteStream req;
    req.write_string(filename);

    MsgHeader header{MDFS_MAGIC, MSG_INFO_REQ, static_cast<uint32_t>(req.data.size())};
    if (!mds_socket.send_all(&header, sizeof(header)) || !mds_socket.send_all(req.data.data(), req.data.size())) {
        std::cerr << "Error: Failed to query file info." << std::endl;
        return;
    }

    MsgHeader resp_hdr;
    if (!mds_socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
        std::cerr << "Error: Failed to receive file info response." << std::endl;
        return;
    }

    std::vector<uint8_t> payload(resp_hdr.payload_size);
    if (resp_hdr.payload_size > 0) {
        mds_socket.recv_all(payload.data(), resp_hdr.payload_size);
    }

    if (resp_hdr.msg_type != MSG_INFO_RESP || payload.empty() || payload[0] != 0) {
        std::cerr << "Error: File '" << filename << "' not found on MiniDFS." << std::endl;
        return;
    }

    ByteStream resp(payload);
    uint8_t status = resp.read_uint8(); // Skip status
    (void)status;
    std::string name = resp.read_string();
    uint64_t size = resp.read_uint64();
    uint32_t num_chunks = resp.read_uint32();

    std::cout << "File Information:" << std::endl;
    std::cout << "  Name:       " << name << std::endl;
    std::cout << "  Size:       " << size << " bytes" << std::endl;
    std::cout << "  Chunks:     " << num_chunks << std::endl;
    std::cout << "\nChunk Layout Details:" << std::endl;
    std::cout << std::left << std::setw(25) << "Chunk ID" << std::setw(10) << "Index" << std::setw(66) << "SHA-256 Checksum" << std::setw(20) << "Storage Replicas" << std::endl;
    std::cout << std::string(121, '-') << std::endl;

    for (uint32_t i = 0; i < num_chunks; ++i) {
        std::string chunk_id = resp.read_string();
        uint32_t index = resp.read_uint32();
        std::string checksum = resp.read_string();
        uint32_t num_replicas = resp.read_uint32();
        
        std::string nodes = "";
        for (uint32_t j = 0; j < num_replicas; ++j) {
            nodes += resp.read_string();
            if (j < num_replicas - 1) nodes += ", ";
        }

        std::cout << std::left 
                  << std::setw(25) << chunk_id 
                  << std::setw(10) << index 
                  << std::setw(66) << checksum 
                  << std::setw(20) << nodes 
                  << std::endl;
    }
}

void Client::storage_info() {
    TcpSocket mds_socket;
    if (!connect_to_mds(mds_socket)) {
        return;
    }

    MsgHeader header{MDFS_MAGIC, MSG_STORAGE_REQ, 0};
    if (!mds_socket.send_all(&header, sizeof(header))) {
        std::cerr << "Error: Failed to query storage details." << std::endl;
        return;
    }

    MsgHeader resp_hdr;
    if (!mds_socket.recv_all(&resp_hdr, sizeof(resp_hdr))) {
        std::cerr << "Error: Failed to receive storage status response." << std::endl;
        return;
    }

    std::vector<uint8_t> payload(resp_hdr.payload_size);
    if (resp_hdr.payload_size > 0) {
        mds_socket.recv_all(payload.data(), resp_hdr.payload_size);
    }

    ByteStream resp(payload);
    uint32_t num_nodes = resp.read_uint32();

    std::cout << std::left 
              << std::setw(12) << "Node ID" 
              << std::setw(20) << "Address" 
              << std::setw(10) << "Status" 
              << std::setw(15) << "Used Space" 
              << std::setw(15) << "Total Space" 
              << std::setw(10) << "Usage %" 
              << std::setw(12) << "Chunk Count" 
              << std::endl;
    std::cout << std::string(94, '-') << std::endl;

    for (uint32_t i = 0; i < num_nodes; ++i) {
        std::string id = resp.read_string();
        std::string ip = resp.read_string();
        uint16_t port = resp.read_uint16();
        bool active = (resp.read_uint8() == 1);
        uint64_t total = resp.read_uint64();
        uint64_t used = resp.read_uint64();
        uint32_t count = resp.read_uint32();

        double usage_pct = 0.0;
        if (total > 0) {
            usage_pct = (static_cast<double>(used) / total) * 100.0;
        }

        std::string address = ip + ":" + std::to_string(port);
        std::string status_str = active ? "ACTIVE" : "INACTIVE";

        std::cout << std::left 
                  << std::setw(12) << id 
                  << std::setw(20) << address 
                  << std::setw(10) << status_str 
                  << std::setw(15) << (std::to_string(used / (1024 * 1024)) + " MB")
                  << std::setw(15) << (std::to_string(total / (1024 * 1024)) + " MB")
                  << std::left << std::setw(1) << std::fixed << std::setprecision(1) << usage_pct << std::setw(9) << "%"
                  << std::setw(12) << count 
                  << std::endl;
    }
}
