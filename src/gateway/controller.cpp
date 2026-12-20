#include "controller.hpp"
#include "dto.hpp"
#include "oatpp-swagger/Generator.hpp"
#include "oatpp-websocket/Handshaker.hpp"
#include "oatpp/parser/json/mapping/ObjectMapper.hpp"
#include "oatpp/web/server/api/ApiController.hpp"
#include "websocket.hpp"
#include <filesystem>
#include <fstream>

namespace dayo::gateway {
namespace {
using Mapper = oatpp::parser::json::mapping::ObjectMapper;
using Api = oatpp::web::server::api::ApiController;
using Response = std::shared_ptr<Api::OutgoingResponse>;
using Request = std::shared_ptr<Api::IncomingRequest>;
using Status = oatpp::web::protocol::http::Status;

std::shared_ptr<Mapper> newMapper() {
    auto writer = oatpp::parser::json::mapping::Serializer::Config::createShared();
    writer->includeNullFields = false;
    auto reader = oatpp::parser::json::mapping::Deserializer::Config::createShared();
    reader->allowUnknownFields = false;
    return Mapper::createShared(writer, reader);
}

#include OATPP_CODEGEN_BEGIN(ApiController)
class RendererController final : public Api {
    RpcClient client_;
    Response json(const Status& status, const Json& body) const {
        auto response = createResponse(status, body.dump());
        response->putHeader("Content-Type", "application/json");
        return response;
    }
    Response invoke(const std::string& method, const Json& params, const Status& status) const {
        try {
            const auto reply = client_.call(method, params);
            if (reply.contains("result"))
                return json(status, reply.at("result"));
            const auto& error = reply.at("error");
            const auto code = error.at("code").get<int>();
            return json(code == -32601   ? Status::CODE_404
                        : code == -32602 ? Status::CODE_400
                                         : Status::CODE_409,
                        {{"code", code}, {"error", error.at("message")}});
        } catch (const std::invalid_argument& e) {
            return json(Status::CODE_400, {{"code", -32602}, {"error", e.what()}});
        } catch (const std::exception&) {
            return json(Status::CODE_502, {{"code", -32000}, {"error", "Renderer unavailable"}});
        }
    }
    template <class T = void>
    Response forward(const std::string& method, const Request& request, const Status& status) const {
        auto body = request->getHeader("Content-Length") ? request->readBodyToString() : oatpp::String("{}");
        if (!body || body->empty())
            body = "{}";
        auto params = Json::parse(*body, nullptr, false);
        if (!params.is_object())
            return json(Status::CODE_400, {{"code", -32602}, {"error", "Expected a JSON object"}});
        if constexpr (!std::is_void_v<T>) {
            try {
                const auto dto = getDefaultObjectMapper()->readFromString<oatpp::Object<T>>(body);
                if (!dto)
                    throw std::invalid_argument("Invalid body");
                for (const auto* field : oatpp::Object<T>::getPropertiesList()) {
                    if (field->info.required && !params.contains(field->name))
                        throw std::invalid_argument(std::string("Missing field: ") + field->name);
                }
                // Preserve omitted defaults and original numeric ranges for RenderService.
                for (const auto& [key, value] : params.items()) {
                    if (value.is_null() || !oatpp::Object<T>::getPropertiesMap().contains(key))
                        throw std::invalid_argument("Invalid field: " + key);
                }
            } catch (const std::exception& e) {
                return json(Status::CODE_400, {{"code", -32602}, {"error", e.what()}});
            }
        } else if (!params.empty())
            return json(Status::CODE_400, {{"code", -32602}, {"error", "No arguments expected"}});
        return invoke(method, params, status);
    }

  public:
    explicit RendererController(const RpcClient& client) : Api(newMapper()), client_(client) {}
    ENDPOINT_INFO(sceneLoad) {
        info->summary = "Replace the scene with a trusted .dayo project";
        info->tags.push_back("scene");
        info->addConsumes<Object<PathDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<PathDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/scene/load", sceneLoad, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<PathDto>("scene.load", request, Status::CODE_200);
    }

    ENDPOINT_INFO(sceneSave) {
        info->summary = "Save a .dayo project";
        info->tags.push_back("scene");
        info->addConsumes<Object<SaveDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<PathDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/scene/save", sceneSave, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<SaveDto>("scene.save", request, Status::CODE_200);
    }

    ENDPOINT_INFO(sceneClear) {
        info->summary = "Discard the current scene";
        info->tags.push_back("scene");
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/scene/clear", sceneClear, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("scene.clear", request, Status::CODE_200);
    }

    ENDPOINT_INFO(modelLoad) {
        info->summary = "Add a model";
        info->tags.push_back("model");
        info->addConsumes<Object<PathDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<ModelIdDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/model/load", modelLoad, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<PathDto>("model.load", request, Status::CODE_200);
    }

    ENDPOINT_INFO(modelList) {
        info->summary = "List loaded models";
        info->tags.push_back("model");
        info->addResponse<List<Object<ModelDto>>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/model/list", modelList, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("model.list", request, Status::CODE_200);
    }

    ENDPOINT_INFO(modelRemove) {
        info->summary = "Remove a model";
        info->tags.push_back("model");
        info->addConsumes<Object<ModelTargetDto>>("application/json");
        info->body.required = false;
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/model/remove", modelRemove, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<ModelTargetDto>("model.remove", request, Status::CODE_200);
    }

    ENDPOINT_INFO(motionLoad) {
        info->summary = "Import VMD or VMdayo motion";
        info->tags.push_back("motion");
        info->addConsumes<Object<MotionDto>>("application/json");
        info->body.required = true;
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/motion/load", motionLoad, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<MotionDto>("motion.load", request, Status::CODE_200);
    }

    ENDPOINT_INFO(effectLoad) {
        info->summary = "Load an FX graph";
        info->tags.push_back("effect");
        info->addConsumes<Object<EffectDto>>("application/json");
        info->body.required = true;
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/effect/load", effectLoad, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<EffectDto>("effect.load", request, Status::CODE_200);
    }

    ENDPOINT_INFO(timelineGet) {
        info->summary = "Read playback state";
        info->tags.push_back("timeline");
        info->addResponse<Object<TimelineDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/timeline/get", timelineGet, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("timeline.get", request, Status::CODE_200);
    }

    ENDPOINT_INFO(timelineSeek) {
        info->summary = "Seek to a frame";
        info->tags.push_back("timeline");
        info->addConsumes<Object<SeekDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<TimelineDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/timeline/seek", timelineSeek, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<SeekDto>("timeline.seek", request, Status::CODE_200);
    }

    ENDPOINT_INFO(timelinePlay) {
        info->summary = "Start playback";
        info->tags.push_back("timeline");
        info->addResponse<Object<TimelineDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/timeline/play", timelinePlay, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("timeline.play", request, Status::CODE_200);
    }

    ENDPOINT_INFO(timelinePause) {
        info->summary = "Pause playback";
        info->tags.push_back("timeline");
        info->addResponse<Object<TimelineDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/timeline/pause", timelinePause, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("timeline.pause", request, Status::CODE_200);
    }

    ENDPOINT_INFO(cameraGet) {
        info->summary = "Read the camera";
        info->tags.push_back("camera");
        info->addResponse<Object<CameraStateDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/camera/get", cameraGet, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("camera.get", request, Status::CODE_200);
    }

    ENDPOINT_INFO(cameraSet) {
        info->summary = "Adjust the manual camera";
        info->tags.push_back("camera");
        info->addConsumes<Object<CameraDto>>("application/json");
        info->body.required = false;
        info->addResponse<Object<CameraStateDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/camera/set", cameraSet, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<CameraDto>("camera.set", request, Status::CODE_200);
    }

    ENDPOINT_INFO(lightSet) {
        info->summary = "Insert a light key";
        info->tags.push_back("light");
        info->addConsumes<Object<LightDto>>("application/json");
        info->body.required = false;
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/light/set", lightSet, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<LightDto>("light.set", request, Status::CODE_200);
    }

    ENDPOINT_INFO(boneSetTransform) {
        info->summary = "Insert a bone key";
        info->tags.push_back("bone");
        info->addConsumes<Object<BoneDto>>("application/json");
        info->body.required = true;
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/bone/setTransform", boneSetTransform, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<BoneDto>("bone.setTransform", request, Status::CODE_200);
    }

    ENDPOINT_INFO(morphSetWeight) {
        info->summary = "Insert a morph key";
        info->tags.push_back("morph");
        info->addConsumes<Object<MorphDto>>("application/json");
        info->body.required = true;
        info->addResponse<Boolean>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/morph/setWeight", morphSetWeight, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<MorphDto>("morph.setWeight", request, Status::CODE_200);
    }

    ENDPOINT_INFO(rendererCapabilities) {
        info->summary = "Inspect device capabilities";
        info->tags.push_back("renderer");
        info->addResponse<Object<CapabilitiesDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/renderer/capabilities", rendererCapabilities,
             REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("renderer.capabilities", request, Status::CODE_200);
    }

    ENDPOINT_INFO(rendererList) {
        info->summary = "List renderer availability";
        info->tags.push_back("renderer");
        info->addResponse<List<Object<RendererDto>>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/renderer/list", rendererList, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward("renderer.list", request, Status::CODE_200);
    }

    ENDPOINT_INFO(rendererSelect) {
        info->summary = "Select a renderer";
        info->tags.push_back("renderer");
        info->addConsumes<Object<RendererSelectDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<CapabilitiesDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/renderer/select", rendererSelect, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<RendererSelectDto>("renderer.select", request, Status::CODE_200);
    }

    ENDPOINT_INFO(rendererConfigure) {
        info->summary = "Configure preview and output sampling";
        info->tags.push_back("renderer");
        info->addConsumes<Object<ConfigureDto>>("application/json");
        info->body.required = false;
        info->addResponse<Object<SettingsDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/renderer/configure", rendererConfigure, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<ConfigureDto>("renderer.configure", request, Status::CODE_200);
    }

    ENDPOINT_INFO(renderFrame) {
        info->summary = "Queue a still image";
        info->tags.push_back("render");
        info->addConsumes<Object<FrameDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<JobDto>>(Status::CODE_202, "application/json");
    }
    ENDPOINT("POST", "/v1/render/frame", renderFrame, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<FrameDto>("render.frame", request, Status::CODE_202);
    }

    ENDPOINT_INFO(renderSequence) {
        info->summary = "Queue a numbered image sequence";
        info->tags.push_back("render");
        info->addConsumes<Object<SequenceDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<JobDto>>(Status::CODE_202, "application/json");
    }
    ENDPOINT("POST", "/v1/render/sequence", renderSequence, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<SequenceDto>("render.sequence", request, Status::CODE_202);
    }

    ENDPOINT_INFO(renderVideo) {
        info->summary = "Queue a video-only MP4 export";
        info->tags.push_back("render");
        info->addConsumes<Object<VideoDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<JobDto>>(Status::CODE_202, "application/json");
    }
    ENDPOINT("POST", "/v1/render/video", renderVideo, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<VideoDto>("render.video", request, Status::CODE_202);
    }

    ENDPOINT_INFO(jobStatus) {
        info->summary = "Inspect an export";
        info->tags.push_back("job");
        info->addConsumes<Object<JobIdDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<JobDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/job/status", jobStatus, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<JobIdDto>("job.status", request, Status::CODE_200);
    }

    ENDPOINT_INFO(jobCancel) {
        info->summary = "Cancel an export";
        info->tags.push_back("job");
        info->addConsumes<Object<JobIdDto>>("application/json");
        info->body.required = true;
        info->addResponse<Object<JobDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("POST", "/v1/job/cancel", jobCancel, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return forward<JobIdDto>("job.cancel", request, Status::CODE_200);
    }

    ENDPOINT_INFO(capabilities) {
        info->summary = "Inspect device capabilities";
        info->addResponse<Object<ErrorDto>>(Status::CODE_502, "application/json");
        info->addResponse<Object<CapabilitiesDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("GET", "/v1/renderer/capabilities", capabilities) {
        return invoke("renderer.capabilities", Json::object(), Status::CODE_200);
    }
    ENDPOINT_INFO(statusById) {
        info->summary = "Inspect an export by ID";
        info->addResponse<Object<JobDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("GET", "/v1/jobs/{jobId}", statusById, PATH(String, jobId)) {
        return invoke("job.status", {{"jobId", *jobId}}, Status::CODE_200);
    }
    ENDPOINT_INFO(cancelById) {
        info->summary = "Cancel an export by ID";
        info->addResponse<Object<JobDto>>(Status::CODE_200, "application/json");
    }
    ENDPOINT("DELETE", "/v1/jobs/{jobId}", cancelById, PATH(String, jobId)) {
        return invoke("job.cancel", {{"jobId", *jobId}}, Status::CODE_200);
    }
};

class TransportController final : public Api {
    RpcClient client_;
    std::shared_ptr<oatpp::websocket::ConnectionHandler> sockets_;
    oatpp::String specification_;
    Response asset(const char* filename, const char* mime) const {
        const auto dir = std::filesystem::read_symlink("/proc/self/exe").parent_path();
        auto path = dir / "swagger" / filename;
        if (!std::filesystem::exists(path))
            path = dir / "../share/mikumikudesu/swagger" / filename;
        std::ifstream input(path, std::ios::binary);
        if (!input)
            return createResponse(Status::CODE_404, "Swagger asset missing");
        const std::string data(std::istreambuf_iterator<char>{input}, {});
        auto response = createResponse(Status::CODE_200, data);
        response->putHeader("Content-Type", mime);
        return response;
    }

  public:
    TransportController(const RpcClient& client, const std::string& schema)
        : Api(newMapper()), client_(client), sockets_(webSockets(client)), specification_(schema) {}
    ENDPOINT("GET", "/v1/ws", upgrade, REQUEST(std::shared_ptr<IncomingRequest>, request)) {
        return oatpp::websocket::Handshaker::serversideHandshake(request->getHeaders(), sockets_);
    }
    ENDPOINT("POST", "/rpc", rpc, BODY_STRING(String, body)) {
        try {
            auto message = Json::parse(body ? *body : "", nullptr, false);
            const Json reply = message.is_discarded() ? Json{{"jsonrpc", "2.0"},
                                                             {"id", nullptr},
                                                             {"error", {{"code", -32700}, {"message", "Parse error"}}}}
                                                      : client_.request(message);
            auto response = createResponse(Status::CODE_200, reply.dump());
            response->putHeader("Content-Type", "application/json");
            return response;
        } catch (const std::exception&) {
            return createResponse(Status::CODE_502, "Renderer unavailable");
        }
    }
    ENDPOINT("GET", "/openapi.json", specification) {
        auto response = createResponse(Status::CODE_200, specification_);
        response->putHeader("Content-Type", "application/json");
        return response;
    }
    ENDPOINT("GET", "/swagger/swagger-ui.css", styles) {
        return asset("swagger-ui.css", "text/css");
    }
    ENDPOINT("GET", "/swagger/swagger-ui-bundle.js", bundle) {
        return asset("swagger-ui-bundle.js", "application/javascript");
    }
    ENDPOINT("GET", "/docs", docs) {
        auto response = createResponse(Status::CODE_200, R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>mikumikudesu Renderer API</title><link rel="stylesheet" href="/swagger/swagger-ui.css"></head>
<body><div id="swagger-ui"></div><script src="/swagger/swagger-ui-bundle.js"></script>
<script>SwaggerUIBundle({url:"/openapi.json",dom_id:"#swagger-ui",validatorUrl:null,deepLinking:true});</script></body></html>)HTML");
        response->putHeader("Content-Type", "text/html; charset=utf-8");
        response->putHeader("Content-Security-Policy",
                            "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; "
                            "img-src 'self' data:; frame-ancestors 'none'");
        return response;
    }
};
#include OATPP_CODEGEN_END(ApiController)

Json openApi(RendererController& controller) {
    auto info =
        oatpp::swagger::DocumentInfo::Builder().setTitle("mikumikudesu Renderer API").setVersion("1.0.0").build();
    oatpp::swagger::Generator generator(std::make_shared<oatpp::swagger::Generator::Config>());
    const auto document = generator.generateDocument(info, controller.getEndpoints());
    auto spec = Json::parse(*controller.getDefaultObjectMapper()->writeToString(document));
    spec["components"]["securitySchemes"]["bearerAuth"] = {{"type", "http"}, {"scheme", "bearer"}};
    spec["security"] = Json::array({{{"bearerAuth", Json::array()}}});
    // Authentication is applied once by the server interceptor, including the upgrade route.
    for (auto& [path, item] : spec["paths"].items()) {
        for (auto& [verb, operation] : item.items()) {
            auto& responses = operation["responses"];
            for (const auto code : {"400", "404", "409", "502"}) {
                responses[code] = {
                    {"description", "Renderer request error"},
                    {"content", {{"application/json", {{"schema", {{"$ref", "#/components/schemas/ErrorDto"}}}}}}}};
            }
            responses["401"] = {{"description", "Bearer token required"}};
            responses["413"] = {{"description", "Request exceeds 1 MiB"}};
        }
    }
    auto& schemas = spec["components"]["schemas"];
    for (auto& [name, schema] : schemas.items()) {
        if (schema.contains("required") && schema["required"].empty())
            schema.erase("required");
        auto& props = schema["properties"];
        for (auto& [field, attr] : props.items()) {
            if (field == "width" || field == "height") {
                attr["minimum"] = 1;
                attr["maximum"] = 8192;
            }
            if (field == "samples") {
                attr["minimum"] = 1;
                attr["maximum"] = 64;
            }
            if (field == "frame" || field == "first" || field == "last") {
                attr["minimum"] = 0;
                attr["maximum"] = 10000000;
            }
            if (field == "fps" && name == "VideoDto") {
                attr["minimum"] = 1;
                attr["maximum"] = 240;
            }
            if (field == "exposure") {
                attr["minimum"] = -16;
                attr["maximum"] = 16;
            }
            if (field == "fov") {
                attr["minimum"] = 1;
                attr["maximum"] = 179;
            }
            if (field == "distance")
                attr["minimum"] = 0.1;
            if (field == "modelId") {
                attr["minimum"] = 1;
                attr["maximum"] = 10000000;
            }
            if (field == "status")
                attr["enum"] = {"queued", "running", "completed", "failed", "cancelled"};
            if (field == "quality")
                attr["enum"] = {"auto", "performance", "balanced", "high"};
            if (field == "renderer")
                attr["enum"] = {"preview", "subayai", "bdpt"};
            if (field == "format") {
                attr["enum"] = {"png", "ppm", "exr"};
                if (name == "FrameDto")
                    attr["enum"].push_back("rgba");
            }
            if (field == "codec")
                attr["enum"] = {"h264", "h265", "av1"};
            if (attr["type"] == "array")
                attr["minItems"] = attr["maxItems"] = field == "rotation" ? 4 : 3;
        }
    }
    return spec;
}
} // namespace
std::string configure(const std::shared_ptr<oatpp::web::server::HttpRouter>& router, const RpcClient& client) {
    auto renderer = std::make_shared<RendererController>(client);
    router->addController(renderer);
    auto schema = openApi(*renderer).dump(2);
    router->addController(std::make_shared<TransportController>(client, schema));
    return schema;
}
} // namespace dayo::gateway
