#include "websocket.hpp"
#include <chrono>
#include <thread>

namespace dayo::gateway {
namespace {
using WebSocket = oatpp::websocket::WebSocket;
class Listener final : public WebSocket::Listener {
    RpcClient client_;
    std::string input_;

  public:
    explicit Listener(const RpcClient& client) : client_(client) {}
    void onPing(const WebSocket& socket, const oatpp::String& message) override {
        socket.sendPong(message);
    }
    void onPong(const WebSocket&, const oatpp::String&) override {}
    void onClose(const WebSocket& socket, v_uint16, const oatpp::String&) override {
        socket.stopListening();
    }
    void readMessage(const WebSocket& socket, v_uint8 opcode, p_char8 data, oatpp::v_io_size size) override {
        if (size < 0 || static_cast<std::size_t>(size) > maxRequest - input_.size() || opcode == 2) {
            socket.sendClose(1009, "Expected JSON text up to 1 MiB");
            socket.stopListening();
            return;
        }
        if (size > 0) {
            input_.append(reinterpret_cast<const char*>(data), static_cast<std::size_t>(size));
            return;
        }
        const auto message = Json::parse(input_, nullptr, false);
        input_.clear();
        Json reply;
        try {
            if (message.is_discarded())
                reply = {
                    {"jsonrpc", "2.0"}, {"id", nullptr}, {"error", {{"code", -32700}, {"message", "Parse error"}}}};
            else if (message.is_object() && message.contains("method") && message["method"] == "job.watch" &&
                     message.contains("id") && message.contains("jsonrpc") && message["jsonrpc"] == "2.0") {
                for (;;) {
                    reply = client_.call("job.status", message.value("params", Json::object()));
                    reply["id"] = message["id"];
                    if (reply.contains("error"))
                        break;
                    const auto& state = reply.at("result");
                    if (state.at("status") != "queued" && state.at("status") != "running")
                        break;
                    socket.sendOneFrameText(
                        Json{{"jsonrpc", "2.0"}, {"method", "job.progress"}, {"params", state}}.dump());
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                }
            } else
                reply = client_.request(message);
        } catch (const std::exception& e) {
            reply = {{"jsonrpc", "2.0"},
                     {"id", message.is_object() ? message.value("id", Json(nullptr)) : Json(nullptr)},
                     {"error", {{"code", -32000}, {"message", e.what()}}}};
        }
        socket.sendOneFrameText(reply.dump());
    }
};
class Connections final : public oatpp::websocket::ConnectionHandler::SocketInstanceListener {
    RpcClient client_;

  public:
    explicit Connections(const RpcClient& client) : client_(client) {}
    void onAfterCreate(const WebSocket& socket, const std::shared_ptr<const ParameterMap>&) override {
        socket.setListener(std::make_shared<Listener>(client_));
    }
    void onBeforeDestroy(const WebSocket&) override {}
};
} // namespace
std::shared_ptr<oatpp::websocket::ConnectionHandler> webSockets(const RpcClient& client) {
    auto handler = oatpp::websocket::ConnectionHandler::createShared();
    handler->setSocketInstanceListener(std::make_shared<Connections>(client));
    return handler;
}
} // namespace dayo::gateway
