// Approved fine-pixel white five-door Golf VI GTI, no shark-fin antenna.
// Static RGB565 flash resources; animation uses clipping and primitive image opacity.
// No video decoder, per-frame allocation, or whole-object transparency layers.
#include "dashboard_internal.hpp"
#include "boot_art.hpp"
using namespace dash_ui;
namespace {
double ramp(uint32_t t, uint32_t start, uint32_t duration) {
  return t <= start ? 0 : std::min(1.0, double(t - start) / duration);
}
double smooth(double p) { return p * p * (3 - 2 * p); }
lv_opa_t opacity(double p) { return lv_opa_t(std::clamp(int(p * 255), 0, 255)); }
void imageOpa(lv_obj_t* o, lv_opa_t a) {
  if (lv_obj_get_style_image_opa(o, LV_PART_MAIN) != a) lv_obj_set_style_image_opa(o, a, 0);
}
void bgOpa(lv_obj_t* o, lv_opa_t a) {
  if (lv_obj_get_style_bg_opa(o, LV_PART_MAIN) != a) lv_obj_set_style_bg_opa(o, a, 0);
}
void position(lv_obj_t* o, int x, int y) {
  if (lv_obj_get_x(o) != x || lv_obj_get_y(o) != y) lv_obj_set_pos(o, x, y);
}
lv_obj_t* image(lv_obj_t* parent, const lv_image_dsc_t& resource, bool antialias) {
  auto* o = lv_image_create(parent);
  lv_image_set_src(o, &resource);
  lv_image_set_antialias(o, antialias);
  lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
  return o;
}
}
void Dashboard::buildBoot() {
  boot_ = box(root_, 0, 0, 466, 466, 0x000000);
  for (unsigned i = 0; i < 2; ++i) {
    bootCarClips_[i] = box(boot_, 0, 140, 1, 224, 0x000000);
    bgOpa(bootCarClips_[i], 0);
    // Default child clipping reveals the car a column at a time; no alpha-mask buffer.
    lv_obj_remove_flag(bootCarClips_[i], LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    bootCars_[i] = image(bootCarClips_[i], boot_art::car, false);
    imageOpa(bootCars_[i], i == 0 ? 76 : 255);
    setHidden(bootCarClips_[i], true);
  }
  logo_ = image(boot_, boot_art::logo, true);
  lv_image_set_pivot(logo_, 0, 0);
  imageOpa(logo_, 0);
  bootCaption_ = image(boot_, boot_art::caption, true);
  position(bootCaption_, 153, 369);
  imageOpa(bootCaption_, 0);
  bootLine_ = box(boot_, 233, 263, 1, 2, RED);
  bgOpa(bootLine_, 0);
  puts("GTI_UI intro theme=golf6_pixel_v2 duration=6100 assets=rgb565");
}
void Dashboard::updateBoot(uint32_t t) {
  if (bootSkipped_ || t >= BOOT_MS) {
    bootDone_ = true;
    setHidden(boot_, true);
    return;
  }
  bootDone_ = false;
  const uint32_t frame = t / 50; // 20 fps on the panel; data collection stays independent.
  if (frame == bootFrame_) return;
  bootFrame_ = frame;
  t = frame * 50;
  const double depart = ramp(t, 3650, 650);
  const double arrive = ramp(t, 300, 850);
  const int carX = -int(12 * depart);
  const int carY = 140 + int(8 * std::pow(1-arrive, 3)) - int(5 * depart);
  const double progress[] = {ramp(t, 300, 850), ramp(t, 1000, 1150)};
  for (unsigned i = 0; i < 2; ++i) {
    const int width = int(466 * progress[i]);
    setHidden(bootCarClips_[i], width == 0 || depart >= 1);
    if (width > 0 && depart < 1) {
      if (lv_obj_get_width(bootCarClips_[i]) != width) lv_obj_set_width(bootCarClips_[i], width);
      position(bootCarClips_[i], carX, carY);
      imageOpa(bootCars_[i], opacity((i == 0 ? .30 : 1.0) * (1-depart)));
    }
  }
  const double settle = smooth(ramp(t, 3800, 800));
  const double fadeOut = 1-ramp(t, 5250, 400);
  const int logoWidth = 150 + int(80 * settle);
  const int zoom = (logoWidth * 256 + 115) / 230;
  if (lv_image_get_scale(logo_) != zoom) lv_image_set_scale(logo_, zoom);
  position(logo_, (466-logoWidth)/2, 72+int(118*settle));
  imageOpa(logo_, opacity(ramp(t, 50, 550) * fadeOut));
  position(bootCaption_, 153, 369-int(95*settle));
  imageOpa(bootCaption_, opacity(ramp(t, 1800, 600) * fadeOut));
  const double line = ramp(t, 4050, 600);
  const int lineWidth = std::max(1, int(180*line));
  if (lv_obj_get_width(bootLine_) != lineWidth) lv_obj_set_width(bootLine_, lineWidth);
  position(bootLine_, (466-lineWidth)/2, 263);
  bgOpa(bootLine_, opacity(line * fadeOut));
  // Fade the primitive background, exposing the actual current instrument page.
  bgOpa(boot_, opacity(1-ramp(t, 5650, 450)));
}
