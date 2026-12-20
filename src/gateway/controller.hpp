#pragma once

#include "oatpp/web/server/HttpRouter.hpp"
#include "rpc_client.hpp"

namespace dayo::gateway {
std::string configure(const std::shared_ptr<oatpp::web::server::HttpRouter>& router, const RpcClient& client);
}
