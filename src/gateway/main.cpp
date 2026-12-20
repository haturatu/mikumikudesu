#include "controller.hpp"
#include "oatpp/network/Server.hpp"
#include "oatpp/network/tcp/server/ConnectionProvider.hpp"
#include "oatpp/web/protocol/http/outgoing/ResponseFactory.hpp"
#include "oatpp/web/server/HttpConnectionHandler.hpp"
#include "oatpp/web/server/interceptor/RequestInterceptor.hpp"
#include <algorithm>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <iostream>

namespace {
using namespace oatpp::web;
using namespace dayo::gateway;
using Status = protocol::http::Status;
using Factory = protocol::http::outgoing::ResponseFactory;

class Authorize final : public server::interceptor::RequestInterceptor {
    std::string expected_;
    bool valid(const oatpp::String& auth) const {
        if (!auth || auth->size() != expected_.size())
            return false;
        unsigned difference = 0;
        for (std::size_t i = 0; i < expected_.size(); ++i)
            difference |= static_cast<unsigned>((*auth)[i] ^ expected_[i]);
        return difference == 0;
    }

  public:
    explicit Authorize(const std::string& token) : expected_("Bearer " + token) {
        if (token.size() < 32 || !std::ranges::all_of(token, [](unsigned char c) { return c >= 33 && c <= 126; }))
            throw std::invalid_argument("Set DAYO_API_TOKEN to at least 32 printable non-space ASCII characters");
    }
    std::shared_ptr<OutgoingResponse> intercept(const std::shared_ptr<IncomingRequest>& request) override {
        const auto& line = request->getStartingLine();
        const auto path = line.path.toString();
        const bool docs = line.method.toString() == "GET" &&
                          (path == "/docs" || path == "/openapi.json" || path == "/swagger/swagger-ui.css" ||
                           path == "/swagger/swagger-ui-bundle.js");
        if (!docs && !valid(request->getHeader("Authorization"))) {
            auto response = Factory::createResponse(Status::CODE_401, "Bearer token required");
            response->putHeader("WWW-Authenticate", "Bearer");
            response->putHeader("Connection", "close");
            return response;
        }
        if (request->getHeader("Transfer-Encoding"))
            return Factory::createResponse(Status::CODE_400, "Use Content-Length");
        if (auto length = request->getHeader("Content-Length")) {
            std::size_t size = 0;
            const auto end = length->data() + length->size();
            const auto parsed = std::from_chars(length->data(), end, size);
            if (parsed.ec != std::errc{} || parsed.ptr != end || size > maxRequest)
                return Factory::createResponse(Status::CODE_413, "Body exceeds 1 MiB");
        }
        return nullptr;
    }
};

void run(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--help") {
        std::cout << "dayo-gateway [--socket PATH] [--port 8765] | --openapi\n";
        return;
    }
    auto router = server::HttpRouter::createShared();
    if (argc == 2 && std::string_view(argv[1]) == "--openapi") {
        std::cout << configure(router, RpcClient("unused")) << '\n';
        return;
    }
    const char* env = std::getenv("DAYO_SOCKET");
    std::string path = env ? env : "";
    std::uint16_t port = 8765;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view key = argv[i];
        if (i + 1 >= argc)
            throw std::invalid_argument("Missing option value");
        const std::string_view value = argv[i + 1];
        if (key == "--socket")
            path = value;
        else if (key == "--port") {
            const auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, port);
            if (parsed.ec != std::errc{} || parsed.ptr != end || port == 0)
                throw std::invalid_argument("Invalid port");
        } else
            throw std::invalid_argument("Unknown option");
    }
    const char* secret = std::getenv("DAYO_API_TOKEN");
    auto auth = std::make_shared<Authorize>(secret ? secret : "");
    configure(router, RpcClient(path));
    auto handler = server::HttpConnectionHandler::createShared(router);
    handler->addRequestInterceptor(auth);
    auto provider = oatpp::network::tcp::server::ConnectionProvider::createShared(
        {"127.0.0.1", port, oatpp::network::Address::IP_4});
    oatpp::network::Server gateway(provider, handler);
    std::cout << "[INFO] Renderer gateway http://127.0.0.1:" << port << "/docs" << std::endl;
    gateway.run();
}
} // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);
    oatpp::base::Environment::init(nullptr);
    int status = 0;
    try {
        run(argc, argv);
    } catch (const std::exception& e) {
        std::cerr << "[FATAL] " << e.what() << '\n';
        status = 1;
    }
    oatpp::base::Environment::destroy();
    return status;
}
