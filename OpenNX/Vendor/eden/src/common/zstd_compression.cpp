// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <memory>
#include <zstd.h>

#include "common/zstd_compression.h"

namespace Common::Compression {

std::vector<u8> CompressDataZSTD(const u8* source, std::size_t source_size, s32 compression_level) {
    compression_level = std::clamp(compression_level, 1, ZSTD_maxCLevel());

    const std::size_t max_compressed_size = ZSTD_compressBound(source_size);
    std::vector<u8> compressed(max_compressed_size);

    const std::size_t compressed_size =
        ZSTD_compress(compressed.data(), compressed.size(), source, source_size, compression_level);

    if (ZSTD_isError(compressed_size)) {
        // Compression failed
        return {};
    }

    compressed.resize(compressed_size);

    return compressed;
}

std::vector<u8> CompressDataZSTDDefault(const u8* source, std::size_t source_size) {
    return CompressDataZSTD(source, source_size, ZSTD_CLEVEL_DEFAULT);
}

std::vector<u8> DecompressDataZSTD(std::span<const u8> compressed) {
    const std::size_t decompressed_size =
        ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    std::vector<u8> decompressed(decompressed_size);

    const std::size_t uncompressed_result_size = ZSTD_decompress(
        decompressed.data(), decompressed.size(), compressed.data(), compressed.size());

    if (decompressed_size != uncompressed_result_size || ZSTD_isError(uncompressed_result_size)) {
        // Decompression failed
        return {};
    }
    return decompressed;
}

std::size_t DecompressDataZSTD(std::span<const u8> compressed, std::span<u8> output) {
    const std::size_t result =
        ZSTD_decompress(output.data(), output.size(), compressed.data(), compressed.size());
    return ZSTD_isError(result) ? 0 : result;
}

std::optional<FrameInfoZSTD> GetFrameInfoZSTD(std::span<const u8> compressed) {
    const std::size_t frame_size = ZSTD_findFrameCompressedSize(compressed.data(), compressed.size());
    if (ZSTD_isError(frame_size)) {
        return std::nullopt;
    }
    const unsigned long long content = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (content == ZSTD_CONTENTSIZE_ERROR) {
        return std::nullopt;
    }
    FrameInfoZSTD info{frame_size, std::nullopt};
    if (content != ZSTD_CONTENTSIZE_UNKNOWN) {
        info.content_size = static_cast<u64>(content);
    }
    return info;
}

std::optional<u64> DecompressStreamZSTD(const std::function<std::size_t(std::span<u8>)>& read,
                                        const std::function<bool(std::span<const u8>)>& write) {
    std::unique_ptr<ZSTD_DStream, decltype(&ZSTD_freeDStream)> stream{ZSTD_createDStream(),
                                                                       &ZSTD_freeDStream};
    if (!stream || ZSTD_isError(ZSTD_initDStream(stream.get()))) {
        return std::nullopt;
    }
    std::vector<u8> in_buffer(ZSTD_DStreamInSize());
    std::vector<u8> out_buffer(ZSTD_DStreamOutSize());
    ZSTD_inBuffer in{in_buffer.data(), 0, 0};
    u64 produced = 0;
    bool frame_done = false;
    bool output_full = false;
    while (true) {
        if (in.pos == in.size && !output_full) {
            in.size = read(std::span{in_buffer});
            in.pos = 0;
            if (in.size == 0) {
                return frame_done ? std::optional<u64>{produced} : std::nullopt;
            }
            if (frame_done) {
                return std::nullopt;
            }
        }
        ZSTD_outBuffer out{out_buffer.data(), out_buffer.size(), 0};
        const std::size_t ret = ZSTD_decompressStream(stream.get(), &out, &in);
        if (ZSTD_isError(ret)) {
            return std::nullopt;
        }
        output_full = out.pos == out.size;
        if (out.pos != 0) {
            if (!write(std::span<const u8>{out_buffer.data(), out.pos})) {
                return std::nullopt;
            }
            produced += out.pos;
        }
        if (ret == 0) {
            frame_done = true;
            if (in.pos != in.size) {
                return std::nullopt;
            }
        }
    }
}

} // namespace Common::Compression
