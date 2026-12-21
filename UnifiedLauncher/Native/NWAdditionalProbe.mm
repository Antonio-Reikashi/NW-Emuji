// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWAdditionalProbe.h"
#include "NW3DSEngine.h"
NSDictionary<NSString *,id> *NWAdditionalComponentsProbe(void){
    return @{ @"3DS": [NSString stringWithUTF8String:NW3DSCPUBackend()] };
}
