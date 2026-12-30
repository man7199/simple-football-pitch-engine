#include "game/Upgrades.h"

#include "core/Json.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace ge::football
{
	namespace
	{
		// id, name, what it does, sign, unit, group, one step, at most, highest step
		const UpgradeInfo kUpgrades[kUpgradeCount] = {
			{ "passPower", "Passing power", "Your passes travel faster.", "+", "%", UpgradeGroup::Kick, 3.f, 5, 50.f },
			{ "passCurve", "Curved pass", "Your passes bend a little, away from opponents and towards your team-mate.", "+", " deg", UpgradeGroup::Kick, 1.5f, 5, 15.f },
			{ "kickCharge", "Quick foot", "Holding the left mouse button gets you to full power sooner.", "-", "%", UpgradeGroup::Kick, 4.f, 5, 18.f },
			{ "runSpeed", "Faster run", "You run faster.", "+", "%", UpgradeGroup::Move, 2.f, 5, 50.f },
			{ "dashSpeed", "Faster dash", "Your dash is faster.", "+", "%", UpgradeGroup::Dash, 3.f, 5, 50.f },
			{ "dashTime", "Longer dash", "Your dash lasts longer.", "+", " s", UpgradeGroup::Dash, 0.03f, 5, 1.f },
			{ "view", "Wider view", "You see more to the left and right.", "+", " deg", UpgradeGroup::Look, 2.f, 5, 15.f },
			{ "scanSpeed", "Faster scan", "Q and E turn your head faster.", "+", "%", UpgradeGroup::Look, 6.f, 5, 100.f },
			{ "scanView", "Wider scan", "You see more to the left and right while you hold Q or E.", "+", " deg", UpgradeGroup::Look, 3.f, 5, 15.f },
			{ "scanAngle", "Further scan", "Q and E turn your head further round.", "+", " deg", UpgradeGroup::Look, 3.f, 5, 30.f },
			{ "teamSpeed", "Faster team-mates", "Your team-mates run faster.", "+", "%", UpgradeGroup::Team, 3.f, 5, 50.f },
			{ "enemySpeed", "Slower opponents", "Opponents run slower.", "-", "%", UpgradeGroup::Opponents, 2.f, 5, 18.f },
			{ "enemyReaction", "Late opponents", "Opponents notice everything a little later.", "+", " s", UpgradeGroup::Opponents, 0.01f, 5, 0.5f },
			{ "time", "More time", "You have more time on the ball.", "+", "%", UpgradeGroup::Clock, 3.f, 5, 100.f },
		};
	}

	const UpgradeInfo& GetUpgradeInfo(Upgrade upgrade)
	{
		return kUpgrades[std::clamp((int)upgrade, 0, kUpgradeCount - 1)];
	}

	std::string DescribeAmount(Upgrade upgrade, float amount)
	{
		const UpgradeInfo& info = GetUpgradeInfo(upgrade);
		char text[32];
		std::snprintf(text, sizeof(text), "%s%.3g%s", info.Sign, amount, info.Unit);
		return text;
	}

	// ---------------------------------------------------------------------------------------------
	// Settings
	// ---------------------------------------------------------------------------------------------

	UpgradeSettings::UpgradeSettings()
	{
		for (int i = 0; i < kUpgradeCount; ++i)
		{
			Items[(size_t)i].Step = kUpgrades[i].Step;
			Items[(size_t)i].Most = kUpgrades[i].Most;
		}
	}

	void UpgradeSettings::Validate()
	{
		EveryPasses = std::clamp(EveryPasses, 1, 9999);
		Cards = std::clamp(Cards, 1, 5);
		FromLevel = std::clamp(FromLevel, 1, 5);
		for (int i = 0; i < kUpgradeCount; ++i)
		{
			Item& item = Items[(size_t)i];
			item.Step = std::clamp(item.Step, 0.f, kUpgrades[i].HighestStep);
			item.Most = std::clamp(item.Most, 0, 99);
		}
	}

	void UpgradeSettings::Save(Json& out) const
	{
		out["enabled"] = Enabled;
		out["everyPasses"] = EveryPasses;
		out["cards"] = Cards;
		out["fromLevel"] = FromLevel;
		out["startGame"] = InStartGame;
		out["freePlay"] = InFreePlay;
		out["endless"] = InEndless;
		Json items = Json::object();
		for (int i = 0; i < kUpgradeCount; ++i)
		{
			Json item = Json::object();
			item["on"] = Items[(size_t)i].On;
			item["step"] = Items[(size_t)i].Step;
			item["most"] = Items[(size_t)i].Most;
			items[kUpgrades[i].Id] = std::move(item);
		}
		out["items"] = std::move(items);
	}

	void UpgradeSettings::Load(const Json& in)
	{
		ReadField(in, "enabled", Enabled);
		ReadField(in, "everyPasses", EveryPasses);
		ReadField(in, "cards", Cards);
		ReadField(in, "fromLevel", FromLevel);
		ReadField(in, "startGame", InStartGame);
		ReadField(in, "freePlay", InFreePlay);
		ReadField(in, "endless", InEndless);
		const Json& items = JsonGet(in, "items");
		for (int i = 0; i < kUpgradeCount; ++i)
		{
			const Json& item = JsonGet(items, kUpgrades[i].Id);	// one added since the file was saved: none (the defaults)
			ReadField(item, "on", Items[(size_t)i].On);
			ReadField(item, "step", Items[(size_t)i].Step);
			ReadField(item, "most", Items[(size_t)i].Most);
		}
		Validate();
	}

	// ---------------------------------------------------------------------------------------------
	// A run
	// ---------------------------------------------------------------------------------------------

	void RunUpgrades::Reset()
	{
		m_Levels.fill(0);
		m_Cards.clear();
		m_Passes = 0;
	}

	bool RunUpgrades::CountPass(const UpgradeSettings& settings)
	{
		++m_Passes;
		if (m_Passes < settings.EveryPasses)
		{
			return false;
		}
		m_Passes = 0;
		return true;
	}

	int RunUpgrades::GetPassesLeft(const UpgradeSettings& settings) const
	{
		return std::max(settings.EveryPasses - m_Passes, 1);
	}

	bool RunUpgrades::CanDraw(Upgrade upgrade, const UpgradeSettings& settings) const
	{
		const UpgradeSettings::Item& item = settings.Get(upgrade);
		return item.On && item.Step > 0.f && GetLevel(upgrade) < item.Most;
	}

	void RunUpgrades::Deal(const UpgradeSettings& settings, const std::array<bool, kUpgradeCount>& usable, std::mt19937& random)
	{
		std::vector<Upgrade> pool;
		for (int i = 0; i < kUpgradeCount; ++i)
		{
			if (usable[(size_t)i] && CanDraw((Upgrade)i, settings))
			{
				pool.push_back((Upgrade)i);
			}
		}
		// Shuffled, and the first few of it.
		for (size_t i = pool.size(); i > 1; --i)
		{
			std::swap(pool[i - 1], pool[std::uniform_int_distribution<size_t>(0, i - 1)(random)]);
		}
		pool.resize(std::min(pool.size(), (size_t)std::max(settings.Cards, 1)));
		m_Cards = std::move(pool);
	}

	void RunUpgrades::Take(int card)
	{
		if (card >= 0 && card < (int)m_Cards.size())
		{
			++m_Levels[(size_t)m_Cards[(size_t)card]];
		}
		m_Cards.clear();
	}

	float RunUpgrades::GetAmount(Upgrade upgrade, const UpgradeSettings& settings) const
	{
		return (float)GetLevel(upgrade) * settings.Get(upgrade).Step;
	}

	float RunUpgrades::GetFactor(Upgrade upgrade, const UpgradeSettings& settings) const
	{
		const float share = GetAmount(upgrade, settings) / 100.f;
		return GetUpgradeInfo(upgrade).Sign[0] == '-' ? std::max(1.f - share, 0.1f) : 1.f + share;
	}
}
