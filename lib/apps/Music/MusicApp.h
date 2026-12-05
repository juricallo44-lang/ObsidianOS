// Music - MP3 and WAV player in the PocketlumeOS style: home tiles, Now Playing
// (cover art from ID3, format chips, seek, shuffle/repeat, favourite, volume),
// Library (songs, albums, artists, folders, favourites, recently played,
// search), playlists, the Up Next queue, a 7-band equalizer with presets, bass
// boost and loudness, a sleep timer with fade-out, plus Chiptune (built-in
// songs and a 16-step, 4-voice sequencer) and Recorder (16 kHz mono WAV).
// Playback continues in the background (MusicPlayer) after the app closes.
#pragma once
#include "AppBase.h"

AppBase *createMusicApp();
