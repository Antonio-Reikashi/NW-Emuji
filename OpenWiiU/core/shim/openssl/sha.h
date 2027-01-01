// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <stddef.h>

#define SHA_DIGEST_LENGTH 20
#define SHA256_DIGEST_LENGTH 32

static inline unsigned char* SHA1(const unsigned char* d, size_t n, unsigned char* md)
{
	CC_SHA1(d, (CC_LONG)n, md);
	return md;
}

static inline unsigned char* SHA256(const unsigned char* d, size_t n, unsigned char* md)
{
	CC_SHA256(d, (CC_LONG)n, md);
	return md;
}
