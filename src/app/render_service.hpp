#pragma once
#include "core/video_export.hpp"
#include "graphics/device.hpp"

#include <deque>
#include <nlohmann/json.hpp>

namespace dayo::app {
class Application;

// All calls, including advance(), belong to the thread owning Application's device.
class RenderService {
  public:
    explicit RenderService(Application& app) : app_(&app) {}
    nlohmann::json call(std::string_view method, const nlohmann::json& params);
    void advance();
    bool busy() const noexcept {
        return job_ != nullptr;
    }
    bool stopping() const noexcept {
        return stopping_;
    }

  private:
    struct Job {
        std::filesystem::path output;
        std::string method, format;
        std::uint32_t width{}, height{}, first{}, last{}, samples{}, sample{};
        std::uint64_t nextPhysicsFrame{}, completed{}, total{};
        double fps{}, sourceFps{};
        float restoreFrame{};
        bool restorePlayback{}, overwrite{}, preroll{};
        std::vector<std::uint32_t> sum;
        std::unique_ptr<core::VideoExporter> video;
        graphics::RendererKind renderer{};
    };
    nlohmann::json start(std::string_view method, const nlohmann::json& params);
    void finish(std::string_view status, std::string_view message = {});
    void renderSample();
    Application* app_;
    bool stopping_{};
    std::uint32_t samples_{1};
    std::uint64_t nextId_{};
    std::deque<nlohmann::json> history_;
    std::unique_ptr<Job> job_;
};
} // namespace dayo::app
