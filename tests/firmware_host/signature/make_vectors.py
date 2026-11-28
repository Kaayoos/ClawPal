"""Writes vectors.h for test_plugin_signature.c: a manifest signed by a throwaway P-256 key that
exists only while this runs, the key's public half, and an unrelated key. No firmware trusts
either, and nothing keeps the private key. Needs `cryptography` (ESP-IDF's Python has it)."""
import pathlib
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils


def public(key):
    return key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)


key, other = ec.generate_private_key(ec.SECP256R1()), ec.generate_private_key(ec.SECP256R1())
manifest = b'{"format":1,"id":"hello","name":"Hello","version":"1.0.0","api":"1.0","size":64,"sha256":"' + b"ab" * 32 + b'"}'
r, s = utils.decode_dss_signature(key.sign(manifest, ec.ECDSA(hashes.SHA256())))
c = lambda data: ", ".join(f"0x{x:02x}" for x in data)
pathlib.Path(__file__).with_name("vectors.h").write_text(
    "/* Written by make_vectors.py with a throwaway key (TEST ONLY): no firmware trusts it. */\n"
    f"static const uint8_t test_catalog_key[65] = {{{c(public(key))}}};\n"
    f"static const uint8_t other_key[65] = {{{c(public(other))}}};\n"
    f"static const uint8_t signed_manifest[{len(manifest)}] = {{{c(manifest)}}};\n"
    f"static const uint8_t manifest_signature[64] = {{{c(r.to_bytes(32, 'big') + s.to_bytes(32, 'big'))}}};\n",
    encoding="utf-8")
