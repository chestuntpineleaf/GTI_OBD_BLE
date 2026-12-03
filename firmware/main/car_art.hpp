#pragma once
// Shared original pixel artwork: white five-door Golf VI GTI, stock exterior.
// Steep hatch/C-pillar, two side doors, red grille detail, five-hole Detroit-style rims.
// Reference styling: https://www.volkswagen-newsroom.com/en/images/detail/golf-vi-gti-2009-2012-85533
// The reference photo is three-door; the user's car is five-door, so the side glazing and
// both door handles are drawn separately here. No photo pixels are embedded.
#include "lvgl.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace car_art {
constexpr int W = 100, H = 38;
struct P { int x, y; };
inline void rect(uint32_t* r, int x, int y, int w, int h, uint32_t c) {
  for (int j = std::max(0,y); j < std::min(H,y+h); ++j)
    for (int i = std::max(0,x); i < std::min(W,x+w); ++i) r[j*W+i] = c | 0xff000000u;
}
inline void disk(uint32_t* r, int x, int y, int radius, uint32_t c) {
  for (int j=-radius;j<=radius;++j) for(int i=-radius;i<=radius;++i)
    if(i*i+j*j<=radius*radius) rect(r,x+i,y+j,1,1,c);
}
inline void poly(uint32_t* r, std::initializer_list<P> vertices, uint32_t c) {
  const P* p=vertices.begin(); const int n=int(vertices.size());
  int x0=W,y0=H,x1=0,y1=0;
  for (const auto& v:vertices) {x0=std::min(x0,v.x);x1=std::max(x1,v.x);y0=std::min(y0,v.y);y1=std::max(y1,v.y);}
  for(int y=std::max(0,y0);y<std::min(H,y1+1);++y) for(int x=std::max(0,x0);x<std::min(W,x1+1);++x) {
    bool inside=false;
    for(int i=0,j=n-1;i<n;j=i++)
      if((p[i].y>y)!=(p[j].y>y) && x < (p[j].x-p[i].x)*double(y-p[i].y)/(p[j].y-p[i].y)+p[i].x) inside=!inside;
    if(inside) rect(r,x,y,1,1,c);
  }
}
inline const lv_image_dsc_t* image(int scale=2, unsigned frame=0) {
  if (scale != 2 && scale != 3) return nullptr;
  static lv_image_dsc_t cache[2][4]{};
  auto& d=cache[scale-2][frame%4]; if(d.data) return &d;
  // Raster lives on the LVGL allocator, not the small ESP32 task stack.
  auto* r=static_cast<uint32_t*>(lv_malloc(W*H*4));
  if(!r) return nullptr;
  std::memset(r,0,W*H*4);
  constexpr uint32_t WHITE=0xf0f2f1, SHADE=0xb4bdc4, DARK=0x111a23, RED=0xf33449;
  // Roof flows into the hatch: deliberately no trunk deck behind the rear glass.
  poly(r,{{4,19},{7,13},{10,6},{15,3},{24,2},{56,2},{63,5},{75,16},
          {89,18},{96,21},{97,28},{93,31},{6,31},{4,27}},SHADE);
  poly(r,{{6,19},{9,13},{13,6},{18,4},{55,4},{62,7},{73,17},
          {89,19},{94,22},{94,28},{90,29},{7,29}},WHITE);
  rect(r,13,2,12,2,0xd8e1e5);    // compact roof spoiler
  rect(r,24,2,31,1,0xffffff);
  // Rear door window and fixed rear-quarter pane; thick white C-pillar at the hatch.
  poly(r,{{19,6},{42,6},{42,16},{12,16},{14,11}},0x1e2a36);
  poly(r,{{21,7},{41,7},{41,15},{15,15},{17,10}},0x354958);
  poly(r,{{22,7},{30,7},{23,15},{16,15}},0x516a7c);
  rect(r,21,7,1,9,0x263542);     // quarter pane/rear door division
  rect(r,43,5,3,12,DARK);        // dark B pillar
  poly(r,{{47,6},{56,7},{69,16},{47,16}},0x263946);
  poly(r,{{49,7},{54,8},{62,14},{49,14}},0x587080);
  poly(r,{{61,7},{74,16},{71,17},{58,6}},0xc5ced4); // A pillar
  rect(r,70,15,5,2,0xf8f9f7); rect(r,71,17,4,1,0x52616b); // mirror
  rect(r,10,17,63,1,0xffffff);
  rect(r,9,27,82,2,0xc6ced1);
  rect(r,8,30,84,2,0x313b43);    // black GTI sill
  // Two handles and two door seams: unmistakably the five-door body.
  rect(r,44,18,1,10,0xa1afb6);
  poly(r,{{71,18},{72,18},{72,25},{68,29},{67,29},{70,25}},0xadb9c0);
  poly(r,{{15,18},{16,18},{17,23},{19,25},{18,25},{16,23}},0xb2bec5);
  rect(r,24,19,4,1,0x8799a6); rect(r,49,19,4,1,0x8799a6);
  rect(r,25,18,3,1,0xffffff); rect(r,50,18,3,1,0xffffff);
  // Wrapped rear lamps / compact swept headlamp / red front grille edge.
  poly(r,{{5,18},{13,18},{12,22},{5,22}},RED);
  rect(r,5,19,6,1,0xffa0aa); rect(r,7,21,5,1,0xa51e36);
  poly(r,{{86,19},{94,21},{95,23},{87,22}},0x273540);
  rect(r,88,20,5,1,0xe1edf6); rect(r,90,21,4,1,0xf4f5ef);
  rect(r,94,22,3,1,RED); rect(r,94,24,3,4,DARK); rect(r,93,27,2,1,0x93a1aa);
  rect(r,4,30,3,1,0x909da8);
  for(int cx:{24,82}) {
    disk(r,cx,29,8,0x040507); disk(r,cx,29,7,0x1d2630);
    disk(r,cx,29,5,0xbcc8cf); disk(r,cx,29,4,0xdde3e4);
    // Five large black holes, rather than generic thin-spoke wheels.
    for(int k=0;k<5;++k) {
      double a=(k*72+frame*18-90)*3.141592653589793/180;
      int x=cx+int(std::round(3*std::cos(a))), y=29+int(std::round(3*std::sin(a)));
      disk(r,x,y,1,DARK);
      rect(r,x,y+1,1,1,DARK);
    }
    rect(r,cx-5,27,1,3,RED); disk(r,cx,29,1,0x788d9c); rect(r,cx,29,1,1,0xe7edef);
  }
  const int width=W*scale,height=H*scale;
  auto* out=static_cast<uint32_t*>(lv_malloc(width*height*4));
  if(!out){lv_free(r);return nullptr;}
  for(int y=0;y<height;++y)for(int x=0;x<width;++x)out[y*width+x]=r[(y/scale)*W+x/scale];
  lv_free(r);
  d.header.magic=LV_IMAGE_HEADER_MAGIC;d.header.cf=LV_COLOR_FORMAT_ARGB8888;
  d.header.w=width;d.header.h=height;d.header.stride=width*4;
  d.data_size=width*height*4;d.data=reinterpret_cast<const uint8_t*>(out);
  return &d;
}
} // namespace car_art
