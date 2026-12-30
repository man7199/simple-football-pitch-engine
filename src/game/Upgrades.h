#pragma once

#include "core/JsonFwd.h"

#include <array>
#include <random>
#include <string>
#include <vector>

namespace ge::football
{
	/** What the player can get better at during a run. Saved by UpgradeInfo::Id, so the order may change. */
	enum class Upgrade
	{
		PassPower,
		PassCurve,
		KickCharge,
		RunSpeed,
		DashSpeed,
		DashTime,
		WiderView,
		ScanSpeed,
		ScanView,
		ScanAngle,
		TeamSpeed,
		EnemySpeed,
		EnemyReaction,
		MoreTime,
		Count
	};
	inline constexpr int kUpgradeCount = (int)Upgrade::Count;

	/** What it is about: the colour of its card, as in HOW TO PLAY (a kick is orange, moving green, ...). */
	enum class UpgradeGroup
	{
		Kick,
		Move,
		Dash,
		Look,
		Team,
		Opponents,
		Clock
	};

	struct UpgradeInfo
	{
		const char* Id;			// in scene files
		const char* Name;		// on its card
		const char* Text;		// ... and what it does
		const char* Sign;		// "+" or "-": less can be better (slower opponents)
		const char* Unit;		// "%", " deg", " s"
		UpgradeGroup Group;
		float Step;				// the defaults (UpgradeSettings::Item)
		int Most;
		float HighestStep;		// what the inspector allows
	};
	const UpgradeInfo& GetUpgradeInfo(Upgrade upgrade);

	/** An amount of it as the card shows it: "+3%", "-2%", "+0.03 s". */
	std::string DescribeAmount(Upgrade upgrade, float amount);

	/**
	 * Upgrades (Game Manager > Upgrades): every EveryPasses passes completed the player picks one of a few
	 * cards drawn at random, a small step at something, for the rest of the run. The steps are small on
	 * purpose: one alone should hardly change the game. The other side of it is the AI director
	 * (EndlessDirector), which makes the opponents harder at about the same pace.
	 */
	struct UpgradeSettings
	{
		bool Enabled = true;
		int EveryPasses = 10;
		int Cards = 3;
		int FromLevel = 5;			// START GAME and FREE PLAY: passes count from this level on (1: from the start)
		bool InStartGame = true;
		bool InFreePlay = true;
		bool InEndless = true;

		struct Item
		{
			bool On = true;			// can be drawn
			float Step = 0.f;		// what one card gives, in its unit
			int Most = 5;			// how often it can be picked in a run
		};
		std::array<Item, kUpgradeCount> Items;

		UpgradeSettings();
		const Item& Get(Upgrade upgrade) const { return Items[(size_t)upgrade]; }
		void Validate();
		void Save(Json& out) const;
		void Load(const Json& in);
	};

	/** What the player has picked in this run, and the cards on the table. */
	class RunUpgrades
	{
	public:
		/** A new run: nothing picked, no cards, the count from 0. */
		void Reset();

		/** A pass was completed. True: time to choose (and the count starts again). */
		bool CountPass(const UpgradeSettings& settings);
		/** Passes to complete until the next choice. */
		int GetPassesLeft(const UpgradeSettings& settings) const;

		/** Can it be drawn: on, and not picked as often as it can be? */
		bool CanDraw(Upgrade upgrade, const UpgradeSettings& settings) const;
		/** Lays out up to UpgradeSettings::Cards different ones of those that can be drawn and are usable now. */
		void Deal(const UpgradeSettings& settings, const std::array<bool, kUpgradeCount>& usable, std::mt19937& random);
		/** The cards on the table; empty: nothing to choose. */
		const std::vector<Upgrade>& GetCards() const { return m_Cards; }
		/** The player takes that card (0: the first); the others go. */
		void Take(int card);

		/** How often he has picked it. */
		int GetLevel(Upgrade upgrade) const { return m_Levels[(size_t)upgrade]; }
		void SetLevel(Upgrade upgrade, int level) { m_Levels[(size_t)upgrade] = level > 0 ? level : 0; }

		/** What he has of it, in its unit: the steps he took times the size of one. */
		float GetAmount(Upgrade upgrade, const UpgradeSettings& settings) const;
		/** The same as a factor, for the ones in percent: +3% is 1.03, -2% is 0.98. */
		float GetFactor(Upgrade upgrade, const UpgradeSettings& settings) const;

	private:
		std::array<int, kUpgradeCount> m_Levels = {};
		std::vector<Upgrade> m_Cards;
		int m_Passes = 0;			// completed since the last choice
	};
}
