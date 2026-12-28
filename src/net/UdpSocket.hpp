#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace horror {

struct NetEndpoint {
    uint32_t ipv4HostOrder = 0;
    uint16_t port = 0;

    static constexpr NetEndpoint fromIpv4(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint16_t p) noexcept {
        return NetEndpoint{
            (static_cast<uint32_t>(a) << 24) |
            (static_cast<uint32_t>(b) << 16) |
            (static_cast<uint32_t>(c) << 8) |
            static_cast<uint32_t>(d),
            p
        };
    }

    static constexpr NetEndpoint loopback(uint16_t p) noexcept {
        return fromIpv4(127, 0, 0, 1, p);
    }

    static constexpr NetEndpoint broadcast(uint16_t p) noexcept {
        return NetEndpoint{0xFFFFFFFFu, p};
    }

    bool isValid() const noexcept {
        return ipv4HostOrder != 0 && port != 0;
    }

    std::string ipString() const;
    std::string toString() const;

    bool operator==(const NetEndpoint& other) const noexcept {
        return ipv4HostOrder == other.ipv4HostOrder && port == other.port;
    }

    bool operator!=(const NetEndpoint& other) const noexcept {
        return !(*this == other);
    }
};

// Parses "127.0.0.1", "127.0.0.1:7777", "localhost:7777", or IPv4 hostnames via getaddrinfo.
std::optional<NetEndpoint> parseEndpoint(const std::string& addr, uint16_t defaultPort = 7777);

// Detects local non-loopback LAN IPv4 address (falls back to "127.0.0.1" if offline/unavailable).
std::string detectLocalLanIpv4();

// Returns active IPv4 subnet broadcast addresses (host byte order) for LAN discovery.
std::vector<uint32_t> detectLocalBroadcastIpv4s();

class UdpSocket {
public:
    UdpSocket() = default;
    ~UdpSocket();

    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;

    UdpSocket(UdpSocket&& other) noexcept;
    UdpSocket& operator=(UdpSocket&& other) noexcept;

    bool open(uint16_t bindPort = 0, bool enableBroadcast = false, bool reuseAddr = true);
    void close();

    bool isOpen() const noexcept { return fd_ >= 0; }
    uint16_t localPort() const noexcept { return localPort_; }

    // Sends a datagram to dest. Returns bytes sent (>= 0), or -1 on error.
    int sendTo(const NetEndpoint& dest, const uint8_t* data, size_t size) const;

    // Non-blocking receive. Returns bytes read (> 0), 0 on EWOULDBLOCK/EAGAIN, or -1 on hard error.
    int recvFrom(uint8_t* buf, size_t maxLen, NetEndpoint& outSender) const;

private:
    int fd_ = -1;
    uint16_t localPort_ = 0;
};

} // namespace horror
