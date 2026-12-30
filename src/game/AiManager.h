#pragma once

#include "core/JsonFwd.h"
#include "game/EndlessDirector.h"
#include "game/FootballAi.h"
#include "scene/Component.h"

#include <memory>

namespace ge
{
	/**
	 * The AI's settings, on an object of their own (GameObject > AI Manager), so the Game Manager keeps
	 * the drill (slots, levels, lives, layout, ENDLESS) and this one keeps how the bots think:
	 *
	 *   Levels          how sharp the opponents are on each level (football::AiProfile)
	 *   Characters      a random character for every bot, for the run (F1-F4, E1-E4): which ones
	 *                   layouts use, each one's speed and reaction; the F4 waking up; the ENDLESS chaser;
	 *                   the presser who takes the player on one against one (PresserSettings)
	 *   Fake pass       how well the player's fake passes work (right mouse while charging, FakePassSettings)
	 *   Premier League data  on level 5, every bot with a real player's top speed or reaction time (LeagueSettings)
	 *   Tackles         the opponents' telegraphed tackles (football::TackleSettings)
	 *   Sneak and steal opponents creeping up behind a player who has not looked at them (SneakSettings)
	 *   Team-mates      cutting into space when the man marking them looks away (CutSettings)
	 *   AI director     every few rounds, the opponents made harder where the player is weakest (level 5, ENDLESS)
	 *   Marking         opponents braking in time to stop on their spot (MarkingSettings)
	 *   Listening       a marker hears his man's change of run a moment later (ListenSettings)
	 *   Crossing runs   two team-mates close together swap places through each other (CrossSettings)
	 *   Enemy team rules the opponents as a team: cover the free man, one attack at a time, swap marks (TeamRulesSettings)
	 *   Thinking        on the job system's threads or not
	 *
	 * The Game Manager is still the referee and runs the bots; it reads these settings every frame, so
	 * edits during Play take effect at once. One per scene is enough (the first one is used); without
	 * one, the AI runs on the defaults. Scenes saved before the split had these settings in the Game
	 * Manager: loading one moves them here (ScanPassGame::UpgradeLoadedScene).
	 */
	class AiManagerComponent final : public Component
	{
	public:
		const char* GetTypeName() const override { return "AI Manager"; }
		std::unique_ptr<Component> Clone() const override { return std::make_unique<AiManagerComponent>(*this); }

		void OnValidate() override;
		void Save(Json& out, const SerializationContext& context) const override;
		/** Also reads the AI settings of a Game Manager saved before the split (the same keys). */
		void Load(const Json& in, const SerializationContext& context) override;

		/** The settings used when the scene has no AI Manager. */
		static const AiManagerComponent& GetDefaults();

		/** The profile for a level, counting from 0 (the last one for anything above). */
		const football::AiProfile& GetProfile(int level) const { return Levels[level < 0 ? 0 : (level < 5 ? level : 4)]; }

		// Per level (Beginner .. Championship)
		football::AiProfile Levels[5] = { football::GetDefaultProfile(0), football::GetDefaultProfile(1),
			football::GetDefaultProfile(2), football::GetDefaultProfile(3), football::GetDefaultProfile(4) };
		// Each bot gets a random character for the run (football::FriendType 1-4, EnemyType 1-4); off: the
		// plain behaviour for everyone. A team-mate with his arms crossed (F4) is marked by a side trap (E1)
		// or a shadow (E3) whenever there is one, set close enough to steal a pass played to him.
		bool BotTypes = true;
		// The bots are solid to each other: they go round anyone in the way and are pushed apart if they
		// still meet; a team-mate shielding (F1) stands his ground. Off: they walk through each other.
		bool SolidBots = true;
		// Per character (index = football::FriendType / EnemyType; plain is 0): spawn, speed, reaction.
		football::CharacterSettings Friends[football::kFriendTypeCount];
		football::CharacterSettings Enemies[football::kRolledEnemyTypeCount];
		// E2 (lane, slow): how far in front of his man he blocks the lane, cm along it towards the passer.
		// 0: the layout's (2 m, or 7.5 m if he is the one loose marker of the layout).
		float LaneBlockerDistance = 200.f;
		football::ArmsCrossedSettings ArmsCrossed;
		football::ChaserSettings Chaser;
		football::PresserSettings Presser;
		football::FakePassSettings FakePasses;
		football::LeagueSettings League;
		/** A character's settings (the chaser's and the presser's reactions come from their own settings). */
		football::CharacterSettings GetCharacter(bool opponent, int type) const;
		/** What a character does, in a sentence or two (for the inspector). */
		static const char* GetDescription(bool opponent, int type);
		AiManagerComponent();
		football::TackleSettings Tackles;
		football::SneakSettings Sneak;
		football::CutSettings Cuts;
		football::MarkingSettings Marking;
		football::ListenSettings Listen;
		football::CrossSettings Cross;
		football::EndlessDirectorSettings Director;
		football::TeamRulesSettings TeamRules;
		bool ThinkInParallel = true;		// the bots think on the job system's threads
	};
}
