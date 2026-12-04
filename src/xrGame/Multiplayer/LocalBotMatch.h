#pragma once

#include "../../xrCore/ScalarTypes.h"
#include "../../xrCore/_stl_extensions_nonalloc.h"

#include <algorithm>
#include <charconv>
#include <optional>
#include <string>

namespace Multiplayer::LocalBotMatch
{
enum class Error
{
	None,
	Navigation,
	NoStalker,
	ServerStart,
	Timeout,
	JoinFailed,
	ServerExited
};
enum class Action
{
	None,
	Join,
	Stop,
	Fail
};
struct Decision
{
	Action Next = Action::None;
	Error Failure = Error::None;
};

inline constexpr xr_string_view ReadyRecord = "Local bot match ready: port=";
inline constexpr xr_string_view MissingStalkerRecord = "Local bot match failed: no stalker spawn";

inline bool MapToken(xr_string_view Token, std::size_t Limit)
{
	if (Token.empty() || Token.size() > Limit || Token == "." || Token == "..")
	{
		return false;
	}
	return std::all_of(Token.begin(), Token.end(), [](char Ch)
					   { return (Ch >= 'a' && Ch <= 'z') || (Ch >= 'A' && Ch <= 'Z') || (Ch >= '0' && Ch <= '9') ||
								Ch == '_' || Ch == '-' || Ch == '.'; });
}

inline std::optional<std::string> ServerCommand(xr_string_view Map, xr_string_view Version)
{
	if (!MapToken(Map, 63) || !MapToken(Version, 23))
	{
		return {};
	}
	std::string Command = "server(";
	Command.append(Map).append("/deathmatch/ver=").append(Version);
	Command += "/maxplayers=32/public=0/bind=loopback/portsv=0/bots=1) client(127.0.0.1/name=LocalBotServer)";
	return Command;
}

inline std::string ClientOptions(u16 Port, xr_string_view Player)
{
	std::string Options = "127.0.0.1/port=" + std::to_string(Port);
	if (!Player.empty() && Player.size() < 64 && std::none_of(Player.begin(), Player.end(), [](unsigned char Ch)
															  { return Ch < 32 || Ch == '/' || Ch == ')' || Ch == '(' || Ch == '"'; }))
	{
		Options.append("/name=").append(Player);
	}
	return Options;
}

inline bool MatchesClient(xr_string_view Options, u16 Port)
{
	constexpr xr_string_view Prefix = "127.0.0.1/port=";
	if (!Port || !Options.starts_with(Prefix))
	{
		return false;
	}
	Options.remove_prefix(Prefix.size());
	const auto PortText = Options.substr(0, Options.find('/'));
	u16 Value = 0;
	const auto Result = std::from_chars(PortText.data(), PortText.data() + PortText.size(), Value);
	return Result.ec == std::errc{} && Result.ptr == PortText.data() + PortText.size() && Value == Port;
}

class Output
{
	std::string Line;
	u16 ReadyPort = 0;
	Error Rejection = Error::None;
	bool Discard = false;

	void ReadLine(xr_string_view Value)
	{
		if (Value.ends_with('\r'))
		{
			Value.remove_suffix(1);
		}
		if (Value.starts_with("W1 navigation: status=failed "))
		{
			Rejection = Error::Navigation;
		}
		else if (Value == MissingStalkerRecord)
		{
			Rejection = Error::NoStalker;
		}
		else if (Value == "Failed to start server." && Rejection == Error::None)
		{
			Rejection = Error::ServerStart;
		}
		else if (!ReadyPort && Value.starts_with(ReadyRecord))
		{
			Value.remove_prefix(ReadyRecord.size());
			u16 Candidate = 0;
			const auto Result = std::from_chars(Value.data(), Value.data() + Value.size(), Candidate);
			if (Result.ec == std::errc{} && Result.ptr == Value.data() + Value.size())
			{
				ReadyPort = Candidate;
			}
		}
	}

public:
	void Add(xr_string_view Data)
	{
		for (char Ch : Data)
		{
			if (Ch == '\n')
			{
				if (!Discard)
				{
					ReadLine(Line);
				}
				Line.clear();
				Discard = false;
			}
			else if (Line.size() == 512)
			{
				Discard = true;
			}
			else
			{
				Line += Ch;
			}
		}
	}

	u16 Port() const { return ReadyPort; }
	Error Failure() const { return Rejection; }
};

class Session
{
	enum class Phase
	{
		Idle,
		Preparing,
		Joining,
		Playing,
		Rejected
	};
	Phase State = Phase::Idle;
	u64 Began = 0;
	static constexpr u64 Timeout = 120000;

	Decision End(Action Next, Error Failure = Error::None)
	{
		State = Phase::Idle;
		return {Next, Failure};
	}

public:
	void Begin(u64 Now)
	{
		State = Phase::Preparing;
		Began = Now;
	}

	bool Preparing() const { return State == Phase::Preparing; }
	bool Starting() const { return State == Phase::Preparing || State == Phase::Joining; }

	void JoinFinished(bool Success)
	{
		if (State == Phase::Joining)
		{
			State = Success ? Phase::Playing : Phase::Rejected;
		}
	}

	Decision Poll(u64 Now, bool Running, const Output& Log, bool OwnsLevel)
	{
		if (State == Phase::Idle)
		{
			return {};
		}
		if (Preparing() && Log.Failure() != Error::None)
		{
			return End(Action::Fail, Log.Failure());
		}
		if (State == Phase::Rejected)
		{
			return End(Action::Fail, Error::JoinFailed);
		}
		if (!Running)
		{
			return End(Action::Fail, Error::ServerExited);
		}
		if (State == Phase::Playing)
		{
			return OwnsLevel ? Decision{} : End(Action::Stop);
		}
		if (Preparing() && Log.Port())
		{
			State = Phase::Joining;
			Began = Now;
			return {Action::Join};
		}
		if (Now - Began >= Timeout)
		{
			return End(Action::Fail, Preparing() ? Error::Timeout : Error::JoinFailed);
		}
		return {};
	}
};
} // namespace Multiplayer::LocalBotMatch

