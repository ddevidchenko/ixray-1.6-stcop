#pragma once

#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace Multiplayer::Coop
{
class PortalName
{
public:
	static constexpr std::size_t Capacity = 64;

	[[nodiscard]] static std::optional<PortalName> Parse(xr_string_view Name) noexcept
	{
		if (Name.empty() || Name.size() >= Capacity ||
			Name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != Name.npos)
		{
			return {};
		}
		PortalName Portal;
		std::ranges::copy(Name, Portal.Bytes.begin());
		return Portal;
	}

	[[nodiscard]] xr_string_view View() const noexcept { return Bytes.data(); }
	bool operator==(const PortalName&) const = default;

private:
	xr_array<char, Capacity> Bytes{};
};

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
