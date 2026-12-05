// camproto — the ESP-NOW protocol between PocketlumeOS devices and wireless
// camera nodes (an ESP32-S3 with an OV7670, firmware in camera_node/).
// Pure code, shared by both sides and tested on the host.
//
// Every packet starts with the magic bytes 'C','M', the protocol version and a
// packet type. ChatService packets start with 0x53 0x4F, so one ESP-NOW receive
// callback can hand each packet to its owner by its first two bytes.
//
// Discovery and pairing packets go to the broadcast address (unencrypted) and
// name their target MAC in the body. Once a pair is trusted, everything else is
// unicast to an encrypted ESP-NOW peer whose LMK both sides derived with X25519
// (deriveLinkKey), so the key itself never goes over the air.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace oslogic {
namespace cam {

constexpr uint8_t kMagic0 = 'C';
constexpr uint8_t kMagic1 = 'M';
constexpr uint8_t kVersion = 1;
constexpr size_t kHeaderLen = 4;        // magic (2), version, type
constexpr size_t kEspNowMax = 250;      // ESP-NOW v1 payload limit
constexpr size_t kChunkHeaderLen = 16;  // after the common header
constexpr size_t kChunkPayload = 228;   // 4 + 16 + 228 = 248 <= 250
constexpr uint16_t kMaxChunks = 512;    // 116 KB per frame at most
constexpr size_t kMaxFrameBytes = (size_t)kMaxChunks * kChunkPayload;
constexpr size_t kNameLen = 16;         // node name / device nickname, NUL-padded, not terminated
constexpr size_t kKeyLen = 16;          // ESP-NOW LMK
constexpr size_t kPubLen = 32;          // X25519 public key
constexpr size_t kTagLen = 8;
constexpr uint32_t kHeartbeatMs = 2000;
constexpr uint32_t kLinkTimeoutMs = 6000;
constexpr uint32_t kDwellMs = 200;
constexpr uint8_t kFirstChannel = 1;
constexpr uint8_t kLastChannel = 13;

enum class Type : uint8_t {
  Hello = 1,   // node -> broadcast
  Here,        // device -> broadcast, answers a Hello
  PairReq,     // device -> broadcast, after the user allowed the node
  PairAck,     // node -> broadcast
  Beat,        // either way, encrypted unicast
  Cmd,         // device -> node
  CmdReply,    // node -> device
  Chunk,       // node -> device, one piece of a JPEG frame
  FrameAck,    // device -> node, a frame arrived (or was dropped)
  Resend,      // device -> node, chunk numbers of a snapshot still missing
  Forget,      // either way: drop the trust for the sender
};

// Hello capability bits
constexpr uint8_t kCapQvga = 1;  // 320x240
constexpr uint8_t kCapQqvga = 2; // 160x120
constexpr uint8_t kCapJpeg = 4;
constexpr uint8_t kCapPairing = 8; // the node accepts new pairings now

enum class Res : uint8_t { Qvga = 0, Qqvga = 1 };
inline int resWidth(Res r) { return r == Res::Qqvga ? 160 : 320; }
inline int resHeight(Res r) { return r == Res::Qqvga ? 120 : 240; }

enum class CmdId : uint8_t { Start = 1, Stop, SetRes, SetQuality, Snapshot, SetFlip };
enum class CmdStatus : uint8_t { Ok = 0, Busy, Failed, Unknown };

// Beat.state (node side)
enum class NodeState : uint8_t { Idle = 0, Streaming, Snapshot };

struct Hello {
  char name[kNameLen + 1];
  uint8_t mac[6];
  uint8_t caps;
  uint8_t busy; // 1 while streaming to some device
};
struct Here {
  uint8_t target[6]; // the node being answered
  uint8_t mac[6];    // the device answering
  char nick[kNameLen + 1];
  uint8_t channel;
  uint8_t trusted;   // the device trusts this node
};
struct PairReq {
  uint8_t target[6];
  uint8_t mac[6];
  char nick[kNameLen + 1];
  uint8_t pub[kPubLen];
};
// Closed: the node only accepts new pairings for a while after power-on or a
// press of its pairing button (and always while it trusts no device).
enum class PairStatus : uint8_t { Ok = 0, Full, Failed, Closed };
struct PairAck {
  uint8_t target[6]; // the device that asked
  uint8_t mac[6];    // the node
  uint8_t status;    // PairStatus
  uint8_t pub[kPubLen];
  uint8_t tag[kTagLen]; // confirmTag of the derived key, so a wrong key is noticed
};
struct Beat {
  uint8_t state;   // NodeState (node) or 1 = this device is viewing (device)
  uint8_t channel; // sender's Wi-Fi channel
  uint8_t fps;     // node: current frame rate
  uint8_t quality; // node: current JPEG quality
  uint8_t res;     // node: Res
  uint8_t flags;   // node: bit0 vflip, bit1 mirror, bit2 busy with another device
};
struct Cmd {
  uint16_t seq;
  uint8_t id;   // CmdId
  uint8_t arg0; // Start: Res; SetRes: Res; SetQuality: 10..95; SetFlip: bit0 vflip, bit1 mirror
  uint8_t arg1; // Start: quality (0 = node default)
};
struct CmdReply {
  uint16_t seq;
  uint8_t id;
  uint8_t status; // CmdStatus
};
struct ChunkHdr {
  uint16_t frameId;
  uint16_t index;
  uint16_t count;
  uint8_t flags;  // bit0 snapshot, bit1 last chunk sent of a resend round
  uint8_t res;    // Res
  uint32_t frameLen;
  uint32_t crc;   // crc32 of the whole frame
};
constexpr uint8_t kChunkSnapshot = 1;

enum class AckHint : uint8_t { None = 0, SlowDown = 1 };
struct FrameAck {
  uint16_t frameId;
  uint8_t ok;       // 1 complete and intact, 0 dropped
  uint8_t hint;     // AckHint
  uint16_t busyMs;  // how long the device needed to decode the last frame
};
constexpr int kResendMax = 60;
struct Resend {
  uint16_t frameId;
  uint8_t n;
  uint16_t idx[kResendMax];
};

enum class Decode : uint8_t { Ok = 0, NotOurs, BadVersion, Short, BadValue };

// Packet builders: write header + body into out (cap >= kEspNowMax), return the length (0 if cap is too small).
size_t encodeHello(const Hello &h, uint8_t *out, size_t cap);
size_t encodeHere(const Here &h, uint8_t *out, size_t cap);
size_t encodePairReq(const PairReq &p, uint8_t *out, size_t cap);
size_t encodePairAck(const PairAck &p, uint8_t *out, size_t cap);
size_t encodeBeat(const Beat &b, uint8_t *out, size_t cap);
size_t encodeCmd(const Cmd &c, uint8_t *out, size_t cap);
size_t encodeCmdReply(const CmdReply &c, uint8_t *out, size_t cap);
size_t encodeChunk(const ChunkHdr &h, const uint8_t *payload, size_t n, uint8_t *out, size_t cap);
size_t encodeFrameAck(const FrameAck &a, uint8_t *out, size_t cap);
size_t encodeResend(const Resend &r, uint8_t *out, size_t cap);
size_t encodeForget(uint8_t *out, size_t cap);

// Checks magic and version and reports the type. NotOurs: not a camera packet.
Decode peek(const uint8_t *data, size_t len, Type &type);
Decode decodeHello(const uint8_t *data, size_t len, Hello &h);
Decode decodeHere(const uint8_t *data, size_t len, Here &h);
Decode decodePairReq(const uint8_t *data, size_t len, PairReq &p);
Decode decodePairAck(const uint8_t *data, size_t len, PairAck &p);
Decode decodeBeat(const uint8_t *data, size_t len, Beat &b);
Decode decodeCmd(const uint8_t *data, size_t len, Cmd &c);
Decode decodeCmdReply(const uint8_t *data, size_t len, CmdReply &c);
// payload points into data
Decode decodeChunk(const uint8_t *data, size_t len, ChunkHdr &h, const uint8_t *&payload, size_t &n);
Decode decodeFrameAck(const uint8_t *data, size_t len, FrameAck &a);
Decode decodeResend(const uint8_t *data, size_t len, Resend &r);

// ------------------------------------------------------------ checksums and keys
uint32_t crc32(const uint8_t *data, size_t len, uint32_t crc = 0); // IEEE 802.3, chainable
void sha256(const uint8_t *data, size_t len, uint8_t out[32]);
// LMK for the pair: SHA-256("ObsidianOS camera link" | shared | device MAC | node MAC), first 16 bytes.
void deriveLinkKey(const uint8_t shared[32], const uint8_t deviceMac[6], const uint8_t nodeMac[6], uint8_t key[kKeyLen]);
// Short proof that both sides derived the same key: SHA-256(key | "confirm"), first 8 bytes.
void confirmTag(const uint8_t key[kKeyLen], uint8_t tag[kTagLen]);

// ------------------------------------------------------------ chunking
inline uint16_t chunkCount(size_t frameLen) {
  return (uint16_t)((frameLen + kChunkPayload - 1) / kChunkPayload);
}
// Byte range of chunk i; false if i is out of range.
bool chunkSlice(size_t frameLen, uint16_t i, size_t &offset, size_t &n);

// Reassembles one frame at a time into a caller-owned buffer. A chunk of a newer
// frame drops an unfinished older one; chunks of older frames are ignored.
class FrameAssembler {
public:
  enum class Add : uint8_t {
    Accepted,  // stored, frame still incomplete
    Duplicate, // already had this chunk
    Complete,  // frame finished and its CRC matches; data() / length() are valid
    Corrupt,   // frame finished but the CRC is wrong; it is dropped
    Stale,     // chunk of an older frame
    Invalid,   // inconsistent header (index >= count, wrong size, too large)
  };
  void attach(uint8_t *buf, size_t cap);
  void reset();
  Add add(const ChunkHdr &h, const uint8_t *payload, size_t n);
  bool active() const { return active_; }
  uint16_t frameId() const { return id_; }
  uint16_t received() const { return got_; }
  uint16_t count() const { return count_; }
  bool snapshot() const { return (flags_ & kChunkSnapshot) != 0; }
  uint8_t res() const { return res_; }
  const uint8_t *data() const { return buf_; }
  size_t length() const { return len_; }
  // Chunk numbers not received yet (in order), at most max.
  int missing(uint16_t *out, int max) const;
  uint32_t dropped() const { return dropped_; } // unfinished frames abandoned for newer ones

private:
  uint8_t *buf_ = nullptr;
  size_t cap_ = 0;
  bool active_ = false;
  bool haveLast_ = false;
  uint16_t id_ = 0;
  uint16_t lastDone_ = 0;
  uint16_t count_ = 0;
  uint16_t got_ = 0;
  uint8_t flags_ = 0;
  uint8_t res_ = 0;
  size_t len_ = 0;
  uint32_t crc_ = 0;
  uint32_t dropped_ = 0;
  uint8_t bits_[kMaxChunks / 8] = {};
  void start(const ChunkHdr &h);
};

// True if frame id a is newer than b (16-bit wrap-around).
inline bool newerId(uint16_t a, uint16_t b) { return (int16_t)(a - b) > 0; }

// ------------------------------------------------------------ channel scan (node side)
// Searching: hop channels 1..13, kDwellMs each, announcing on every channel.
// A reply from a trusted device locks at once; otherwise, after a full sweep,
// the channel with the most replies wins. Locked: stays until the link is lost
// (no packet for kLinkTimeoutMs) or a device reports another channel.
class ChannelScan {
public:
  enum class State : uint8_t { Scanning, Locked };
  struct Step {
    bool setChannel = false; // switch the radio to channel()
    bool announce = false;   // send a Hello (and probe trusted devices) now
  };
  void begin(uint32_t now, uint8_t startChannel = kFirstChannel);
  Step tick(uint32_t now);
  void onReply(uint8_t channel, bool trusted, uint32_t now); // a device answered on this channel
  void onTraffic(uint32_t now);                              // any packet from a paired device
  // A device says it is on this channel now. A different channel must be reported
  // twice in a row before the node moves: one stray report (a device's radio
  // briefly elsewhere during a Wi-Fi scan) must not break the link.
  void onChannelReport(uint8_t channel, uint32_t now);
  State state() const { return state_; }
  uint8_t channel() const { return ch_; }
  uint32_t sweeps() const { return sweeps_; }

private:
  State state_ = State::Scanning;
  uint8_t ch_ = kFirstChannel;
  uint8_t sweepStart_ = kFirstChannel;
  uint32_t since_ = 0;   // dwell start (scanning) or last traffic (locked)
  bool pendingSet_ = false;
  bool pendingAnnounce_ = false;
  uint8_t replies_[kLastChannel + 1] = {};
  uint32_t sweeps_ = 0;
  uint32_t lastAnnounce_ = 0;
  uint8_t reportCh_ = 0; // a different channel reported once, waiting for a second report
  void lock(uint8_t ch, uint32_t now);
  void rescan(uint32_t now, uint8_t from);
};

// ------------------------------------------------------------ flow control (node side)
// One frame in flight. Acks that come back slowly or with a slow-down hint
// lower the JPEG quality first, then the frame rate; quick acks raise them back
// towards the requested limits.
class RateControl {
public:
  void begin(uint8_t maxQuality, uint8_t maxFps);
  void setLimits(uint8_t maxQuality, uint8_t maxFps);
  // A frame finished: latency from the first chunk sent to the ack (ms), ok flag and hint.
  void onAck(uint32_t latencyMs, bool ok, bool slowDown);
  void onTimeout(); // no ack within ackTimeoutMs()
  uint8_t quality() const { return q_; }
  uint8_t fps() const { return fps_; }
  uint32_t frameIntervalMs() const { return 1000u / fps_; }
  uint32_t ackTimeoutMs() const { return 600; }

  static constexpr uint8_t kMinQuality = 10;
  static constexpr uint8_t kMinFps = 2;
  static constexpr uint32_t kSlowMs = 250; // above this a frame took too long
  static constexpr uint32_t kFastMs = 120; // below this there is room to grow

private:
  uint8_t maxQ_ = 60, maxFps_ = 15, q_ = 40, fps_ = 8;
  uint8_t goodRun_ = 0;
  void degrade();
};

} // namespace cam
} // namespace oslogic
