System decoders for H.264 and AAC
SPDX-License-Identifier: GPL-2.0-or-later

H.264 and AAC are decoded by the platform: VideoToolbox and AudioToolbox on
iOS, MediaCodec through the NDK on Android.
The engines' FFmpeg builds carry no H.264, HEVC, AAC or other pooled-format
decoders (OpenVita/Tools/build_ffmpeg.py for the PS Vita engine, the
OpenPlayer ext/ffmpeg-build configuration for the PSP engine); the 3DS engine
no longer links FAAD2.

Files
  NWSysCodec.h          public interface: H264Decoder, H264StreamSplitter, AacDecoder
  NWH264Syntax.*        NAL framing, parameter sets, slice headers, SEI timing,
                        picture order count, output order, access-unit assembly
  NWSysVideo.cpp        decoder front end shared by the platform engines
  NWAacSyntax.cpp       ADTS, AudioSpecificConfig, end of a raw data block
  NWSysCodecApple.cpp   VideoToolbox / AudioToolbox engines
  NWSysCodecAndroid.cpp MediaCodec engines
  SystemCodec.cmake     nw_system_codec_sources(target [CXX20 extra sources...])

Behaviour kept from the software decoders
- Pictures leave the decoder in display order with the same delay: the reorder
  depth follows the stream's bitstream_restriction or, without it, the rules a
  software decoder applies (POC history reset at IDR pictures and frame_num
  gaps). Per-packet output counts match FFmpeg.
- Planes are the coded size (multiple of 16) with the crop rectangle reported
  separately; NV12 or I420.
- AAC output is interleaved signed 16-bit. Raw AAC given in a buffer that may
  hold several access units (PS Vita sceAudiodec) is measured with the platform
  decoder itself: a second decoder instance decodes prefixes of the buffer from
  a reset state, and the shortest prefix that decodes is the access unit (a
  raw_data_block decodes only up to its END element and ignores what follows).
  About ten trial decodes per frame. ADTS frames use their header length.
  HE-AAC signalled explicitly or through the sync extension runs the SBR stage.
