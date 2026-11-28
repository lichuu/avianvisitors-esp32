#include "signature.h"

#include <cstring>

#include <mbedtls/md.h>
#include <mbedtls/pk.h>

bool signedBy(const char *publicKeyPem, const uint8_t *data, size_t length, const uint8_t *signature,
              size_t signatureLength) {
  uint8_t digest[32];
  if (mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), data, length, digest) != 0) return false;
  mbedtls_pk_context key;
  mbedtls_pk_init(&key);
  // The PEM parser wants the terminating NUL counted.
  bool ok = mbedtls_pk_parse_public_key(&key, reinterpret_cast<const uint8_t *>(publicKeyPem),
                                        strlen(publicKeyPem) + 1) == 0 &&
            mbedtls_pk_verify(&key, MBEDTLS_MD_SHA256, digest, sizeof digest, signature, signatureLength) == 0;
  mbedtls_pk_free(&key);
  return ok;
}
