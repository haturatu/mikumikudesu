#pragma once
#include "oatpp-websocket/ConnectionHandler.hpp"
#include "rpc_client.hpp"

namespace dayo::gateway {
std::shared_ptr<oatpp::websocket::ConnectionHandler> webSockets(const RpcClient& client);
}
