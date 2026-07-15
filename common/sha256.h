#ifndef SHA256_H
#define SHA256_H

#include <string>
#include <vector>
#include <cstdint>

class SHA256 {
public:
    SHA256();
    void init();
    void update(const uint8_t* message, uint32_t len);
    void final(uint8_t* digest);
    
    static std::string hash_string(const std::string& str);
    static std::string hash_data(const void* data, size_t size);

private:
    static const uint32_t sha256_k[64];
    static const uint32_t SHA224_256_BLOCK_SIZE = (512 / 8);

    uint32_t m_h[8];
    uint32_t m_tot_len;
    uint32_t m_len;
    uint8_t m_block[2 * SHA224_256_BLOCK_SIZE];

    void transform(const uint8_t* message, uint32_t block_nb);
};

#endif // SHA256_H
