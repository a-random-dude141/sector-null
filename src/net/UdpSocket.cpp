#include "net/UdpSocket.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

namespace horror {

namespace {

std::string trimWhitespace(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string formatIpv4HostOrder(uint32_t ipv4HostOrder) {
    in_addr addr{};
    addr.s_addr = htonl(ipv4HostOrder);
    char buf[INET_ADDRSTRLEN]{};
    if (inet_ntop(AF_INET, &addr, buf, sizeof(buf)) == nullptr) {
        return "0.0.0.0";
    }
    return std::string(buf);
}

bool isPrivateLanIpv4(uint32_t ip) noexcept {
    const uint8_t a = static_cast<uint8_t>((ip >> 24) & 0xFFu);
    const uint8_t b = static_cast<uint8_t>((ip >> 16) & 0xFFu);
    if (a == 10u) return true;
    if (a == 192u && b == 168u) return true;
    if (a == 172u && b >= 16u && b <= 31u) return true;
    return false;
}

} // namespace

std::string NetEndpoint::ipString() const {
    return formatIpv4HostOrder(ipv4HostOrder);
}

std::string NetEndpoint::toString() const {
    return ipString() + ":" + std::to_string(port);
}

std::optional<NetEndpoint> parseEndpoint(const std::string& addr, uint16_t defaultPort) {
    const std::string trimmed = trimWhitespace(addr);
    if (trimmed.empty()) {
        return std::nullopt;
    }

    std::string host = trimmed;
    uint16_t port = defaultPort;

    const size_t colonPos = trimmed.find(':');
    if (colonPos != std::string::npos) {
        // Reject multiple colons (IPv6 literals or malformed strings).
        if (trimmed.find(':', colonPos + 1) != std::string::npos) {
            return std::nullopt;
        }
        host = trimmed.substr(0, colonPos);
        const std::string portStr = trimmed.substr(colonPos + 1);
        if (host.empty() || portStr.empty()) {
            return std::nullopt;
        }
        uint32_t parsedPort = 0;
        for (char c : portStr) {
            if (!std::isdigit(static_cast<unsigned char>(c))) {
                return std::nullopt;
            }
            parsedPort = parsedPort * 10u + static_cast<uint32_t>(c - '0');
            if (parsedPort > 65535u) {
                return std::nullopt;
            }
        }
        if (parsedPort == 0u) {
            return std::nullopt;
        }
        port = static_cast<uint16_t>(parsedPort);
    }

    if (port == 0u || host.empty()) {
        return std::nullopt;
    }

    // Fast-path lowercase "localhost" directly to 127.0.0.1.
    std::string hostLower = host;
    std::transform(hostLower.begin(), hostLower.end(), hostLower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (hostLower == "localhost") {
        return NetEndpoint::loopback(port);
    }

    // Fast-path dotted IPv4 literal.
    in_addr numericAddr{};
    if (inet_pton(AF_INET, host.c_str(), &numericAddr) == 1) {
        return NetEndpoint{ntohl(numericAddr.s_addr), port};
    }

    // Fallback: resolve IPv4 hostname via getaddrinfo.
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;

    addrinfo* result = nullptr;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr) {
        return std::nullopt;
    }

    std::optional<NetEndpoint> out;
    for (const addrinfo* ai = result; ai != nullptr; ai = ai->ai_next) {
        if (ai->ai_family == AF_INET && ai->ai_addr != nullptr &&
            ai->ai_addrlen >= sizeof(sockaddr_in)) {
            sockaddr_in sin{};
            std::memcpy(&sin, ai->ai_addr, sizeof(sin));
            out = NetEndpoint{ntohl(sin.sin_addr.s_addr), port};
            break;
        }
    }
    freeaddrinfo(result);
    return out;
}

std::string detectLocalLanIpv4() {
    // 1. Dummy UDP connect to 8.8.8.8:53 queries the OS routing table without sending packets.
    const int probeFd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (probeFd >= 0) {
        sockaddr_in remote{};
        remote.sin_family = AF_INET;
        remote.sin_port = htons(53);
        inet_pton(AF_INET, "8.8.8.8", &remote.sin_addr);

        if (::connect(probeFd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) == 0) {
            sockaddr_in local{};
            socklen_t len = sizeof(local);
            if (::getsockname(probeFd, reinterpret_cast<sockaddr*>(&local), &len) == 0) {
                const uint32_t ip = ntohl(local.sin_addr.s_addr);
                if (ip != 0u && ((ip >> 24) & 0xFFu) != 127u) {
                    ::close(probeFd);
                    return formatIpv4HostOrder(ip);
                }
            }
        }
        ::close(probeFd);
    }

    // 2. Fallback: scan active non-loopback IPv4 interfaces via getifaddrs (works offline).
    ifaddrs* ifaddr = nullptr;
    if (::getifaddrs(&ifaddr) == 0 && ifaddr != nullptr) {
        uint32_t bestIp = 0;
        bool bestIsPrivate = false;
        for (const ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
            if (ifa->ifa_addr == nullptr || ifa->ifa_addr->sa_family != AF_INET) {
                continue;
            }
            if ((ifa->ifa_flags & IFF_UP) == 0 || (ifa->ifa_flags & IFF_LOOPBACK) != 0) {
                continue;
            }
            sockaddr_in sin{};
            std::memcpy(&sin, ifa->ifa_addr, sizeof(sin));
            const uint32_t ip = ntohl(sin.sin_addr.s_addr);
            if (ip == 0u || ((ip >> 24) & 0xFFu) == 127u) {
                continue;
            }
            const bool priv = isPrivateLanIpv4(ip);
            if (bestIp == 0u || (priv && !bestIsPrivate)) {
                bestIp = ip;
                bestIsPrivate = priv;
            }
        }
        ::freeifaddrs(ifaddr);
        if (bestIp != 0u) {
            return formatIpv4HostOrder(bestIp);
        }
    }

    return "127.0.0.1";
}

std::vector<uint32_t> detectLocalBroadcastIpv4s() {
    std::vector<uint32_t> out;
    ifaddrs* ifaddr = nullptr;
    if (::getifaddrs(&ifaddr) != 0 || ifaddr == nullptr) {
        return out;
    }

    for (const ifaddrs* ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next) {
        if (ifa->ifa_addr == nullptr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if ((ifa->ifa_flags & IFF_UP) == 0 ||
            (ifa->ifa_flags & IFF_LOOPBACK) != 0 ||
            (ifa->ifa_flags & IFF_BROADCAST) == 0 ||
            ifa->ifa_broadaddr == nullptr ||
            ifa->ifa_broadaddr->sa_family != AF_INET) {
            continue;
        }
        sockaddr_in bcast{};
        std::memcpy(&bcast, ifa->ifa_broadaddr, sizeof(bcast));
        const uint32_t bcastIp = ntohl(bcast.sin_addr.s_addr);
        if (bcastIp != 0u && bcastIp != 0xFFFFFFFFu &&
            std::find(out.begin(), out.end(), bcastIp) == out.end()) {
            out.push_back(bcastIp);
        }
    }
    ::freeifaddrs(ifaddr);
    return out;
}

UdpSocket::~UdpSocket() {
    close();
}

UdpSocket::UdpSocket(UdpSocket&& other) noexcept
    : fd_(std::exchange(other.fd_, -1)),
      localPort_(std::exchange(other.localPort_, 0)) {}

UdpSocket& UdpSocket::operator=(UdpSocket&& other) noexcept {
    if (this != &other) {
        close();
        fd_ = std::exchange(other.fd_, -1);
        localPort_ = std::exchange(other.localPort_, 0);
    }
    return *this;
}

bool UdpSocket::open(uint16_t bindPort, bool enableBroadcast, bool reuseAddr) {
    close();

    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return false;
    }

    if (reuseAddr) {
        const int opt = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    }

    if (enableBroadcast) {
        const int opt = 1;
        if (::setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &opt, sizeof(opt)) != 0) {
            ::close(fd);
            return false;
        }
    }

    // Request comfortable receive/send buffers for bursty snapshots + 50Hz voice frames.
    const int bufSize = 262144;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &bufSize, sizeof(bufSize));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &bufSize, sizeof(bufSize));

    // Set non-blocking mode.
    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
        ::close(fd);
        return false;
    }

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    bindAddr.sin_port = htons(bindPort);

    if (::bind(fd, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr)) != 0) {
        ::close(fd);
        return false;
    }

    sockaddr_in bound{};
    socklen_t boundLen = sizeof(bound);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &boundLen) != 0) {
        ::close(fd);
        return false;
    }

    fd_ = fd;
    localPort_ = ntohs(bound.sin_port);
    return true;
}

void UdpSocket::close() {
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
    localPort_ = 0;
}

int UdpSocket::sendTo(const NetEndpoint& dest, const uint8_t* data, size_t size) const {
    if (fd_ < 0 || !dest.isValid() || (data == nullptr && size > 0)) {
        return -1;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(dest.ipv4HostOrder);
    addr.sin_port = htons(dest.port);

    ssize_t sent = 0;
    do {
        sent = ::sendto(fd_,
                        data,
                        size,
                        MSG_NOSIGNAL,
                        reinterpret_cast<const sockaddr*>(&addr),
                        sizeof(addr));
    } while (sent < 0 && errno == EINTR);

    if (sent < 0) {
        return -1;
    }
    return static_cast<int>(sent);
}

int UdpSocket::recvFrom(uint8_t* buf, size_t maxLen, NetEndpoint& outSender) const {
    if (fd_ < 0 || buf == nullptr || maxLen == 0) {
        return -1;
    }

    sockaddr_in sender{};
    socklen_t senderLen = sizeof(sender);

    ssize_t received = 0;
    do {
        received = ::recvfrom(fd_,
                              buf,
                              maxLen,
                              0,
                              reinterpret_cast<sockaddr*>(&sender),
                              &senderLen);
    } while (received < 0 && errno == EINTR);

    if (received < 0) {
        if (errno == EWOULDBLOCK || errno == EAGAIN) {
            return 0;
        }
        return -1;
    }

    outSender.ipv4HostOrder = ntohl(sender.sin_addr.s_addr);
    outSender.port = ntohs(sender.sin_port);
    return static_cast<int>(received);
}

} // namespace horror
