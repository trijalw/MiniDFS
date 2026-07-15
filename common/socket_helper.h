#ifndef SOCKET_HELPER_H
#define SOCKET_HELPER_H

#include <string>
#include <cstdint>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    typedef SOCKET SocketType;
    #define INVALID_SOCKET_VAL INVALID_SOCKET
    #define SOCKET_ERROR_VAL SOCKET_ERROR
#else
    typedef int SocketType;
    #define INVALID_SOCKET_VAL -1
    #define SOCKET_ERROR_VAL -1
#endif

// Network subsystem init/cleanup
bool init_network();
void cleanup_network();

class TcpSocket {
public:
    TcpSocket();
    explicit TcpSocket(SocketType fd);
    ~TcpSocket();

    // Prevent copying
    TcpSocket(const TcpSocket&) = delete;
    TcpSocket& operator=(const TcpSocket&) = delete;

    // Allow moving
    TcpSocket(TcpSocket&& other) noexcept;
    TcpSocket& operator=(TcpSocket&& other) noexcept;

    bool connect_to(const std::string& ip, uint16_t port);
    
    // Sends exactly len bytes. Returns true on success, false on error.
    bool send_all(const void* data, size_t len);
    
    // Receives exactly len bytes. Returns true on success, false on error/disconnection.
    bool recv_all(void* buf, size_t len);
    
    void close_socket();
    bool is_valid() const;
    SocketType get_fd() const;

private:
    SocketType m_fd;
};

class TcpServerSocket {
public:
    TcpServerSocket();
    ~TcpServerSocket();

    // Prevent copying
    TcpServerSocket(const TcpServerSocket&) = delete;
    TcpServerSocket& operator=(const TcpServerSocket&) = delete;

    bool listen_on(uint16_t port, const std::string& ip = "0.0.0.0");
    bool accept_client(TcpSocket& client_socket);
    void close_socket();
    bool is_valid() const;

private:
    SocketType m_fd;
};

#endif // SOCKET_HELPER_H
