// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "NWOfficialConfigFields.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct NWOfficialVita NWOfficialVita;
typedef enum NWOfficialConfigKey
#ifdef __cplusplus
    : int32_t
#endif
{
#define NW_CONFIG_ENUM(name, key, member, value, lo, hi, restart) NWConfig##name,
    NW_CONFIG_SHARED(NW_CONFIG_ENUM)
    NW_CONFIG_GLOBAL(NW_CONFIG_ENUM)
    NW_CONFIG_IOS(NW_CONFIG_ENUM)
    NWConfigScreenFilter, NWConfigDisplayMode,
    NW_CONFIG_SHARED_V25(NW_CONFIG_ENUM)
    NW_CONFIG_SHARED_V26(NW_CONFIG_ENUM)
    NW_CONFIG_SHARED_V27(NW_CONFIG_ENUM)
#undef NW_CONFIG_ENUM
    NWConfigCount
} NWOfficialConfigKey;
typedef struct NWOfficialConfigValues {
    uint32_t struct_size;
    uint32_t has_game_override;
    double values[NWConfigCount];
    char memory_mapping[64];
} NWOfficialConfigValues;
int NWOfficialConfigGet(NWOfficialVita *, const char *title, NWOfficialConfigValues *, char *error, size_t capacity);
int NWOfficialConfigSet(NWOfficialVita *, const char *title, NWOfficialConfigKey, double value, char *error, size_t capacity);
int NWOfficialConfigResetGame(NWOfficialVita *, const char *title, char *error, size_t capacity);
int NWOfficialClearGraphicsCache(NWOfficialVita *,const char *title,char *error,size_t capacity);
typedef struct NWOfficialGraphicsMetrics {
    uint64_t pipelineSkipsTotal,pipelineSkipsLastMinute,precompiledShaders,precompiledPipelines;
    uint64_t completed,total;
    double precompileSeconds;
    uint32_t preparing;
} NWOfficialGraphicsMetrics;
int NWOfficialGetGraphicsMetrics(NWOfficialVita *,NWOfficialGraphicsMetrics *);
typedef struct NWOfficialAudioMetrics {
    uint64_t underrunFrames;
    uint32_t failures;
    int32_t lastStatus,queueFrames,sessionActive,sessionPlayback;
} NWOfficialAudioMetrics;
int NWOfficialGetAudioMetrics(NWOfficialVita *,NWOfficialAudioMetrics *);
int NWOfficialSkipGraphicsPreparation(NWOfficialVita *);
int NWOfficialConfigSupportsGame(NWOfficialConfigKey);
int NWOfficialConfigNeedsRestart(NWOfficialConfigKey);
#ifdef __cplusplus
}
#endif
