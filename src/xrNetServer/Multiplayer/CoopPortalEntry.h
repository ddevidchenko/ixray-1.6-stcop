#pragma once

#include "CoopConfigName.h"

#include <optional>
#include <utility>

namespace Multiplayer::Coop
{
inline constexpr char PortalNameCharset[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";

using PortalName = ConfigName<PortalNameCharset>;

struct PortalContact
{
	bool Overlapping = false;
	std::optional<PortalName> Portal;
};

// A fresh body must first be observed outside a portal, including after an arrival.
class PortalEntryTracker
{
public:
	void Observe(bool Alive, const PortalContact& Contact) noexcept
	{
		if (!Alive || !Contact.Overlapping)
		{
			Armed = Alive;
			Pending.reset();
		}
		else if (std::exchange(Armed, false))
		{
			Pending = Contact.Portal;
		}
		else if (Pending != Contact.Portal)
		{
			Pending.reset();
		}
	}

	[[nodiscard]] std::optional<PortalName> Take() noexcept { return std::exchange(Pending, std::nullopt); }

private:
	bool Armed = false;
	std::optional<PortalName> Pending;
};
}
