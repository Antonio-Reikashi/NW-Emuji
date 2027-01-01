// Released under the BSD license - see LICENSE in the root for more details.

#include "xenia/net/live_directory.h"
#include "xenia/net/live_presence.h"
#include "xenia/net/xnet.h"

#include <algorithm>
#include <cstring>
#include <random>

namespace xe::net {

void Random(std::span<uint8_t> bytes) {
  std::random_device source;
  while (!bytes.empty()) {
    auto word = source();
    const auto count = std::min(bytes.size(), sizeof(word));
    std::memcpy(bytes.data(), &word, count);
    bytes = bytes.subspan(count);
  }
}

StartupParams NormalizeStartupParams(std::span<const uint8_t> params) {
  StartupParams out{kStartupParamsSize, 0, 8, 32, 16, 16, 8, 32, 64, 2, 3, 8, 2};
  if (params.size() >= out.size() &&
      (params.front() == out.size() || params.front() == 0x4C)) {
    out[1] = params[1] & 0xF6;
    for (size_t i = 2; i < out.size(); ++i) {
      if (params[i]) {
        const uint8_t limit = i < 4 ? 232 : i < 6 ? 63 : 255;
        out[i] = std::min(params[i], limit);
      }
    }
  }
  return out;
}

void XNet::CreateSystemLinkKey(KeyId& id, Key& key, bool cross_platform) {
  Random(id);
  Random(key);
  id.front() = secure::SystemLinkKeyType(cross_platform) | (id.front() & 15);
}

void XNet::CreateOnlineKey(KeyId& id, Key& key) {
  Random(id);
  Random(key);
  id.front() = secure::kOnlinePeerKeyType | (id.front() & 15);
}

bool XNet::online() const { return false; }
bool XNet::SetOnline(bool) { return false; }
bool XNet::cross_platform() const { return false; }
uint64_t XNet::MachineId(const secure::Address&) { return 0; }
uint32_t XNet::RegisterKey(const KeyId&, const Key&) { return kWsaNetworkDown; }
uint32_t XNet::UnregisterKey(const KeyId&) { return kWsaNetworkDown; }
uint32_t XNet::ReplaceKey(const KeyId&, const KeyId&, const Key&) {
  return kWsaNetworkDown;
}
uint32_t XNet::ReplaceKey(const KeyId&, const KeyId&) { return kWsaNetworkDown; }
uint32_t XNet::Map(const secure::Address&, const KeyId&, uint32_t&) {
  return kWsaNetworkDown;
}
uint32_t XNet::Reverse(uint32_t, secure::Address&, KeyId&) const {
  return kWsaNetworkDown;
}
uint32_t XNet::Unmap(uint32_t) { return kWsaNetworkDown; }
uint32_t XNet::Connect(uint32_t) { return kWsaNetworkDown; }
uint32_t XNet::ConnectStatus(uint32_t) const { return kConnectStatusLost; }
uint32_t XNet::QosListen(const KeyId&, uint32_t, std::span<const uint8_t>) {
  return kWsaNetworkDown;
}
void XNet::QosLookup(uint32_t, std::vector<QosTarget> targets,
                     std::function<void(size_t, const QosResult&)> done) {
  for (size_t i = 0; i < targets.size(); ++i) {
    done(i, {});
  }
}
void XNet::CancelQos(uint32_t) {}
uint32_t XNet::SetSystemLinkPort(uint16_t) { return kWsaNetworkDown; }
uint16_t XNet::system_link_port() const { return 0; }
std::optional<uint16_t> XNet::ResolveSystemLinkPort(uint16_t) {
  return std::nullopt;
}
uint32_t XNet::BroadcastVersionStatus(bool) { return 0; }
uint32_t XNet::SendFrame(std::span<const uint8_t>) { return kWsaNetworkDown; }
void XNet::Reset() {}

uint32_t LiveDirectory::Advertise(const KeyId&, std::span<const uint8_t>,
                                  std::optional<secure::SessionSlots>,
                                  secure::ListingAttributes) {
  return kWsaNetworkDown;
}
void LiveDirectory::Withdraw(const KeyId&) {}
void LiveDirectory::Search(std::function<void(Descriptions)> done) { done({}); }

namespace presence {
std::vector<uint8_t> SealSessionInfo(const secure::RegistrationKeys&,
                                     std::span<const uint8_t>) {
  return {};
}
std::optional<std::vector<uint8_t>> OpenSessionInfo(
    const secure::RegistrationKeys&, std::span<const uint8_t>) {
  return std::nullopt;
}
}
}
