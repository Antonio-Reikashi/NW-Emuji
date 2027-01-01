// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <CommonCrypto/CommonDigest.h>
#include <stdlib.h>

typedef struct nw_evp_md { int kind; } EVP_MD;
typedef struct nw_evp_md_ctx
{
	int kind;
	union { CC_SHA1_CTX sha1; CC_SHA256_CTX sha256; } u;
} EVP_MD_CTX;

static inline const EVP_MD* EVP_sha1(void) { static const EVP_MD m = {1}; return &m; }
static inline const EVP_MD* EVP_sha256(void) { static const EVP_MD m = {2}; return &m; }
static inline EVP_MD_CTX* EVP_MD_CTX_new(void) { return (EVP_MD_CTX*)calloc(1, sizeof(EVP_MD_CTX)); }
static inline void EVP_MD_CTX_free(EVP_MD_CTX* c) { free(c); }

static inline int EVP_DigestInit(EVP_MD_CTX* c, const EVP_MD* m)
{
	c->kind = m->kind;
	if (m->kind == 1)
		CC_SHA1_Init(&c->u.sha1);
	else
		CC_SHA256_Init(&c->u.sha256);
	return 1;
}

static inline int EVP_DigestUpdate(EVP_MD_CTX* c, const void* d, size_t n)
{
	if (c->kind == 1)
		CC_SHA1_Update(&c->u.sha1, d, (CC_LONG)n);
	else
		CC_SHA256_Update(&c->u.sha256, d, (CC_LONG)n);
	return 1;
}

static inline int EVP_DigestFinal_ex(EVP_MD_CTX* c, unsigned char* md, unsigned int* len)
{
	if (c->kind == 1)
	{
		CC_SHA1_Final(md, &c->u.sha1);
		if (len)
			*len = 20;
	}
	else
	{
		CC_SHA256_Final(md, &c->u.sha256);
		if (len)
			*len = 32;
	}
	return 1;
}

static inline int EVP_Digest(const void* d, size_t n, unsigned char* md, unsigned int* len, const EVP_MD* m, void*)
{
	EVP_MD_CTX c;
	EVP_DigestInit(&c, m);
	EVP_DigestUpdate(&c, d, n);
	return EVP_DigestFinal_ex(&c, md, len);
}
