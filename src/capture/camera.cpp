/**
 * @file camera.cpp
 * @brief Implementation of the GStreamer camera capture wrapper.
 */

#include "capture/camera.h"

#include "common/time.h"

#include <gst/app/gstappsink.h>
#include <gst/gst.h>
#include <gst/video/video.h>

#include <cmath>
#include <cstring>
#include <sstream>

namespace bhoaneyes::capture {
namespace {

std::string Quote(const std::string &value) {
  std::string out = "\"";
  for (char c : value) {
    if (c == '"' || c == '\\')
      out.push_back('\\');
    out.push_back(c);
  }
  out.push_back('"');
  return out;
}

std::string BuildPipeline(const CameraConfig &config) {
  if (!config.pipeline_override.empty())
    return config.pipeline_override;

  std::ostringstream pipeline;
  pipeline << "v4l2src device=" << Quote(config.device) << " ! ";

  if (!config.source_caps.empty()) {
    pipeline << config.source_caps << " ! ";
  } else if (config.decode_jpeg) {
    pipeline << "image/jpeg,width=" << config.width
             << ",height=" << config.height << ",framerate=" << config.fps
             << "/1 ! ";
  } else {
    pipeline << "video/x-raw,width=" << config.width
             << ",height=" << config.height << ",framerate=" << config.fps
             << "/1 ! ";
  }

  if (config.decode_jpeg)
    pipeline << "jpegdec ! ";
  pipeline << "videoconvert ! videoscale ! "
           << "video/x-raw,format=RGB,width=" << config.width
           << ",height=" << config.height << ",framerate=" << config.fps
           << "/1 "
           << "! queue leaky=downstream max-size-buffers=1 "
              "max-size-bytes=0 max-size-time=0 "
           << "! appsink name=outsink max-buffers=1 drop=true sync=false";
  return pipeline.str();
}

std::string TakeBusError(GstBus *bus) {
  if (bus == nullptr)
    return {};
  GstMessage *message = gst_bus_timed_pop_filtered(
      bus, 0, static_cast<GstMessageType>(GST_MESSAGE_ERROR));
  if (message == nullptr)
    return {};

  GError *gerror = nullptr;
  gchar *debug = nullptr;
  gst_message_parse_error(message, &gerror, &debug);
  std::string text;
  if (gerror != nullptr)
    text = gerror->message;
  if (gerror != nullptr)
    g_error_free(gerror);
  if (debug != nullptr)
    g_free(debug);
  gst_message_unref(message);
  return text;
}

} // namespace

struct Camera::Impl {
  CameraConfig config;
  GstElement *pipeline = nullptr;
  GstAppSink *sink = nullptr;
  GstBus *bus = nullptr;

  bool running = false;
  bool eos = false;
  bool fatal = false;
  int64_t base_epoch_ns = 0;
  double fps = 30.0;
  uint64_t fallback_seq = 0;
  int64_t last_seq = -1;
};

Camera::Camera() : impl_(std::make_unique<Impl>()) {
  gst_init(nullptr, nullptr);
}

Camera::~Camera() { Stop(); }

bool Camera::Start(const CameraConfig &config, std::string *error) {
  Stop();

  if (config.width <= 0 || config.height <= 0 || config.fps <= 0) {
    if (error)
      *error = "camera width, height and fps must be positive";
    return false;
  }

  const std::string description = BuildPipeline(config);
  GError *gerror = nullptr;
  GstElement *pipeline = gst_parse_launch(description.c_str(), &gerror);
  if (pipeline == nullptr) {
    if (error) {
      *error = "cannot build camera pipeline";
      if (gerror != nullptr)
        *error += std::string(": ") + gerror->message;
    }
    if (gerror != nullptr)
      g_error_free(gerror);
    return false;
  }
  if (gerror != nullptr) {
    if (error)
      *error = std::string("camera pipeline: ") + gerror->message;
    g_error_free(gerror);
    gst_object_unref(pipeline);
    return false;
  }

  GstElement *sink_element = gst_bin_get_by_name(GST_BIN(pipeline), "outsink");
  if (sink_element == nullptr || !GST_IS_APP_SINK(sink_element)) {
    if (error)
      *error = "camera pipeline has no appsink named outsink";
    if (sink_element != nullptr)
      gst_object_unref(sink_element);
    gst_object_unref(pipeline);
    return false;
  }
  GstAppSink *sink = GST_APP_SINK(sink_element);
  gst_app_sink_set_emit_signals(sink, FALSE);
  gst_app_sink_set_drop(sink, TRUE);
  gst_app_sink_set_max_buffers(sink, 1);

  GstBus *bus = gst_element_get_bus(pipeline);
  if (gst_element_set_state(pipeline, GST_STATE_PLAYING) ==
      GST_STATE_CHANGE_FAILURE) {
    const std::string detail = TakeBusError(bus);
    if (error) {
      *error = "camera failed to enter PLAYING state";
      if (!detail.empty())
        *error += ": " + detail;
    }
    gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_object_unref(sink_element);
    if (bus != nullptr)
      gst_object_unref(bus);
    gst_object_unref(pipeline);
    return false;
  }

  impl_->config = config;
  impl_->pipeline = pipeline;
  impl_->sink = sink;
  impl_->bus = bus;
  impl_->running = true;
  impl_->eos = false;
  impl_->fatal = false;
  impl_->base_epoch_ns = common::NowNs();
  impl_->fps = static_cast<double>(config.fps);
  impl_->fallback_seq = 0;
  impl_->last_seq = -1;
  return true;
}

PullResult Camera::Pull(Frame *frame, int timeout_ms, std::string *error) {
  if (frame == nullptr)
    return PullResult::kError;
  frame->rgb.clear();
  if (!impl_->running || impl_->sink == nullptr) {
    if (error)
      *error = "camera is not running";
    return PullResult::kError;
  }
  if (impl_->eos)
    return PullResult::kEndOfStream;
  if (impl_->fatal) {
    if (error)
      *error = "camera pipeline failed earlier";
    return PullResult::kError;
  }

  const GstClockTime timeout =
      timeout_ms < 0 ? GST_CLOCK_TIME_NONE
                     : static_cast<GstClockTime>(timeout_ms) * GST_MSECOND;
  GstSample *sample = gst_app_sink_try_pull_sample(impl_->sink, timeout);
  if (sample == nullptr) {
    GstMessage *message = nullptr;
    if (impl_->bus != nullptr) {
      message = gst_bus_timed_pop_filtered(
          impl_->bus, 0,
          static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
    }
    if (message != nullptr && GST_MESSAGE_TYPE(message) == GST_MESSAGE_ERROR) {
      GError *gerror = nullptr;
      gchar *debug = nullptr;
      gst_message_parse_error(message, &gerror, &debug);
      if (error) {
        *error = "camera pipeline error";
        if (gerror != nullptr)
          *error += std::string(": ") + gerror->message;
      }
      if (gerror != nullptr)
        g_error_free(gerror);
      if (debug != nullptr)
        g_free(debug);
      gst_message_unref(message);
      impl_->fatal = true;
      return PullResult::kError;
    }
    if (message != nullptr) {
      gst_message_unref(message);
      impl_->eos = true;
      return PullResult::kEndOfStream;
    }
    if (gst_app_sink_is_eos(impl_->sink)) {
      impl_->eos = true;
      return PullResult::kEndOfStream;
    }
    return PullResult::kTimeout;
  }

  GstCaps *caps = gst_sample_get_caps(sample);
  GstBuffer *buffer = gst_sample_get_buffer(sample);
  GstVideoInfo info;
  if (caps == nullptr || buffer == nullptr ||
      !gst_video_info_from_caps(&info, caps) ||
      GST_VIDEO_INFO_FORMAT(&info) != GST_VIDEO_FORMAT_RGB) {
    if (error)
      *error = "camera did not deliver an RGB frame";
    gst_sample_unref(sample);
    return PullResult::kError;
  }

  GstMapInfo map;
  if (!gst_buffer_map(buffer, &map, GST_MAP_READ)) {
    if (error)
      *error = "cannot map camera buffer";
    gst_sample_unref(sample);
    return PullResult::kError;
  }

  const int width = GST_VIDEO_INFO_WIDTH(&info);
  const int height = GST_VIDEO_INFO_HEIGHT(&info);
  const int stride = GST_VIDEO_INFO_PLANE_STRIDE(&info, 0);
  if (width <= 0 || height <= 0 || stride <= 0 ||
      static_cast<size_t>(stride) * height > map.size) {
    if (error)
      *error = "camera delivered invalid RGB geometry";
    gst_buffer_unmap(buffer, &map);
    gst_sample_unref(sample);
    return PullResult::kError;
  }

  frame->width = width;
  frame->height = height;
  frame->stride = stride;
  frame->rgb.resize(static_cast<size_t>(stride) * height);
  std::memcpy(frame->rgb.data(), map.data, frame->rgb.size());
  gst_buffer_unmap(buffer, &map);

  const GstClockTime pts = GST_BUFFER_PTS(buffer);
  if (GST_CLOCK_TIME_IS_VALID(pts)) {
    const double seconds =
        static_cast<double>(pts) / static_cast<double>(GST_SECOND);
    uint64_t sequence =
        static_cast<uint64_t>(std::llround(seconds * impl_->fps));
    if (impl_->last_seq >= 0 &&
        sequence <= static_cast<uint64_t>(impl_->last_seq)) {
      sequence = static_cast<uint64_t>(impl_->last_seq) + 1;
    }
    frame->frame_seq = sequence;
    frame->capture_ts_ns =
        impl_->base_epoch_ns + static_cast<int64_t>(pts / GST_NSECOND);
  } else {
    frame->frame_seq = impl_->fallback_seq++;
    frame->capture_ts_ns = common::NowNs();
  }
  impl_->last_seq = static_cast<int64_t>(frame->frame_seq);

  gst_sample_unref(sample);
  return PullResult::kFrame;
}

void Camera::Stop() {
  if (!impl_)
    return;
  impl_->running = false;
  if (impl_->pipeline != nullptr) {
    gst_element_set_state(impl_->pipeline, GST_STATE_NULL);
  }
  if (impl_->sink != nullptr) {
    gst_object_unref(GST_OBJECT(impl_->sink));
    impl_->sink = nullptr;
  }
  if (impl_->bus != nullptr) {
    gst_object_unref(impl_->bus);
    impl_->bus = nullptr;
  }
  if (impl_->pipeline != nullptr) {
    gst_object_unref(impl_->pipeline);
    impl_->pipeline = nullptr;
  }
}

} // namespace bhoaneyes::capture
