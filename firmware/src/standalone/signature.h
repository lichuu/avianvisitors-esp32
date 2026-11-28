// Checks that update files came from the frame's owner.
#pragma once

#include <cstddef>
#include <cstdint>

// True if `signature` (DER, as `openssl dgst -sha256 -sign` writes it) is a
// valid ECDSA P-256 signature of `data` by the holder of `publicKeyPem`.
bool signedBy(const char *publicKeyPem, const uint8_t *data, size_t length, const uint8_t *signature,
              size_t signatureLength);
