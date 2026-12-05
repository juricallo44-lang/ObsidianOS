// Music & Audio - Library (validated PCM WAV from /littlefs/music and
// /sd/music, playlist with repeat/shuffle that keeps advancing in the
// background), Chiptune (built-in songs + a 16-step, 4-voice sequencer) and
// Recorder (16 kHz mono WAV with a live level meter).
#pragma once
#include "AppBase.h"

AppBase *createMusicApp();
