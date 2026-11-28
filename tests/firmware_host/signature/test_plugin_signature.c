/* The catalog signature check (firmware/main/plugins/buddy_plugin_sig.c) against the real
 * mbedTLS 3.6 from ESP-IDF, with a throwaway test key that no firmware trusts (docs/PLUGINS.md). Built
 * and run by tests/firmware_host/run.py; make_vectors.py writes vectors.h. */
#include <stdio.h>
#include <string.h>
#include "buddy_plugin_pkg.h"
#include "vectors.h"

static int failed, passed;
static void check(int ok, const char *name)
{
    if (ok) ++passed; else { ++failed; printf("FAIL %s\n", name); }
}

int main(void)
{
    const uint8_t (*keys)[65] = &test_catalog_key;
    const uint8_t both[2][65];
    memcpy((void *)both[0], other_key, 65);
    memcpy((void *)both[1], test_catalog_key, 65);
    check(buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), manifest_signature, keys, 1),
          "a manifest signed by the catalog key is verified");
    check(buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), manifest_signature, both, 2),
          "any of several catalog keys may have signed it");
    check(!buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), manifest_signature, &other_key, 1),
          "another key's signature is not");
    uint8_t changed[sizeof(signed_manifest)];
    memcpy(changed, signed_manifest, sizeof(changed));
    changed[sizeof(changed) - 3] ^= 1; /* one bit of the ELF hash the manifest names */
    check(!buddy_plugin_signature_valid(changed, sizeof(changed), manifest_signature, keys, 1), "a changed manifest is not");
    uint8_t signature[64];
    memcpy(signature, manifest_signature, 64);
    signature[10] ^= 0x80;
    check(!buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), signature, keys, 1), "a changed signature is not");
    memset(signature, 0, 64);
    check(!buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), signature, keys, 1), "a zero signature is not");
    memset(signature, 0xff, 64);
    check(!buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), signature, keys, 1), "an out-of-range signature is not");
    uint8_t bad_key[65];
    memcpy(bad_key, test_catalog_key, 65);
    bad_key[64] ^= 1; /* off the curve */
    check(!buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), manifest_signature, &bad_key, 1), "a key off the curve is refused");
    check(!buddy_plugin_signature_valid(signed_manifest, sizeof(signed_manifest), manifest_signature, NULL, 0),
          "with no catalog key (today's firmware) nothing is verified");
    printf("%d plugin signature checks passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
