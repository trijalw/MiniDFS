#include "socket_helper.h"
#include <cstring>
#include <iostream>

#ifndef _WIN32
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
#endif

bool init_network() {
#ifdef _WIN32
    WSADATA wsaData;
    int res = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (res != 0) {
        std::cerr << "WSAStartup failed: " << res << std::endl;
        return false;
    }
#endif
    return true;
}

void cleanup_network() {
#ifdef _WIN32
    WSACleanup();
#endif
}

// ==================== TcpSocket ====================

TcpSocket::TcpSocket() : m_fd(INVALID_SOCKET_VAL) {}

TcpSocket::TcpSocket(SocketType fd) : m_fd(fd) {}

TcpSocket::~TcpSocket() {
    close_socket();
}

TcpSocket::TcpSocket(TcpSocket&& other) noexcept : m_fd(other.m_fd) {
    other.m_fd = INVALID_SOCKET_VAL;
}

TcpSocket& TcpSocket::operator=(TcpSocket&& other) noexcept {
    if (this != &other) {
        close_socket();
        m_fd = other.m_fd;
        other.m_fd = INVALID_SOCKET_VAL;
    }
    return *this;
}

bool TcpSocket::connect_to(const std::string& ip, uint16_t port) {
    close_socket();

    m_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_fd == INVALID_SOCKET_VAL) {
        return false;
    }

    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

#ifdef _WIN32
    addr.sin_addr.s_addr = inet_addr(ip.c_str());
    if (addr.sin_addr.s_addr == INADDR_NONE) {
        close_socket();
        return false;
    }
#else
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) {
        close_socket();
        return false;
    }
#endif

    if (connect(m_fd, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR_VAL) {
        close_socket();
        return false;
    }

    return true;
}

bool TcpSocket::send_all(const void* data, size_t len) {
    if (!is_valid()) return false;
    
    size_t total_sent = 0;
    const char* ptr = reinterpret_cast<const char*>(data);
    
    while (total_sent < len) {
        int sent = send(m_fd, ptr + total_sent, static_cast<int>(len - total_sent), 0);
        if (sent <= 0) {
            return false;
        }
        total_sent += sent;
    }
    return true;
}

bool TcpSocket::recv_all(void* buf, size_t len) {
    if (!is_valid()) return false;

    size_t total_recved = 0;
    char* ptr = reinterpret_cast<char*>(buf);

    while (total_recved < len) {
        int recved = recv(m_fd, ptr + total_recved, static_cast<int>(len - total_recved), 0);
        if (recved <= 0) {
            return false;
        }
        total_recved += recved;
    }
    return true;
}

void TcpSocket::close_socket() {
    if (m_fd != INVALID_SOCKET_VAL) {
#ifdef _WIN32
        closesocket(m_fd);
#else
        close(m_fd);
#endif
        m_fd = INVALID_SOCKET_VAL;
    }
}

bool TcpSocket::is_valid() const {
    return m_fd != INVALID_SOCKET_VAL;
}

SocketType TcpSocket::get_fd() const {
    return m_fd;
}

// ==================== TcpServerSocket ====================

TcpServerSocket::TcpServerSocket() : m_fd(INVALID_SOCKET_VAL) {}

TcpServerSocket::~TcpServerSocket() {
    close_socket();
}

bool TcpServerSocket::listen_on(uint16_t port, const std::string& ip) {
    close_socket();

    m_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_fd == INVALID_SOCKET_VAL) {
        return false;
    }

    // Set SO_REUSEADDR
    int opt = 1;
#ifdef _WIN32
    setsockopt(m_fd, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
#else
    setsockopt(m_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);

#ifdef _WIN32
    addr.sin_addr.s_addr = inet_addr(ip.c_str());
    if (addr.sin_addr.s_addr == INADDR_NONE && ip != "255.255.255.255") {
        addr.sin_addr.s_addr = INADDR_ANY;
    }
#else
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) <= 0) {
        addr.sin_addr.s_addr = INADDR_ANY;
    }
#endif

    if (bind(m_fd, (struct sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR_VAL) {
        close_socket();
        return false;
    }

    if (listen(m_fd, SOMAXCONN) == SOCKET_ERROR_VAL) {
        close_socket();
        return false;
    }

    return true;
}

bool TcpServerSocket::accept_client(TcpSocket& client_socket) {
    if (!is_valid()) return false;

    sockaddr_in client_addr;
#ifdef _WIN32
    int addr_len = sizeof(client_addr);
#else
    socklen_t addr_len = sizeof(client_addr);
#endif

    SocketType client_fd = accept(m_fd, (struct sockaddr*)&client_addr, &addr_len);
    if (client_fd == INVALID_SOCKET_VAL) {
        return false;
    }

    client_socket = TcpSocket(client_fd);
    return true;
}

void TcpServerSocket::close_socket() {
    if (m_fd != INVALID_SOCKET_VAL) {
#ifdef _WIN32
        closesocket(m_fd);
#else
        close(m_fd);
#endif
        m_fd = INVALID_SOCKET_VAL;
    }
}

bool TcpServerSocket::is_valid() const {
    return m_fd != INVALID_SOCKET_VAL;
}
