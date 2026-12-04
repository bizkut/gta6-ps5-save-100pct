#pragma once
#include <stdint.h>
#include <stddef.h>
/* SHA-256 continuing from a state that already absorbed `consumed` bytes (HMAC pad states). */
void sha256_state(const uint32_t init[8], size_t consumed, const uint8_t *data, size_t len, uint8_t out[32]);
