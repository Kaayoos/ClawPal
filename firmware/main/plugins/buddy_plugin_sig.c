/* The catalog signature on a verified plugin (docs/PLUGINS.md): ECDSA P-256 over SHA-256 of the
 * manifest's exact bytes, raw r || s. The manifest names the ELF's SHA-256, so the signature
 * covers the code too. The catalog key is not the firmware signing key. */
#include "buddy_plugin_pkg.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/sha256.h"

static bool verify_one(const uint8_t hash[32], const uint8_t signature[64], const uint8_t key[65])
{
    mbedtls_ecp_group group;
    mbedtls_ecp_point point;
    mbedtls_mpi r, s;
    mbedtls_ecp_group_init(&group);
    mbedtls_ecp_point_init(&point);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    bool ok = key[0] == 0x04 && mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1) == 0 &&
              mbedtls_ecp_point_read_binary(&group, &point, key, 65) == 0 && mbedtls_ecp_check_pubkey(&group, &point) == 0 &&
              mbedtls_mpi_read_binary(&r, signature, 32) == 0 && mbedtls_mpi_read_binary(&s, signature + 32, 32) == 0 &&
              mbedtls_ecdsa_verify(&group, hash, 32, &point, &r, &s) == 0;
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&point);
    mbedtls_ecp_group_free(&group);
    return ok;
}

bool buddy_plugin_signature_valid(const uint8_t *manifest, size_t manifest_length, const uint8_t signature[64],
                                  const uint8_t (*keys)[65], unsigned count)
{
    if (!manifest || !signature || !keys || !count) return false;
    uint8_t hash[32];
    if (mbedtls_sha256(manifest, manifest_length, hash, 0) != 0) return false;
    for (unsigned i = 0; i < count; ++i) if (verify_one(hash, signature, keys[i])) return true;
    return false;
}
