#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <cstdint>
#include <string>
#include <vector>
#include <cstring>

constexpr uint32_t MDFS_MAGIC = 0x4D444653; // 'MDFS'

#pragma pack(push, 1)
struct MsgHeader {
    uint32_t magic;        // Must match MDFS_MAGIC
    uint8_t msg_type;      // Represents MsgType enum
    uint32_t payload_size; // Size of payload following this header
};
#pragma pack(pop)

enum MsgType : uint8_t {
    // Registration & Heartbeat
    MSG_REGISTER_NODE = 1,
    MSG_REGISTER_NODE_RESP = 2,
    MSG_HEARTBEAT = 3,
    MSG_HEARTBEAT_RESP = 4,

    // Client -> Metadata Server
    MSG_UPLOAD_REQ = 10,
    MSG_UPLOAD_RESP = 11,
    MSG_DOWNLOAD_REQ = 12,
    MSG_DOWNLOAD_RESP = 13,
    MSG_LIST_REQ = 14,
    MSG_LIST_RESP = 15,
    MSG_INFO_REQ = 16,
    MSG_INFO_RESP = 17,
    MSG_STORAGE_REQ = 18,
    MSG_STORAGE_RESP = 19,
    MSG_UPLOAD_SUCCESS = 20,
    MSG_UPLOAD_SUCCESS_RESP = 21,

    // Client -> Storage Node
    MSG_WRITE_CHUNK = 30,
    MSG_WRITE_CHUNK_RESP = 31,
    MSG_READ_CHUNK = 32,
    MSG_READ_CHUNK_RESP = 33,

    // General response / error status
    MSG_STATUS_RESP = 100
};

// ByteStream class for simple binary serialization/deserialization
class ByteStream {
public:
    std::vector<uint8_t> data;
    size_t read_ptr = 0;

    ByteStream() = default;
    explicit ByteStream(std::vector<uint8_t> buffer) : data(std::move(buffer)), read_ptr(0) {}

    void write_uint8(uint8_t val) {
        data.push_back(val);
    }
    void write_uint16(uint16_t val) {
        data.push_back(static_cast<uint8_t>(val & 0xFF));
        data.push_back(static_cast<uint8_t>((val >> 8) & 0xFF));
    }
    void write_uint32(uint32_t val) {
        data.push_back(static_cast<uint8_t>(val & 0xFF));
        data.push_back(static_cast<uint8_t>((val >> 8) & 0xFF));
        data.push_back(static_cast<uint8_t>((val >> 16) & 0xFF));
        data.push_back(static_cast<uint8_t>((val >> 24) & 0xFF));
    }
    void write_uint64(uint64_t val) {
        for (int i = 0; i < 8; i++) {
            data.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFF));
        }
    }
    void write_string(const std::string& str) {
        write_uint32(static_cast<uint32_t>(str.size()));
        data.insert(data.end(), str.begin(), str.end());
    }
    void write_bytes(const void* src, size_t len) {
        const uint8_t* ptr = reinterpret_cast<const uint8_t*>(src);
        data.insert(data.end(), ptr, ptr + len);
    }

    uint8_t read_uint8() {
        if (read_ptr + 1 > data.size()) return 0;
        return data[read_ptr++];
    }
    uint16_t read_uint16() {
        if (read_ptr + 2 > data.size()) return 0;
        uint16_t val = static_cast<uint16_t>(data[read_ptr] | (data[read_ptr + 1] << 8));
        read_ptr += 2;
        return val;
    }
    uint32_t read_uint32() {
        if (read_ptr + 4 > data.size()) return 0;
        uint32_t val = static_cast<uint32_t>(data[read_ptr] | 
                                            (data[read_ptr + 1] << 8) | 
                                            (data[read_ptr + 2] << 16) | 
                                            (data[read_ptr + 3] << 24));
        read_ptr += 4;
        return val;
    }
    uint64_t read_uint64() {
        if (read_ptr + 8 > data.size()) return 0;
        uint64_t val = 0;
        for (int i = 0; i < 8; i++) {
            val |= (static_cast<uint64_t>(data[read_ptr + i]) << (i * 8));
        }
        read_ptr += 8;
        return val;
    }
    std::string read_string() {
        uint32_t len = read_uint32();
        if (read_ptr + len > data.size()) return "";
        std::string str(reinterpret_cast<const char*>(&data[read_ptr]), len);
        read_ptr += len;
        return str;
    }
    bool read_bytes(void* dest, size_t len) {
        if (read_ptr + len > data.size()) return false;
        std::memcpy(dest, &data[read_ptr], len);
        read_ptr += len;
        return true;
    }
};

#endif // PROTOCOL_H
