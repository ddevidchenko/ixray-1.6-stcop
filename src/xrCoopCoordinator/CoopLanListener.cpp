#include "CoopLanListener.h"

namespace Multiplayer::Coop
{
bool LanListener::Open(const SteamNetworkingIPAddr&) noexcept { return false; }
bool LanListener::Poll() noexcept { return false; }
void LanListener::Close() noexcept {}
std::optional<SteamNetworkingIPAddr> LanListener::Address() const noexcept { return {}; }
}
