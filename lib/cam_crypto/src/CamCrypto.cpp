#include "CamCrypto.h"

#include <esp_random.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/ecp.h>

namespace CamCrypto {

const uint8_t kPmk[16] = {'O', 'b', 's', 'i', 'd', 'i', 'a', 'n', 'O', 'S', '-', 'C', 'a', 'm', '0', '1'};

namespace {
int rng(void *, unsigned char *out, size_t len) {
  esp_fill_random(out, len);
  return 0;
}
} // namespace

void wipe(void *p, unsigned n) {
  volatile uint8_t *v = static_cast<volatile uint8_t *>(p);
  while (n--) *v++ = 0;
}

bool keypair(uint8_t priv[32], uint8_t pub[32]) {
  mbedtls_ecp_group grp;
  mbedtls_mpi d;
  mbedtls_ecp_point q;
  mbedtls_ecp_group_init(&grp);
  mbedtls_mpi_init(&d);
  mbedtls_ecp_point_init(&q);
  size_t olen = 0;
  int rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_CURVE25519);
  if (!rc) rc = mbedtls_ecdh_gen_public(&grp, &d, &q, rng, nullptr);
  if (!rc) rc = mbedtls_mpi_write_binary_le(&d, priv, 32);
  // Montgomery curves are written as the 32-byte little-endian X coordinate
  if (!rc) rc = mbedtls_ecp_point_write_binary(&grp, &q, MBEDTLS_ECP_PF_UNCOMPRESSED, &olen, pub, 32);
  if (!rc && olen != 32) rc = -1;
  mbedtls_ecp_point_free(&q);
  mbedtls_mpi_free(&d);
  mbedtls_ecp_group_free(&grp);
  if (rc) wipe(priv, 32);
  return rc == 0;
}

bool shared(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t out[32]) {
  mbedtls_ecp_group grp;
  mbedtls_mpi d, z;
  mbedtls_ecp_point q;
  mbedtls_ecp_group_init(&grp);
  mbedtls_mpi_init(&d);
  mbedtls_mpi_init(&z);
  mbedtls_ecp_point_init(&q);
  int rc = mbedtls_ecp_group_load(&grp, MBEDTLS_ECP_DP_CURVE25519);
  if (!rc) rc = mbedtls_mpi_read_binary_le(&d, priv, 32);
  if (!rc) rc = mbedtls_ecp_point_read_binary(&grp, &q, peerPub, 32);
  if (!rc) rc = mbedtls_ecdh_compute_shared(&grp, &z, &q, &d, rng, nullptr);
  if (!rc) rc = mbedtls_mpi_write_binary_le(&z, out, 32);
  if (!rc) { // an all-zero secret means the peer sent a low-order point
    uint8_t acc = 0;
    for (int i = 0; i < 32; ++i) acc |= out[i];
    if (!acc) rc = -1;
  }
  mbedtls_ecp_point_free(&q);
  mbedtls_mpi_free(&z);
  mbedtls_mpi_free(&d);
  mbedtls_ecp_group_free(&grp);
  if (rc) wipe(out, 32);
  return rc == 0;
}

} // namespace CamCrypto
