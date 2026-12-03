#include "dashboard_internal.hpp"
#include "src/misc/cache/instance/lv_image_cache.h"

namespace {
using namespace dash_ui;
struct Eyes {
  int width, height, spread, radius;
  uint32_t tint;
};
constexpr Eyes faces[] = {
  {72, 84, 118, 26, 0xc9ecfa},
  {80, 100, 126, 32, 0x76efff},
  {74, 80, 116, 27, 0xa7aefa},
  {79, 103, 124, 30, 0xf3faff},
};

void place(lv_obj_t* eye, int x, int y, int w, int h, int radius, uint32_t tint) {
  if (lv_obj_get_width(eye) != w || lv_obj_get_height(eye) != h) lv_obj_set_size(eye, w, h);
  if (lv_obj_get_x(eye) != x || lv_obj_get_y(eye) != y) lv_obj_set_pos(eye, x, y);
  if (lv_obj_get_style_radius(eye, LV_PART_MAIN) != radius) lv_obj_set_style_radius(eye, radius, 0);
  setBgColor(eye, tint);
}
}

void Dashboard::setAssistant(Face face, uint32_t ms, const uint8_t* bitmap, uint32_t version) {
  using namespace dash_ui;
  const bool changed = face != face_;
  face_ = face;
  setHidden(facePanel_, face == FaceOff);
  if (face == FaceOff) return;
  const bool art = bitmap != nullptr;
  setHidden(faceImage_, !art);
  for (auto* eye : eye_) setHidden(eye, art);
  if (art) {
    if (changed || faceBitmap_.data != bitmap || faceBitmapVersion_ != version) {
      lv_image_cache_drop(&faceBitmap_);
      faceBitmap_.header.magic = LV_IMAGE_HEADER_MAGIC;
      faceBitmap_.header.cf = LV_COLOR_FORMAT_RGB565;
      faceBitmap_.header.w = faceBitmap_.header.h = FaceImageSide;
      faceBitmap_.header.stride = FaceImageSide * 2;
      faceBitmap_.data_size = FaceImageSide * FaceImageSide * 2;
      faceBitmap_.data = bitmap;
      faceBitmapVersion_ = version;
      lv_image_set_src(faceImage_, &faceBitmap_);
      lv_obj_invalidate(faceImage_);
    }
    return;
  }
  const uint32_t frame = ms / 55; // Keep the animation below 20 fps while the BLE voice stream runs.
  if (!changed && frame == faceTick_) return;
  faceTick_ = frame;
  const auto& e = faces[face];
  const double t = frame * .055;
  int travel = face == FaceThinking ? int(20 * std::sin(t * 3.7)) : 0;
  int amplitude = face == FaceSpeaking ? 11 : face == FaceListening ? 4 : 2;
  double pulse = std::sin(t * (face == FaceSpeaking ? 12.0 : 4.0));
  unsigned blink = frame % 97;
  int height = e.height + int(amplitude * pulse);
  if ((face == FaceIdle || face == FaceThinking) && blink >= 94 && blink <= 96)
    height = blink == 95 ? 15 : height / 2;
  for (int i = 0; i < 2; ++i) {
    int h = height + (face == FaceThinking && height > 20 ? int((i ? -1 : 1)*5*pulse) : 0);
    int center = 233 + (i ? 1 : -1) * e.spread / 2 + travel;
    place(eye_[i], center - e.width / 2, 229 - h / 2, e.width, h, std::min(e.radius, h / 2), e.tint);
  }
}

void Dashboard::setThermalAlert(bool high, bool warm, int temperature) {
  using namespace dash_ui;
  setHidden(thermalPanel_, !high && !warm);
  if (!high && !warm) return;
  char text[28];
  std::snprintf(text, sizeof(text), high ? "COOLANT HIGH  %d C" : "COOLANT WARM  %d C", temperature);
  setText(thermalText_, text);
  setTextColor(thermalText_, high ? WHITE : COLD);
  setBgColor(thermalPanel_, high ? 0x961f32 : TRACK);
}
