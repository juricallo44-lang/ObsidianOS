// CamCrypto — the X25519 key agreement both ends of a camera link run when a
// node is paired (mbedtls, ESP32 only). Shared by PocketlumeOS (CameraLink) and
// the camera node firmware (camera_node/), so both derive keys the same way.
// The derived 16-byte key becomes the ESP-NOW LMK of the pair (see
// oslogic::cam::deriveLinkKey); the private key is used once and wiped.
#pragma once
#include <stdint.h>

namespace CamCrypto {
// ESP-NOW primary master key: the same on every PocketlumeOS device and node.
// It only wraps the per-pair LMKs inside the Wi-Fi driver; secrecy comes from
// the LMK, which never goes over the air.
extern const uint8_t kPmk[16];

bool keypair(uint8_t priv[32], uint8_t pub[32]);
bool shared(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t out[32]);
void wipe(void *p, unsigned n); // not optimised away
} // namespace CamCrypto
