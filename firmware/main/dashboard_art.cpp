#include "boot_art.hpp"
#include <cstdint>
namespace boot_art {
static lv_image_dsc_t descriptor(const uint8_t* pixels, unsigned width, unsigned height) {
  lv_image_dsc_t d{};
  d.header.magic = LV_IMAGE_HEADER_MAGIC;
  d.header.cf = LV_COLOR_FORMAT_RGB565;
  d.header.w = width; d.header.h = height; d.header.stride = width * 2;
  d.data_size = width * height * 2;
  d.data = pixels;
  return d;
}
#include "assets/boot_art_data.inc"
}
