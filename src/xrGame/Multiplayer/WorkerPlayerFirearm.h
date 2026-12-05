#pragma once

#include "FixedTickPlayerActions.h"
#include "FixedTickPlayerInput.h"
#include "WorkerMagazineFirearm.h"

namespace Multiplayer::Coop
{
// One firearm lane per live survivor input binding, on the serialized map owner.
class WorkerPlayerFirearm
{
public:
	WorkerPlayerFirearm(const AuthoritativeMap& Authority, Ipc::MapActor Actor, u32 Epoch, u32 ActionLifetime) noexcept
		: Authority(Authority), Shooter(Actor.Body), ConnectionEpoch(Epoch), Input(Authority, Actor, Epoch),
		  Actions(Authority, Actor, Epoch, ActionLifetime) {}

	[[nodiscard]] u32 Epoch() const noexcept { return ConnectionEpoch; }
	[[nodiscard]] bool StageInput(const Ipc::MapGameplayInput& Command) noexcept { return Input.Stage(Command); }
	[[nodiscard]] ActionReceipt StageAction(const PlayerActionInput& Action) noexcept { return Actions.Stage(Action); }

	[[nodiscard]] std::optional<ActionResultSubmission> PeekSubmission(u32 Epoch) const noexcept
	{
		return Epoch == ConnectionEpoch ? Actions.PeekSubmission() : std::nullopt;
	}

	[[nodiscard]] bool ConfirmSubmission(const ActionResultSubmission& Receipt) noexcept
	{
		return Actions.ConfirmSubmission(Receipt);
	}

	[[nodiscard]] std::optional<WorkerFirearmBinding> WeaponBinding() const noexcept
	{
		return Weapon ? std::optional{Weapon->GetBinding()} : std::nullopt;
	}

	void ForgetWeapon() noexcept { Weapon.reset(); }

	[[nodiscard]] bool BindWeapon(WorkerFirearmBinding Binding, IWorkerFirearmExecutor& Backend) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::PoseHistory || !Binding.IsBound() || Binding.Shooter != Shooter)
		{
			return false;
		}
		if (!Weapon)
		{
			Weapon.emplace(Authority, Binding, Backend);
		}
		return Weapon->GetBinding() == Binding;
	}

	[[nodiscard]] bool CapturePose(WorkerFirearmPose Pose) noexcept
	{
		return Weapon && Weapon->CapturePose(Pose);
	}

	// The native owner resolves the exact live weapon again before calling this phase.
	void RunWeapons(std::optional<WorkerFirearmBinding> Current) noexcept
	{
		const auto Phase = Authority.ActiveTickPhase();
		if (!Phase || Phase->Phase != TickPhase::Weapons || Phase->Tick == LastWeaponsTick)
		{
			return;
		}
		LastWeaponsTick = Phase->Tick;

		const auto Command = Input.Select();
		const bool Held = Command && (Command->Input.Command.HeldButtons & static_cast<u16>(HeldButton::Fire));
		const auto Advance = [&](std::optional<u32> Press) -> ActionDecision {
			const auto Unavailable = RejectMagazineFire(WorkerMagazineFireError::Unavailable);
			if (!Current || !Weapon || *Current != Weapon->GetBinding())
			{
				return Unavailable;
			}
			return Weapon->Execute({Phase->Tick, *Current, Held, Press}).value_or(Unavailable);
		};

		bool PressAttempted = false;
		(void)Actions.RunNext([&](u64, const InputAction& Action) {
			if (Action.Kind != InputActionKind::FirePress)
			{
				return RejectMagazineFire(WorkerMagazineFireError::Unsupported);
			}
			PressAttempted = true;
			return Advance(Action.Id);
		});
		if (!PressAttempted)
		{
			(void)Advance({});
		}
	}

private:
	const AuthoritativeMap& Authority;
	EntityRef Shooter;
	u32 ConnectionEpoch;
	FixedTickPlayerInput Input;
	FixedTickPlayerActions Actions;
	std::optional<WorkerFirearmExecution> Weapon;
	u64 LastWeaponsTick = 0;
};
}

