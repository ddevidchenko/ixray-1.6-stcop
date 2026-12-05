#pragma once

namespace Multiplayer
{
class IStalkerFiringCycle
{
public:
	virtual ~IStalkerFiringCycle() = default;
	[[nodiscard]] virtual bool IsEquipped() const = 0;
	// Firing reports the start of a cycle, independent of cartridge or burst completion.
	[[nodiscard]] virtual bool IsFiring() const = 0;
	[[nodiscard]] virtual bool BurstComplete() const = 0;
	virtual void RequestFire() = 0;
	virtual void CancelFire() = 0;

	void RearmBurst()
	{
		if (IsEquipped() && BurstComplete())
		{
			ClearCompletedBurst();
		}
	}

protected:
	virtual void ClearCompletedBurst() = 0;
};

enum class StalkerFireMode { Repeat, Once };

class StalkerFireAction
{
public:
	explicit StalkerFireAction(StalkerFireMode Mode) : Mode(Mode) {}

	void Begin(IStalkerFiringCycle& Cycle, bool Blocked)
	{
		FiringObserved = false;
		if (!Cycle.IsEquipped())
		{
			return;
		}
		if (Blocked)
		{
			Cycle.CancelFire();
		}
		else
		{
			Cycle.RequestFire();
		}
		ObserveStart(Cycle);
	}

	void Update(IStalkerFiringCycle& Cycle, bool Blocked)
	{
		if (!Cycle.IsEquipped())
		{
			return;
		}
		if (Blocked)
		{
			if (Mode == StalkerFireMode::Repeat || FiringObserved)
			{
				Cycle.CancelFire();
			}
			return;
		}
		if (FiringObserved)
		{
			return;
		}
		if (!Cycle.IsFiring())
		{
			Cycle.RequestFire();
		}
		ObserveStart(Cycle);
	}

	void End(IStalkerFiringCycle& Cycle)
	{
		if (Cycle.IsEquipped())
		{
			Cycle.CancelFire();
		}
	}

private:
	void ObserveStart(const IStalkerFiringCycle& Cycle)
	{
		// Dispatch can change equipment or report the start synchronously.
		FiringObserved = Mode == StalkerFireMode::Once && Cycle.IsEquipped() && Cycle.IsFiring();
	}

	StalkerFireMode Mode;
	bool FiringObserved = false;
};
}

