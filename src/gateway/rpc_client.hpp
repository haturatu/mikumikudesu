#pragma once
#include <nlohmann/json.hpp>
#include <string>

namespace dayo::gateway {
using Json = nlohmann::json;
inline constexpr std::size_t maxRequest = 1024 * 1024;

// One connection per call keeps simultaneous HTTP and WebSocket replies independent.
class RpcClient {
  public:
    explicit RpcClient(std::string path);
    Json request(const Json& message) const;
    Json call(const std::string& method, const Json& params) const;

  private:
    std::string path_;
};
} // namespace dayo::gateway
