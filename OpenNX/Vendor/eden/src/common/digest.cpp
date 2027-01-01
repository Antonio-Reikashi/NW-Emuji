// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include "common/digest.h"

#if defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/evp.h>
#endif

namespace Common::Digest {

#if defined(__APPLE__)

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

Sha256Hash Sha256(std::span<const u8> data) {
    Sha256Hash out{};
    CC_SHA256(data.data(), static_cast<CC_LONG>(data.size()), out.data());
    return out;
}

Sha1Hash Sha1(std::span<const u8> data) {
    Sha1Hash out{};
    CC_SHA1(data.data(), static_cast<CC_LONG>(data.size()), out.data());
    return out;
}

Md5Hash Md5(std::span<const u8> data) {
    Md5Hash out{};
    CC_MD5(data.data(), static_cast<CC_LONG>(data.size()), out.data());
    return out;
}

struct Sha256Stream::State {
    CC_SHA256_CTX ctx;
};

Sha256Stream::Sha256Stream() : state{std::make_unique<State>()} {
    CC_SHA256_Init(&state->ctx);
}

Sha256Stream::~Sha256Stream() = default;

void Sha256Stream::Update(std::span<const u8> data) {
    while (!data.empty()) {
        const auto n = std::min<std::size_t>(data.size(), 1u << 30);
        CC_SHA256_Update(&state->ctx, data.data(), static_cast<CC_LONG>(n));
        data = data.subspan(n);
    }
}

Sha256Hash Sha256Stream::Finish() {
    Sha256Hash out{};
    CC_SHA256_Final(out.data(), &state->ctx);
    return out;
}

#pragma clang diagnostic pop

#else

namespace {
template <std::size_t N>
std::array<u8, N> OneShot(std::span<const u8> data, const EVP_MD* md) {
    std::array<u8, N> out{};
    unsigned int len = 0;
    EVP_Digest(data.data(), data.size(), out.data(), &len, md, nullptr);
    return out;
}
}

Sha256Hash Sha256(std::span<const u8> data) {
    return OneShot<32>(data, EVP_sha256());
}

Sha1Hash Sha1(std::span<const u8> data) {
    return OneShot<20>(data, EVP_sha1());
}

Md5Hash Md5(std::span<const u8> data) {
    return OneShot<16>(data, EVP_md5());
}

struct Sha256Stream::State {
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    ~State() {
        EVP_MD_CTX_free(ctx);
    }
};

Sha256Stream::Sha256Stream() : state{std::make_unique<State>()} {
    EVP_DigestInit_ex(state->ctx, EVP_sha256(), nullptr);
}

Sha256Stream::~Sha256Stream() = default;

void Sha256Stream::Update(std::span<const u8> data) {
    if (!data.empty()) {
        EVP_DigestUpdate(state->ctx, data.data(), data.size());
    }
}

Sha256Hash Sha256Stream::Finish() {
    Sha256Hash out{};
    unsigned int len = 0;
    EVP_DigestFinal_ex(state->ctx, out.data(), &len);
    return out;
}

#endif

}
