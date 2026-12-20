#include "app/render_service.hpp"
#include "app/application.hpp"
#include "app/output_sampling.hpp"
#include "app/rpc_server.hpp"
#include "core/asset.hpp"
#include "core/motion.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <numbers>

namespace dayo::app {
namespace {
using Json = nlohmann::json;
using Kind = graphics::RendererKind;

std::uint32_t integer(const Json& value, std::uint32_t minimum = 0, std::uint32_t maximum = 10000000) {
    if (!value.is_number_integer() || value.get<double>() < minimum || value.get<double>() > maximum)
        throw std::invalid_argument("Integer outside supported range");
    return value.get<std::uint32_t>();
}
float number(const Json& value, float minimum = -1e6F, float maximum = 1e6F) {
    if (!value.is_number() || value < minimum || value > maximum)
        throw std::invalid_argument("Number outside supported range");
    return value.get<float>();
}
template <std::size_t N> std::array<float, N> vectorParam(const Json& value) {
    if (!value.is_array() || value.size() != N)
        throw std::invalid_argument("Invalid vector length");
    std::array<float, N> result{};
    for (std::size_t i = 0; i < N; ++i)
        result[i] = number(value[i]);
    return result;
}
std::filesystem::path pathParam(const Json& p, const char* field = "path") {
    const auto value = p.at(field).get<std::string>();
    if (value.empty() || value.find('\0') != std::string::npos)
        throw std::invalid_argument("Invalid path");
    return std::filesystem::absolute(value);
}
void checkDestination(const std::filesystem::path& path, bool overwrite) {
    if (std::filesystem::exists(path) && (!overwrite || !std::filesystem::is_regular_file(path)))
        throw std::runtime_error("Output exists: " + path.string());
}
constexpr std::array renderers{Kind::preview, Kind::subayai, Kind::bdpt};
std::string_view nameOf(Kind kind) {
    if (kind == Kind::subayai)
        return "subayai";
    if (kind == Kind::bdpt)
        return "bdpt";
    return "preview";
}
} // namespace

Json RenderService::call(std::string_view method, const Json& p) {
    auto& a = *app_;
    auto& scene = a.scene_;
    auto& device = *a.device_;
    if (stopping_)
        throw std::runtime_error("Renderer is shutting down");
    if (method == "job.status" || method == "job.cancel") {
        const auto id = p.at("jobId").get<std::string>();
        for (auto& entry : history_) {
            if (entry.at("jobId") != id)
                continue;
            if (method == "job.cancel" && job_ && &entry == &history_.back())
                finish("cancelled");
            return entry;
        }
        throw std::invalid_argument("Unknown job");
    }
    if (method == "renderer.capabilities") {
        auto info = Json::parse(device.capabilities().json());
        info["headless"] = a.options_.headless;
        info["active"] = nameOf(device.activeRenderer());
        info["requested"] = nameOf(a.requestedRenderer_);
        info["busy"] = busy();
        return info;
    }
    if (method == "renderer.list") {
        auto list = Json::array();
        for (const auto kind : renderers)
            list.push_back({{"name", nameOf(kind)},
                            {"available", device.capabilities().supports(kind)},
                            {"missing", device.capabilities().missingFeatures(kind)}});
        return list;
    }
    if (method == "model.list") {
        auto list = Json::array();
        for (const auto& model : scene.models())
            list.push_back({{"id", model.id}, {"name", model.displayName}, {"path", model.sourcePath.string()}});
        return list;
    }
    if (method == "timeline.get")
        return {{"frame", a.animationFrame_},
                {"playing", a.playing_},
                {"fps", scene.timeline().fps},
                {"duration", scene.timeline().duration}};
    if (method == "camera.get") {
        const auto camera = a.makeSceneCameraState();
        return {{"target", camera.position},
                {"distance", camera.distance},
                {"pitch", camera.rotation[0]},
                {"yaw", camera.rotation[1]},
                {"fov", camera.verticalFovRadians * 180.0F / std::numbers::pi_v<float>},
                {"perspective", camera.perspective}};
    }
    if (busy() || a.videoExportUiActive_
#if DAYO_HAS_IMGUI
        || a.imageSequenceExportRunning_
#endif
    )
        throw std::runtime_error("Renderer is busy");
    if (method == "server.shutdown") {
        stopping_ = true;
        return true;
    }
    if (method == "render.frame" || method == "render.sequence" || method == "render.video")
        return start(method, p);
    if (method == "renderer.select") {
        const auto name = p.at("renderer").get<std::string>();
        const auto found = std::ranges::find(renderers, name, nameOf);
        if (found == renderers.end())
            throw std::invalid_argument("Unknown renderer");
        const bool fallback = p.value("allowFallback", false);
        const auto previous = a.requestedRenderer_;
        a.requestRenderer(*found);
        if (device.activeRenderer() != *found && !fallback) {
            auto reason = device.capabilities().missingFeatures(*found);
            a.requestRenderer(previous);
            throw std::runtime_error("Renderer unavailable: " + reason);
        }
        return call("renderer.capabilities", Json::object());
    }
    if (method == "renderer.configure") {
        auto settings = device.previewRenderSettings();
        if (p.contains("exposure"))
            settings.exposure = number(p.at("exposure"), -16, 16);
        if (p.contains("quality")) {
            const auto quality = p.at("quality").get<std::string>();
            using Preset = graphics::PreviewQualityPreset;
            if (quality == "auto")
                settings.preset = Preset::automatic;
            else if (quality == "performance")
                settings.preset = Preset::performance;
            else if (quality == "balanced")
                settings.preset = Preset::balanced;
            else if (quality == "high")
                settings.preset = Preset::high;
            else
                throw std::invalid_argument("Invalid quality");
        }
        if (p.contains("samples"))
            samples_ = integer(p.at("samples"), 1, 64);
        device.setPreviewRenderSettings(settings);
        device.invalidatePreviewHistory();
        return {{"samples", samples_}, {"exposure", settings.exposure}};
    }
    if (method == "scene.clear") {
        a.resetProjectRuntimeState();
        a.playing_ = false;
        return true;
    }
    if (method == "scene.save" || method == "scene.load") {
        const auto path = pathParam(p);
        if (core::classifyAsset(path) != core::AssetKind::project)
            throw std::invalid_argument("Expected .dayo");
        if (method == "scene.save") {
            checkDestination(path, p.value("overwrite", false));
            core::saveProject(path, a.currentProject());
        } else {
            a.handleAsset(path, true);
            a.playing_ = false;
            a.audioPlayer_.stop();
        }
        return {{"path", path.string()}};
    }
    if (method == "model.load") {
        const auto path = pathParam(p);
        if (core::classifyAsset(path) != core::AssetKind::pmx)
            throw std::invalid_argument("Expected a model");
        a.importManagedAsset(path, ui::AssetType::model);
        return {{"id", scene.selectedModelId()}};
    }
    if (method == "timeline.play" || method == "timeline.pause" || method == "timeline.seek") {
        if (method == "timeline.seek")
            a.seekTimeline(number(p.at("frame"), 0, 1e7F));
        else {
            a.playing_ = method == "timeline.play";
            a.syncMediaAtCurrentFrame();
        }
        return call("timeline.get", Json::object());
    }
    if (method == "camera.set") {
        auto camera = a.makeSceneCameraState();
        if (p.contains("target"))
            camera.position = vectorParam<3>(p.at("target"));
        if (p.contains("yaw"))
            camera.rotation[1] = number(p.at("yaw"));
        if (p.contains("pitch"))
            camera.rotation[0] = number(p.at("pitch"));
        if (p.contains("distance"))
            camera.distance = number(p.at("distance"), 0.1F);
        if (p.contains("position")) {
            auto delta = vectorParam<3>(p.at("position"));
            for (std::size_t i = 0; i < 3; ++i)
                delta[i] -= camera.position[i];
            camera.distance = std::hypot(delta[0], delta[1], delta[2]);
            if (camera.distance < 0.1F)
                throw std::invalid_argument("Camera too close to target");
            camera.rotation[1] = std::asin(delta[0] / camera.distance);
            camera.rotation[0] = std::atan2(-delta[1], -delta[2]);
        }
        if (p.contains("fov"))
            camera.verticalFovRadians = number(p.at("fov"), 1, 179) * std::numbers::pi_v<float> / 180;
        a.cameraPerspective_ = p.value("perspective", camera.perspective);
        a.cameraTarget_ = camera.position;
        a.cameraDistance_ = camera.distance;
        a.cameraFovRadians_ = camera.verticalFovRadians;
        a.cameraPitch_ = camera.rotation[0];
        a.cameraYaw_ = camera.rotation[1];
        a.manualCamera_ = true;
        device.invalidatePreviewHistory();
        a.refreshPreviewScene();
        return call("camera.get", Json::object());
    }
    const auto id = p.contains("modelId") ? integer(p.at("modelId"), 1) : scene.selectedModelId();
    auto* model = scene.model(id);
    if (method == "model.remove") {
        if (!model)
            throw std::invalid_argument("Unknown model");
        a.removeAsset({ui::AssetType::model, id});
        return true;
    }
    if (method == "motion.load" || method == "effect.load") {
        const auto path = pathParam(p);
        if (p.contains("modelId") && !model)
            throw std::invalid_argument("Unknown model");
        const auto kind = core::classifyAsset(path);
        if (method == "effect.load" ? kind != core::AssetKind::effect
                                    : kind != core::AssetKind::vmd && kind != core::AssetKind::vmdayo)
            throw std::invalid_argument("Unexpected asset type");
        if (method == "effect.load")
            a.importManagedAsset(path, ui::AssetType::effect, p.contains("modelId") ? id : 0);
        else {
            a.importManagedAsset(path, model ? ui::AssetType::motion : ui::AssetType::globalMotion, id,
                                 p.value("replace", false));
            a.manualCamera_ = false;
            a.seekTimeline(0);
        }
        return true;
    }
    if (method == "light.set" || method == "bone.setTransform" || method == "morph.setWeight") {
        const bool global = method == "light.set";
        if (!global && (!model || !model->model))
            throw std::invalid_argument("Unknown model");
        const auto frame = p.contains("frame") ? integer(p.at("frame")) : static_cast<std::uint32_t>(a.animationFrame_);
        const auto* motion = scene.motion(id, global);
        auto before = motion ? *motion : core::VmdMotion{};
        auto doc = core::toMotionDocument(before);
        if (global) {
            auto light = before.lights.empty() ? core::VmdLightKey{frame, {0.6F, 0.6F, 0.6F}, {-0.5F, -1, 0.5F}}
                                               : core::evaluateLight(before, static_cast<float>(frame));
            light.frame = frame;
            if (p.contains("direction"))
                light.position = vectorParam<3>(p.at("direction"));
            if (p.contains("color"))
                light.color = vectorParam<3>(p.at("color"));
            std::erase_if(doc.lights, [frame](const auto& k) { return k.frame == frame; });
            doc.lights.push_back(light);
        } else {
            const auto name = p.at("name").get<std::string>();
            const auto matches = [&](const auto& key) { return key.frame == frame && key.name == name; };
            if (method == "bone.setTransform") {
                if (!std::ranges::any_of(model->model->bones, [&](const auto& b) { return b.name == name; }))
                    throw std::invalid_argument("Unknown bone");
                auto rotation = vectorParam<4>(p.at("rotation"));
                float norm = 0;
                for (float v : rotation)
                    norm += v * v;
                if (norm < 1e-10F)
                    throw std::invalid_argument("Zero quaternion");
                for (auto& v : rotation)
                    v /= std::sqrt(norm);
                std::erase_if(doc.bones, matches);
                doc.bones.push_back(
                    {name, frame, vectorParam<3>(p.at("translation")), rotation, {}, p.value("physics", true)});
            } else {
                if (!std::ranges::any_of(model->model->morphs, [&](const auto& m) { return m.name == name; }))
                    throw std::invalid_argument("Unknown morph");
                std::erase_if(doc.morphs, matches);
                doc.morphs.push_back({name, frame, number(p.at("weight"))});
            }
        }
        core::MotionEditor::normalize(doc);
        auto after = core::toVmdMotion(std::move(doc), before.modelName);
        a.history_.execute(scene, std::make_unique<core::EditMotionCommand>(global ? 0 : id, global, std::move(before),
                                                                            std::move(after), std::string(method)));
        a.seekTimeline(a.animationFrame_);
        return true;
    }
    throw MethodNotFound("Unknown renderer method");
}

Json RenderService::start(std::string_view method, const Json& p) {
    auto task = std::make_unique<Job>();
    auto& j = *task;
    j.method = method;
    j.output = pathParam(p, "output");
    j.overwrite = p.value("overwrite", false);
    j.width = integer(p.value("width", Json(1920)), 1, 8192);
    j.height = integer(p.value("height", Json(1080)), 1, 8192);
    if (j.width * j.height > 33554432U)
        throw std::invalid_argument("Output exceeds 32 megapixels");
    j.samples = integer(p.value("samples", Json(samples_)), 1, 64);
    j.preroll = p.value("preroll", true);
    j.renderer = app_->device_->activeRenderer();
    if (j.renderer != app_->requestedRenderer_ && !p.value("allowFallback", false))
        throw std::runtime_error("Requested renderer is not active");
    j.restorePlayback = app_->playing_;
    j.restoreFrame = app_->animationFrame_;
    j.sourceFps = app_->scene_.timeline().fps;
    if (!std::isfinite(j.sourceFps) || j.sourceFps <= 0)
        j.sourceFps = 30;
    if (method == "render.frame") {
        j.first = integer(p.value("frame", Json(static_cast<std::uint32_t>(j.restoreFrame))));
        j.last = j.first;
    } else {
        j.first = integer(p.at("first"));
        j.last = integer(p.at("last"), j.first);
    }
    j.fps = method == "render.video" ? number(p.value("fps", Json(j.sourceFps)), 1, 240) : j.sourceFps;
    j.total = videoOutputFrameCount(j.first, j.last, j.sourceFps, j.fps);
    if (method != "render.sequence")
        checkDestination(j.output, j.overwrite);
    if (method == "render.video") {
        if (j.output.extension() != ".mp4")
            throw std::invalid_argument("Expected .mp4 output");
        core::VideoExportRequest request;
        request.destination = j.output;
        request.width = j.width;
        request.height = j.height;
        request.fps = j.fps;
        request.includeAudio = false;
        request.overwrite = j.overwrite;
        const auto codec = p.value("codec", "h264");
        if (codec == "h265")
            request.codec = core::VideoCodec::h265;
        else if (codec == "av1")
            request.codec = core::VideoCodec::av1;
        else if (codec != "h264")
            throw std::invalid_argument("Unsupported codec");
        j.video = std::make_unique<core::VideoExporter>(request);
    } else {
        j.format = p.value("format", "png");
        if (j.format != "png" && j.format != "ppm" && j.format != "exr" &&
            !(j.format == "rgba" && method == "render.frame"))
            throw std::invalid_argument("Invalid image format");
        if (method == "render.frame" && j.output.extension() != "." + j.format)
            throw std::invalid_argument("Output extension must match format");
    }
    history_.push_back({{"jobId", std::to_string(++nextId_)},
                        {"status", "queued"},
                        {"completed", 0},
                        {"total", j.total},
                        {"renderer", nameOf(j.renderer)},
                        {"output", j.output.string()}});
    if (history_.size() > 128)
        history_.pop_front();
    job_ = std::move(task);
    app_->playing_ = false;
    app_->audioPlayer_.stop();
    app_->nativeOnStartPending_ = true;
    app_->device_->invalidatePreviewHistory();
    return history_.back();
}

void RenderService::finish(std::string_view status, std::string_view message) {
    auto task = std::move(job_);
    auto& result = history_.back();
    result["status"] = status;
    if (!message.empty())
        result["error"] = message;
    app_->device_->setPreviewJitter(0, 0);
    app_->device_->setPreviewStillQuality(false);
    app_->playing_ = task->restorePlayback;
    app_->seekTimeline(task->restoreFrame);
}

void RenderService::advance() {
    if (!job_)
        return;
    try {
        history_.back()["status"] = "running";
        renderSample();
    } catch (const std::exception& e) {
        if (job_)
            finish("failed", e.what());
        else
            throw;
    }
}

void RenderService::renderSample() {
    auto& j = *job_;
    auto& device = *app_->device_;
    const auto frame = videoSourceFrame(j.completed, j.first, j.last, j.sourceFps, j.fps);
    if (j.sample == 0) {
        if (j.preroll) {
            if (!app_->advanceDeterministicFrameEvaluation(frame, j.nextPhysicsFrame))
                return;
        } else {
            app_->evaluateExportFrame(frame, j.completed == 0 ? 0.0F : static_cast<float>(1.0 / j.fps),
                                      j.completed == 0);
        }
    }
    if (j.renderer == Kind::preview) {
        device.setPreviewStillQuality(true);
        if (j.samples > 1)
            device.setPreviewJitter(halton(j.sample + 1, 2) - 0.5F, halton(j.sample + 1, 3) - 0.5F);
    }
    auto image = device.renderToImage({j.width, j.height});
    if (device.activeRenderer() != j.renderer)
        throw std::runtime_error("Renderer changed during output");
    if (j.samples > 1) {
        if (j.sample == 0)
            j.sum.assign(image.pixels.size(), 0);
        for (std::size_t i = 0; i < image.pixels.size(); ++i)
            j.sum[i] += image.pixels[i];
        if (++j.sample < j.samples)
            return;
        for (std::size_t i = 0; i < image.pixels.size(); ++i)
            image.pixels[i] = static_cast<std::uint8_t>((j.sum[i] + j.samples / 2) / j.samples);
        j.sample = 0;
    }
    if (j.video) {
        j.video->writeVideoFrame(image);
    } else {
        core::OutputSettings settings;
        settings.directory = j.output;
        if (j.format == "png")
            settings.format = core::OutputFormat::png;
        if (j.format == "exr")
            settings.format = core::OutputFormat::exr;
        const auto path = j.method == "render.sequence"
                              ? core::outputPath(settings, j.first + static_cast<std::uint32_t>(j.completed))
                              : j.output;
        checkDestination(path, j.overwrite);
        if (j.format == "rgba") {
            std::ofstream out(path, std::ios::binary);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out.write(reinterpret_cast<const char*>(image.pixels.data()),
                      static_cast<std::streamsize>(image.pixels.size()));
            out.close();
        } else {
            core::writeFrame(path, image, settings.format);
        }
    }
    history_.back()["completed"] = ++j.completed;
    if (j.completed == j.total) {
        if (j.video)
            static_cast<void>(j.video->finish());
        finish("completed");
    }
}
} // namespace dayo::app
