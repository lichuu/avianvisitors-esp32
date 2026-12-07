// Over-the-air updates for the standalone build. Written by tools/publish.py init.
// Delete this file to build a frame that never checks for updates.
#pragma once

// Where the release workflow publishes the update feed. A build can point
// somewhere else with -D UPDATE_URL=... (the bench build does, to try an update).
#ifndef UPDATE_URL
#define UPDATE_URL "https://lichuu.github.io/avianvisitors-esp32/ota"
#endif

// The public half of the signing key. Frames install only what it signed.
#define UPDATE_PUBLIC_KEY \
  "-----BEGIN PUBLIC KEY-----\n" \
  "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEBUPnnOJfBM58aFXtPrxBkepBpfK4\n" \
  "UbE8Q893xYdD5h3JWcZ0l2mTx5Svi05jJ5c4taaOOOU5p6H16S8sRn/kTA==\n" \
  "-----END PUBLIC KEY-----\n"
