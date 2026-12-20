#include "app/rpc_server.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <list>
#include <system_error>
#ifdef __linux__
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace dayo::app {
#ifdef __linux__
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
constexpr std::size_t maxLine = 1024 * 1024;

Json error(const Json& id, int code, std::string_view message) {
    return {{"jsonrpc", "2.0"}, {"id", id}, {"error", {{"code", code}, {"message", message}}}};
}
Json dispatch(const Json& request, const RpcHandler& handler) {
    if (!request.is_object() || !request.contains("jsonrpc") || request["jsonrpc"] != "2.0" ||
        !request.contains("method") || !request["method"].is_string())
        return error(nullptr, -32600, "Invalid request");
    const auto id = request.value("id", Json(nullptr));
    if (!id.is_string() && !id.is_number() && !id.is_null())
        return error(nullptr, -32600, "Invalid id");
    Json response;
    try {
        const auto params = request.value("params", Json::object());
        if (!params.is_object())
            throw std::invalid_argument("Expected named parameters");
        auto result = handler(request["method"].get_ref<const std::string&>(), params);
        response = {{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}};
    } catch (const MethodNotFound& e) {
        response = error(id, -32601, e.what());
    } catch (const Json::exception& e) {
        response = error(id, -32602, e.what());
    } catch (const std::invalid_argument& e) {
        response = error(id, -32602, e.what());
    } catch (const std::exception& e) {
        response = error(id, -32000, e.what());
    }
    return request.contains("id") ? response : Json(nullptr);
}
std::string reply(std::string_view line, const RpcHandler& handler) {
    const auto request = Json::parse(line, nullptr, false);
    Json result;
    if (request.is_discarded())
        result = error(nullptr, -32700, "Parse error");
    else if (request.is_array()) {
        if (request.empty() || request.size() > 32)
            result = error(nullptr, -32600, "Expected 1 to 32 batch entries");
        else {
            for (const auto& entry : request) {
                auto value = dispatch(entry, handler);
                if (!value.is_null())
                    result.push_back(std::move(value));
            }
        }
    } else
        result = dispatch(request, handler);
    if (result.is_null())
        return {};
    return result.dump(-1, ' ', false, Json::error_handler_t::replace) + "\n";
}

struct Peer {
    explicit Peer(int descriptor) : fd(descriptor) {}
    ~Peer() {
        ::close(fd);
    }
    Peer(const Peer&) = delete;
    Peer& operator=(const Peer&) = delete;
    int fd;
    std::string input, output;
    Clock::time_point lastActive = Clock::now();
    bool pump(const RpcHandler& handler) {
        if (Clock::now() - lastActive > std::chrono::seconds(60))
            return false;
        if (output.empty()) {
            if (input.find('\n') == std::string::npos) {
                std::array<char, 16384> buffer;
                const auto count = recv(fd, buffer.data(), buffer.size(), 0);
                if (count < 0)
                    return errno == EAGAIN || errno == EINTR;
                if (count == 0)
                    return false;
                lastActive = Clock::now();
                input.append(buffer.data(), static_cast<std::size_t>(count));
            }
            const auto end = input.find('\n');
            if (end == std::string::npos)
                return input.size() <= maxLine;
            if (end > maxLine)
                return false;
            output = reply(std::string_view(input).substr(0, end), handler);
            input.erase(0, end + 1);
        }
        if (!output.empty()) {
            const auto count = send(fd, output.data(), output.size(), MSG_NOSIGNAL);
            if (count < 0)
                return errno == EAGAIN || errno == EINTR;
            output.erase(0, static_cast<std::size_t>(count));
            lastActive = Clock::now();
        }
        return true;
    }
};
} // namespace

struct RpcServer::State {
    int fd{-1};
    std::filesystem::path bound;
    struct stat identity {};
    std::list<Peer> peers;
    ~State() {
        if (fd >= 0)
            ::close(fd);
        struct stat current {};
        if (!bound.empty() && lstat(bound.c_str(), &current) == 0 && current.st_ino == identity.st_ino &&
            current.st_dev == identity.st_dev && S_ISSOCK(current.st_mode))
            ::unlink(bound.c_str());
    }
};

RpcServer::RpcServer(const std::filesystem::path& path) : state_(std::make_unique<State>()) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto absolute = std::filesystem::absolute(path);
    if (absolute.native().size() >= sizeof(address.sun_path))
        throw std::invalid_argument("Socket path too long");
    std::memcpy(address.sun_path, absolute.c_str(), absolute.native().size() + 1);
    auto& s = *state_;
    s.fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (s.fd < 0 || bind(s.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0)
        throw std::system_error(errno, std::generic_category(), "Cannot bind " + absolute.string());
    s.bound = absolute;
    if (lstat(absolute.c_str(), &s.identity) < 0 || chmod(absolute.c_str(), 0600) < 0 || listen(s.fd, 16) < 0)
        throw std::system_error(errno, std::generic_category(), "Cannot start RPC listener");
}
void RpcServer::poll(const RpcHandler& handler) {
    auto& s = *state_;
    if (s.peers.size() < 16) {
        const int fd = accept4(s.fd, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd >= 0) {
            ucred credentials{};
            socklen_t size = sizeof(credentials);
            if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &credentials, &size) == 0 && credentials.uid == geteuid())
                s.peers.emplace_back(fd);
            else
                ::close(fd);
        }
    }
    s.peers.remove_if([&](Peer& peer) { return !peer.pump(handler); });
}
#else
struct RpcServer::State {};
RpcServer::RpcServer(const std::filesystem::path&) {
    throw std::runtime_error("Local renderer RPC requires Linux");
}
void RpcServer::poll(const RpcHandler&) {}
#endif
RpcServer::~RpcServer() = default;
} // namespace dayo::app
