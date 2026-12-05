// Photos & Gallery - grid of JPG/SJPG/PNG/BMP pictures from /littlefs/photos
// and /sd/photos with lazily decoded thumbnails, full-screen viewer (swipe,
// info overlay, delete), and a Generate tab that renders plasma, Mandelbrot
// (tap to zoom), Voronoi, flow fields and panel test patterns into a PSRAM
// canvas, saveable as BMP.
#pragma once
#include "AppBase.h"

AppBase *createPhotosApp();
