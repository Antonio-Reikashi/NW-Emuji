/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "native/net/net.h"

static NcNetConfig g_cfg;

bool nc_net_option(const char *arg) { return false; }
NcNetMode nc_net_mode(void) { return NC_NET_OFF; }
const NcNetConfig *nc_net_config(void) { return &g_cfg; }
void nc_net_start(void) {}
void nc_net_stop(void) {}
bool nc_net_link(void) { return false; }
void nc_net_send(const uint8_t *frame, size_t len) {}
void nc_net_set_mac(const uint8_t mac[6]) {}
bool nc_net_mac(uint8_t mac[6]) { return false; }
size_t nc_net_recv(uint8_t *buf, size_t cap) { return 0; }
size_t nc_net_peek(void) { return 0; }
void nc_net_wait_rx(uint64_t timeout_ns) {}
void nc_net_twin(uint32_t ip) {}
bool nc_net_take_twin(char *addr, size_t len) { return false; }
void nc_net_conflict(uint32_t ip) {}
bool nc_net_take_conflict(char *addr, size_t len) { return false; }
void nc_net_internet(bool on) {}
void nc_net_deliver(const uint8_t *frame, size_t len) {}
