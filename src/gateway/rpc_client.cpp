#include "rpc_client.hpp"
#include <array>
#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace dayo::gateway {
namespace {
struct Socket {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    ~Socket() {
        if (fd >= 0)
            close(fd);
    }
};
} // namespace
RpcClient::RpcClient(std::string path) : path_(std::move(path)) {
    if (path_.empty() || path_.size() >= sizeof(sockaddr_un::sun_path))
        throw std::invalid_argument("Specify a valid renderer socket path");
}
Json RpcClient::call(const std::string& method, const Json& params) const {
    return request({{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}});
}
Json RpcClient::request(const Json& message) const {
    if (!message.is_object() || !message.contains("jsonrpc") || message["jsonrpc"] != "2.0" ||
        !message.contains("id") || !message.contains("method") || !message["method"].is_string())
        return {{"jsonrpc", "2.0"},
                {"id", nullptr},
                {"error", {{"code", -32600}, {"message", "Expected one request with id"}}}};
    if (message["method"] == "server.shutdown")
        return {
            {"jsonrpc", "2.0"}, {"id", message["id"]}, {"error", {{"code", -32601}, {"message", "Local socket only"}}}};
    auto wire = message.dump();
    if (wire.size() > maxRequest)
        throw std::invalid_argument("Request too large");
    wire += '\n';
    Socket connection;
    const int fd = connection.fd;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path_.c_str(), path_.size() + 1);
    const timeval timeout{120, 0};
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) < 0 ||
        connect(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0)
        throw std::runtime_error("Renderer unavailable");
    ucred peer{};
    socklen_t length = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) < 0 || peer.uid != geteuid())
        throw std::runtime_error("Unexpected renderer owner");
    for (std::size_t sent = 0; sent < wire.size();) {
        const auto n = send(fd, wire.data() + sent, wire.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            throw std::runtime_error("Renderer write failed");
        sent += static_cast<std::size_t>(n);
    }
    std::string line;
    std::array<char, 8192> buffer{};
    while (line.size() <= 8 * maxRequest) {
        const auto n = recv(fd, buffer.data(), buffer.size(), 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        line.append(buffer.data(), static_cast<std::size_t>(n));
        if (line.back() == '\n') {
            auto reply = Json::parse(line, nullptr, false);
            if (reply.is_object() && reply.contains("id") && reply["id"] == message["id"] &&
                (reply.contains("result") || reply.contains("error")))
                return reply;
            break;
        }
    }
    throw std::runtime_error("Invalid renderer reply or timeout");
}
} // namespace dayo::gateway
