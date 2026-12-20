#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>

namespace dayo::app {
using RpcHandler = std::function<nlohmann::json(std::string_view, const nlohmann::json&)>;
class MethodNotFound : public std::runtime_error {
  public:
    using std::runtime_error::runtime_error;
};

// Nonblocking, bounded input queues. Only the owner of the render loop calls poll().
class RpcServer {
  public:
    explicit RpcServer(const std::filesystem::path& path);
    ~RpcServer();
    void poll(const RpcHandler& handler);

  private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace dayo::app
