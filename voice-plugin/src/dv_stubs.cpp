// dv_stubs.cpp -- this plugin is voice only, so the three platform factories that DiiscordU's VoiceClient links against for VIDEO
// (H.264 decoder: h264.rpl, camera: camera.rpl, encoder: x264) are answered with "not available". That keeps all three libraries,
// and everything they would allocate, out of the plugin. They are exactly what DiiscordU's own non-Wii U builds return.
// VoiceClient::setVideoEnabled(false) (dv_session.cpp) additionally stops it asking the server for video at all.
#include <memory>

#include "voice/video.h"
#include "voice/video_send.h"

namespace video {
std::unique_ptr<IDecoder> makePlatformDecoder() { return nullptr; }
std::unique_ptr<ICamera> makePlatformCamera() { return nullptr; }
std::unique_ptr<IEncoder> makePlatformEncoder() { return nullptr; }
} // namespace video
