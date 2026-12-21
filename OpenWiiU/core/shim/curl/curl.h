// SPDX-License-Identifier: MPL-2.0
#pragma once
typedef int CURLFORMcode;
typedef int CURLoption;
enum { CURLOPT_USERAGENT = 10018 };
#ifdef __cplusplus
extern "C" int curl_easy_setopt(void* handle, CURLoption option, ...);
#else
int curl_easy_setopt(void* handle, CURLoption option, ...);
#endif
