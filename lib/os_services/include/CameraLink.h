// CameraLink — wireless camera nodes (ESP32-S3 + OV7670, see camera_node/)
// over ESP-NOW, protocol in os_logic/camproto.h.
//
// The task (Core 0) answers node hellos on the radio's current channel (the
// router's while Wi-Fi is connected: it never changes the channel), pairs
// nodes (X25519, encrypted ESP-NOW peers), keeps links alive with heartbeats,
// reassembles frames in PSRAM, decodes them to RGB565 and scans for QR codes.
// Results reach the UI as EventBus events (EventType::Cam*). Every function
// here may be called from any task; commands are queued to the camera task.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace CameraLink {
enum class State : uint8_t {
  Idle = 0,   // the Camera app is not showing the viewfinder
  Searching,  // looking for nodes (first seconds of viewing)
  NoNodes,    // none heard for a while
  Pairing,    // waiting for a node to answer a pairing request
  Connecting, // a paired node is in range, link or stream not up yet
  Connected,  // frames are arriving
  Busy,       // the node streams to another device
};

constexpr int kMaxTrusted = 6;
constexpr int kMaxNodes = 10;
constexpr int kFrameW = 320, kFrameH = 240;

struct NodeInfo {
  uint8_t mac[6];
  char name[17];  // name the node announces
  char alias[17]; // name given on this device ("" = none)
  int8_t rssi;    // last packet, dBm
  uint8_t channel;
  bool trusted;
  bool nearby;    // heard in the last 10 s
  bool linked;    // encrypted traffic in the last 6 s
  bool busy;      // streaming to another device
  bool pairable;  // accepts new pairings now
  bool preferred; // the node the viewfinder uses
};

struct PairPrompt {
  uint8_t mac[6];
  char name[17];
};

constexpr int kThumbW = 80, kThumbH = 60;
struct Snapshot {
  char path[96];
  uint16_t w, h;               // thumbnail size
  uint16_t px[kThumbW * kThumbH]; // RGB565 in display byte order
};

struct Stats {
  float fps;        // frames shown per second (last 2 s)
  int8_t rssi;      // dBm of the streaming node
  uint8_t quality;  // JPEG quality the node uses
  uint8_t nodeFps;  // frame rate the node aims for
  uint32_t dropped; // frames lost or corrupt since viewing started
};

void begin();      // after ChatService::begin (shares ESP-NOW through EspNowHub)
void task(void *); // FreeRTOS entry (Core 0)

// Viewfinder
void setViewing(bool on);        // Camera app viewfinder visible: find, connect, stream
void setResolution(bool qqvga);  // 160x120 for more frames per second
void setFlip(bool vflip, bool mirror);
void setQrScan(bool on);         // decode QR codes from the stream (EventType::CamQr)
void snapshot();                 // best quality, saved to the photos folder (EventType::CamSnapshot)
// Video: every frame as it arrives, MJPEG AVI in /sd/videos (EventType::CamRecord).
// Stops by itself when the viewfinder closes, the link drops for 5 s, the
// resolution changes or the file reaches 1 GB.
void record(bool on);
bool recording();
uint32_t recordingMs();          // length so far
State state();
bool activeName(char out[17]);   // the node the viewfinder uses (alias or name)
Stats stats();
bool flip(bool &vflip, bool &mirror);
bool qqvga();

// Frames: CamFrame names a buffer; it stays valid until frameShown() for a later one.
const uint16_t *frameBuffer(int idx);
void frameShown(int idx);

// Nodes
int nodes(NodeInfo *out, int max); // trusted first, then nearby
void connect(const uint8_t mac[6]); // pair (untrusted) or make it the viewfinder's node
void pairReply(const uint8_t mac[6], bool allow); // answer to CamPairPrompt
void forget(const uint8_t mac[6]);
void rename(const uint8_t mac[6], const char *alias); // "" clears
} // namespace CameraLink
