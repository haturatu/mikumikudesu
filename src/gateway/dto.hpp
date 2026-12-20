#pragma once
#include "oatpp/core/Types.hpp"
#include "oatpp/core/macro/codegen.hpp"

namespace dayo::gateway {
#include OATPP_CODEGEN_BEGIN(DTO)

class PathDto final : public oatpp::DTO {
  public:
    DTO_INIT(PathDto, DTO)
    DTO_FIELD_INFO(path) {
        info->required = true;
    }
    DTO_FIELD(String, path);
};

class SaveDto final : public oatpp::DTO {
  public:
    DTO_INIT(SaveDto, DTO)
    DTO_FIELD_INFO(path) {
        info->required = true;
    }
    DTO_FIELD(String, path);
    DTO_FIELD(Boolean, overwrite) = false;
};

class ModelIdDto final : public oatpp::DTO {
  public:
    DTO_INIT(ModelIdDto, DTO)
    DTO_FIELD_INFO(id) {
        info->required = true;
    }
    DTO_FIELD(UInt32, id);
};

class ModelDto final : public oatpp::DTO {
  public:
    DTO_INIT(ModelDto, DTO)
    DTO_FIELD_INFO(id) {
        info->required = true;
    }
    DTO_FIELD(UInt32, id);
    DTO_FIELD_INFO(name) {
        info->required = true;
    }
    DTO_FIELD(String, name);
    DTO_FIELD_INFO(path) {
        info->required = true;
    }
    DTO_FIELD(String, path);
};

class ModelTargetDto final : public oatpp::DTO {
  public:
    DTO_INIT(ModelTargetDto, DTO)
    DTO_FIELD_INFO(modelId) {
        info->description = "Defaults to the selected model when applicable.";
    }
    DTO_FIELD(UInt32, modelId);
};

class MotionDto final : public oatpp::DTO {
  public:
    DTO_INIT(MotionDto, DTO)
    DTO_FIELD_INFO(path) {
        info->required = true;
    }
    DTO_FIELD(String, path);
    DTO_FIELD_INFO(modelId) {
        info->description = "Defaults to the selected model when applicable.";
    }
    DTO_FIELD(UInt32, modelId);
    DTO_FIELD(Boolean, replace) = false;
};

class EffectDto final : public oatpp::DTO {
  public:
    DTO_INIT(EffectDto, DTO)
    DTO_FIELD_INFO(path) {
        info->required = true;
    }
    DTO_FIELD(String, path);
    DTO_FIELD_INFO(modelId) {
        info->description = "Defaults to the selected model when applicable.";
    }
    DTO_FIELD(UInt32, modelId);
};

class TimelineDto final : public oatpp::DTO {
  public:
    DTO_INIT(TimelineDto, DTO)
    DTO_FIELD_INFO(frame) {
        info->required = true;
        info->description = "Zero-based source frame.";
    }
    DTO_FIELD(Float64, frame);
    DTO_FIELD_INFO(playing) {
        info->required = true;
    }
    DTO_FIELD(Boolean, playing);
    DTO_FIELD_INFO(fps) {
        info->required = true;
        info->description = "Frames per second, 1–240. Defaults to the source rate.";
    }
    DTO_FIELD(Float64, fps);
    DTO_FIELD_INFO(duration) {
        info->required = true;
    }
    DTO_FIELD(Float64, duration);
};

class SeekDto final : public oatpp::DTO {
  public:
    DTO_INIT(SeekDto, DTO)
    DTO_FIELD_INFO(frame) {
        info->required = true;
        info->description = "Zero-based source frame.";
    }
    DTO_FIELD(Float64, frame);
};

class CameraDto final : public oatpp::DTO {
  public:
    DTO_INIT(CameraDto, DTO)
    DTO_FIELD(Vector<Float64>, target);
    DTO_FIELD_INFO(position) {
        info->description = "Camera location in normalized scene coordinates.";
    }
    DTO_FIELD(Vector<Float64>, position);
    DTO_FIELD(Float64, distance);
    DTO_FIELD_INFO(pitch) {
        info->description = "Radians.";
    }
    DTO_FIELD(Float64, pitch);
    DTO_FIELD_INFO(yaw) {
        info->description = "Radians.";
    }
    DTO_FIELD(Float64, yaw);
    DTO_FIELD_INFO(fov) {
        info->description = "Vertical field of view in degrees, 1–179.";
    }
    DTO_FIELD(Float64, fov);
    DTO_FIELD(Boolean, perspective);
};

class CameraStateDto final : public oatpp::DTO {
  public:
    DTO_INIT(CameraStateDto, DTO)
    DTO_FIELD_INFO(target) {
        info->required = true;
    }
    DTO_FIELD(Vector<Float64>, target);
    DTO_FIELD_INFO(distance) {
        info->required = true;
    }
    DTO_FIELD(Float64, distance);
    DTO_FIELD_INFO(pitch) {
        info->required = true;
        info->description = "Radians.";
    }
    DTO_FIELD(Float64, pitch);
    DTO_FIELD_INFO(yaw) {
        info->required = true;
        info->description = "Radians.";
    }
    DTO_FIELD(Float64, yaw);
    DTO_FIELD_INFO(fov) {
        info->required = true;
        info->description = "Vertical field of view in degrees, 1–179.";
    }
    DTO_FIELD(Float64, fov);
    DTO_FIELD_INFO(perspective) {
        info->required = true;
    }
    DTO_FIELD(Boolean, perspective);
};

class LightDto final : public oatpp::DTO {
  public:
    DTO_INIT(LightDto, DTO)
    DTO_FIELD(Vector<Float64>, direction);
    DTO_FIELD(Vector<Float64>, color);
    DTO_FIELD_INFO(frame) {
        info->description = "Zero-based source frame.";
    }
    DTO_FIELD(UInt32, frame);
};

class BoneDto final : public oatpp::DTO {
  public:
    DTO_INIT(BoneDto, DTO)
    DTO_FIELD_INFO(modelId) {
        info->description = "Defaults to the selected model when applicable.";
    }
    DTO_FIELD(UInt32, modelId);
    DTO_FIELD_INFO(name) {
        info->required = true;
    }
    DTO_FIELD(String, name);
    DTO_FIELD_INFO(translation) {
        info->required = true;
    }
    DTO_FIELD(Vector<Float64>, translation);
    DTO_FIELD_INFO(rotation) {
        info->required = true;
        info->description = "Quaternion in xyzw order.";
    }
    DTO_FIELD(Vector<Float64>, rotation);
    DTO_FIELD_INFO(frame) {
        info->description = "Zero-based source frame.";
    }
    DTO_FIELD(UInt32, frame);
    DTO_FIELD(Boolean, physics) = true;
};

class MorphDto final : public oatpp::DTO {
  public:
    DTO_INIT(MorphDto, DTO)
    DTO_FIELD_INFO(modelId) {
        info->description = "Defaults to the selected model when applicable.";
    }
    DTO_FIELD(UInt32, modelId);
    DTO_FIELD_INFO(name) {
        info->required = true;
    }
    DTO_FIELD(String, name);
    DTO_FIELD_INFO(weight) {
        info->required = true;
    }
    DTO_FIELD(Float64, weight);
    DTO_FIELD_INFO(frame) {
        info->description = "Zero-based source frame.";
    }
    DTO_FIELD(UInt32, frame);
};

class RendererDto final : public oatpp::DTO {
  public:
    DTO_INIT(RendererDto, DTO)
    DTO_FIELD_INFO(name) {
        info->required = true;
    }
    DTO_FIELD(String, name);
    DTO_FIELD_INFO(available) {
        info->required = true;
    }
    DTO_FIELD(Boolean, available);
    DTO_FIELD_INFO(missing) {
        info->required = true;
    }
    DTO_FIELD(String, missing);
};

class RendererSelectDto final : public oatpp::DTO {
  public:
    DTO_INIT(RendererSelectDto, DTO)
    DTO_FIELD_INFO(renderer) {
        info->required = true;
    }
    DTO_FIELD(String, renderer);
    DTO_FIELD(Boolean, allowFallback) = false;
};

class ConfigureDto final : public oatpp::DTO {
  public:
    DTO_INIT(ConfigureDto, DTO)
    DTO_FIELD(String, quality);
    DTO_FIELD(Float64, exposure);
    DTO_FIELD_INFO(samples) {
        info->description = "1–64. Defaults to the renderer setting.";
    }
    DTO_FIELD(UInt32, samples);
};

class SettingsDto final : public oatpp::DTO {
  public:
    DTO_INIT(SettingsDto, DTO)
    DTO_FIELD_INFO(samples) {
        info->required = true;
        info->description = "1–64. Defaults to the renderer setting.";
    }
    DTO_FIELD(UInt32, samples);
    DTO_FIELD_INFO(exposure) {
        info->required = true;
    }
    DTO_FIELD(Float64, exposure);
};

class CapabilitiesDto final : public oatpp::DTO {
  public:
    DTO_INIT(CapabilitiesDto, DTO)
    DTO_FIELD_INFO(active) {
        info->required = true;
    }
    DTO_FIELD(String, active);
    DTO_FIELD_INFO(requested) {
        info->required = true;
    }
    DTO_FIELD(String, requested);
    DTO_FIELD_INFO(busy) {
        info->required = true;
    }
    DTO_FIELD(Boolean, busy);
    DTO_FIELD_INFO(headless) {
        info->required = true;
    }
    DTO_FIELD(Boolean, headless);
    DTO_FIELD_INFO(gpu) {
        info->required = true;
    }
    DTO_FIELD(String, gpu);
    DTO_FIELD_INFO(driver) {
        info->required = true;
    }
    DTO_FIELD(String, driver);
    DTO_FIELD(UInt32, vendor_id);
    DTO_FIELD(String, vulkan_api);
    DTO_FIELD(Boolean, preview);
    DTO_FIELD(Boolean, subayai);
    DTO_FIELD(Boolean, bdpt);
    DTO_FIELD(Boolean, subayai_hardware);
    DTO_FIELD(Boolean, bdpt_hardware);
    DTO_FIELD(Boolean, timeline_semaphore);
    DTO_FIELD(Boolean, buffer_device_address);
    DTO_FIELD(Boolean, descriptor_indexing);
    DTO_FIELD(Boolean, acceleration_structure);
    DTO_FIELD(Boolean, ray_tracing_pipeline);
    DTO_FIELD(Boolean, ray_query);
    DTO_FIELD(UInt32, max_uniform_buffer_range);
    DTO_FIELD(Boolean, fragment_shader_barycentric);
};

class FrameDto final : public oatpp::DTO {
  public:
    DTO_INIT(FrameDto, DTO)
    DTO_FIELD_INFO(output) {
        info->required = true;
        info->description = "Renderer-local file or sequence directory.";
    }
    DTO_FIELD(String, output);
    DTO_FIELD_INFO(width) {
        info->description = "Pixels, 1–8192. The complete image may contain at most 33,554,432 pixels.";
    }
    DTO_FIELD(UInt32, width) = 1920;
    DTO_FIELD_INFO(height) {
        info->description = "Pixels, 1–8192.";
    }
    DTO_FIELD(UInt32, height) = 1080;
    DTO_FIELD_INFO(samples) {
        info->description = "1–64. Defaults to the renderer setting.";
    }
    DTO_FIELD(UInt32, samples);
    DTO_FIELD_INFO(preroll) {
        info->description = "Simulate physics from frame zero.";
    }
    DTO_FIELD(Boolean, preroll) = true;
    DTO_FIELD(Boolean, overwrite) = false;
    DTO_FIELD(Boolean, allowFallback) = false;
    DTO_FIELD_INFO(frame) {
        info->description = "Zero-based source frame.";
    }
    DTO_FIELD(UInt32, frame);
    DTO_FIELD(String, format) = "png";
};

class SequenceDto final : public oatpp::DTO {
  public:
    DTO_INIT(SequenceDto, DTO)
    DTO_FIELD_INFO(output) {
        info->required = true;
        info->description = "Renderer-local file or sequence directory.";
    }
    DTO_FIELD(String, output);
    DTO_FIELD_INFO(width) {
        info->description = "Pixels, 1–8192. The complete image may contain at most 33,554,432 pixels.";
    }
    DTO_FIELD(UInt32, width) = 1920;
    DTO_FIELD_INFO(height) {
        info->description = "Pixels, 1–8192.";
    }
    DTO_FIELD(UInt32, height) = 1080;
    DTO_FIELD_INFO(samples) {
        info->description = "1–64. Defaults to the renderer setting.";
    }
    DTO_FIELD(UInt32, samples);
    DTO_FIELD_INFO(preroll) {
        info->description = "Simulate physics from frame zero.";
    }
    DTO_FIELD(Boolean, preroll) = true;
    DTO_FIELD(Boolean, overwrite) = false;
    DTO_FIELD(Boolean, allowFallback) = false;
    DTO_FIELD_INFO(first) {
        info->required = true;
        info->description = "First source frame, inclusive.";
    }
    DTO_FIELD(UInt32, first);
    DTO_FIELD_INFO(last) {
        info->required = true;
        info->description = "Last source frame, inclusive. Must be at least first.";
    }
    DTO_FIELD(UInt32, last);
    DTO_FIELD(String, format) = "png";
};

class VideoDto final : public oatpp::DTO {
  public:
    DTO_INIT(VideoDto, DTO)
    DTO_FIELD_INFO(output) {
        info->required = true;
        info->description = "Renderer-local file or sequence directory.";
    }
    DTO_FIELD(String, output);
    DTO_FIELD_INFO(width) {
        info->description = "Pixels, 1–8192. The complete image may contain at most 33,554,432 pixels.";
    }
    DTO_FIELD(UInt32, width) = 1920;
    DTO_FIELD_INFO(height) {
        info->description = "Pixels, 1–8192.";
    }
    DTO_FIELD(UInt32, height) = 1080;
    DTO_FIELD_INFO(samples) {
        info->description = "1–64. Defaults to the renderer setting.";
    }
    DTO_FIELD(UInt32, samples);
    DTO_FIELD_INFO(preroll) {
        info->description = "Simulate physics from frame zero.";
    }
    DTO_FIELD(Boolean, preroll) = true;
    DTO_FIELD(Boolean, overwrite) = false;
    DTO_FIELD(Boolean, allowFallback) = false;
    DTO_FIELD_INFO(first) {
        info->required = true;
        info->description = "First source frame, inclusive.";
    }
    DTO_FIELD(UInt32, first);
    DTO_FIELD_INFO(last) {
        info->required = true;
        info->description = "Last source frame, inclusive. Must be at least first.";
    }
    DTO_FIELD(UInt32, last);
    DTO_FIELD_INFO(fps) {
        info->description = "Frames per second, 1–240. Defaults to the source rate.";
    }
    DTO_FIELD(Float64, fps);
    DTO_FIELD(String, codec) = "h264";
};

class JobIdDto final : public oatpp::DTO {
  public:
    DTO_INIT(JobIdDto, DTO)
    DTO_FIELD_INFO(jobId) {
        info->required = true;
    }
    DTO_FIELD(String, jobId);
};

class JobDto final : public oatpp::DTO {
  public:
    DTO_INIT(JobDto, DTO)
    DTO_FIELD_INFO(jobId) {
        info->required = true;
    }
    DTO_FIELD(String, jobId);
    DTO_FIELD_INFO(status) {
        info->required = true;
    }
    DTO_FIELD(String, status);
    DTO_FIELD_INFO(completed) {
        info->required = true;
    }
    DTO_FIELD(UInt32, completed);
    DTO_FIELD_INFO(total) {
        info->required = true;
    }
    DTO_FIELD(UInt32, total);
    DTO_FIELD_INFO(output) {
        info->required = true;
        info->description = "Renderer-local file or sequence directory.";
    }
    DTO_FIELD(String, output);
    DTO_FIELD_INFO(renderer) {
        info->required = true;
    }
    DTO_FIELD(String, renderer);
    DTO_FIELD(String, error);
};

class ErrorDto final : public oatpp::DTO {
  public:
    DTO_INIT(ErrorDto, DTO)
    DTO_FIELD_INFO(code) {
        info->required = true;
    }
    DTO_FIELD(Int32, code);
    DTO_FIELD_INFO(error) {
        info->required = true;
    }
    DTO_FIELD(String, error);
};

#include OATPP_CODEGEN_END(DTO)
} // namespace dayo::gateway
