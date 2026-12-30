#include "game/AiManager.h"

#include "core/Json.h"

#include <algorithm>

namespace ge
{
	AiManagerComponent::AiManagerComponent()
	{
		for (int type = 0; type < football::kFriendTypeCount; ++type)
		{
			Friends[type] = football::GetDefaultCharacter(false, type);
		}
		for (int type = 0; type < football::kRolledEnemyTypeCount; ++type)
		{
			Enemies[type] = football::GetDefaultCharacter(true, type);
		}
	}

	football::CharacterSettings AiManagerComponent::GetCharacter(bool opponent, int type) const
	{
		if (opponent)
		{
			if (type == (int)football::EnemyType::Chaser)
			{
				football::CharacterSettings chaser;
				chaser.ReactionScale = Chaser.ReactionScale;
				return chaser;	// its speed is its own (ChaserSettings::Speed), set by its tree
			}
			if (type == (int)football::EnemyType::Presser)
			{
				football::CharacterSettings presser;
				presser.ReactionScale = Presser.ReactionScale;
				presser.ReactionMin = Presser.ReactionMin;
				return presser;	// the same: PresserSettings::Speed
			}
			return Enemies[type >= 0 && type < football::kRolledEnemyTypeCount ? type : 0];
		}
		return Friends[type >= 0 && type < football::kFriendTypeCount ? type : 0];
	}

	const char* AiManagerComponent::GetDescription(bool opponent, int type)
	{
		if (!opponent)
		{
			switch ((football::FriendType)type)
			{
			case football::FriendType::Shield: return "With a defender right behind him, he puts his arms out and holds him off with his body. Otherwise he gets open like a plain team-mate.";
			case football::FriendType::Darts: return "Never still: a new open spot every 1-2 s while he is marked closely, every 2-3 s otherwise.";
			case football::FriendType::Runs: return "Picks the most open direction and keeps running that way.";
			case football::FriendType::ArmsCrossed: return "Stands still with his arms crossed, in a bad spot: an E1 or E3 is set to steal a pass to him. After a while he wakes up (below): hands up, he runs into the emptiest space.";
			default: return "Gets open round his place in the layout: scores a ring of spots (open lane, space from opponents, not too far from his place) and moves to the best.";
			}
		}
		switch ((football::EnemyType)type)
		{
		case football::EnemyType::SideTrap: return "Stands a step to the side of his man, leaving the lane open, and jumps into it the moment the pass is played (quick reactions).";
		case football::EnemyType::LaneBlocker: return "Always on the lane between you and his man, but slow: he sees everything late.";
		case football::EnemyType::Shadow: return "Hides behind his man, out of the lane, and steps into it at once when you look at him.";
		case football::EnemyType::Sneak: return "Sneaks up behind you to steal the ball as soon as you stop looking at him: sooner, from further and faster than the others (Sneak and steal > E4).";
		case football::EnemyType::Chaser: return "ENDLESS only: comes from behind you and runs you down, then tackles (with the crouch) when he gets close while you have the ball. One at a time.";
		case football::EnemyType::Presser: return "START GAME and FREE PLAY, after a number of passes: when your team-mate passes back to you, his marker (or the opponent nearest to you) leaves his man and runs at you, looking back at that man to see where he is going and blocking the pass to there, faces up to you and tackles. The others change men to cover for him, and one of them marks two.";
		default: return "Marks his man: holds the passing lane from what he believes, reads your eyes, checks his shoulder, cuts out passes he sees, tackles and sneaks up like the rest.";
		}
	}

	const AiManagerComponent& AiManagerComponent::GetDefaults()
	{
		static const AiManagerComponent defaults;
		return defaults;
	}

	void AiManagerComponent::OnValidate()
	{
		for (football::AiProfile& profile : Levels)
		{
			profile.ReactionTime = std::clamp(profile.ReactionTime, 0.f, 2.f);
			profile.VisionHalfAngle = std::clamp(profile.VisionHalfAngle, 10.f, 180.f);
			profile.ShoulderCheckInterval = std::max(profile.ShoulderCheckInterval, 0.3f);
			profile.GlanceMin = std::clamp(profile.GlanceMin, 0.05f, 5.f);
			profile.GlanceMax = std::clamp(profile.GlanceMax, profile.GlanceMin, 5.f);
			profile.CatchUpFrom = std::clamp(profile.CatchUpFrom, 0.f, 5000.f);
			profile.CatchUpFull = std::clamp(profile.CatchUpFull, profile.CatchUpFrom, 5000.f);
			profile.SlowFrom = std::clamp(profile.SlowFrom, 0.f, 2000.f);
			profile.ReadTheEyes = std::clamp(profile.ReadTheEyes, 0.f, 1.f);
			profile.InterceptRange = std::max(profile.InterceptRange, 0.f);
			profile.GetOpenRadius = std::max(profile.GetOpenRadius, 0.f);
			profile.SneakAfter = std::max(profile.SneakAfter, 0.f);
			profile.ReactUnseenWithin = std::max(profile.ReactUnseenWithin, 0.f);
			profile.VisionRange = std::clamp(profile.VisionRange, 100.f, 50000.f);
			profile.HeadTurnRate = std::clamp(profile.HeadTurnRate, 30.f, 2000.f);
			profile.PredictManFor = std::clamp(profile.PredictManFor, 0.f, 5.f);
			profile.GlanceWhenUnsure = std::max(profile.GlanceWhenUnsure, 0.f);
			profile.CatchUpSprint = std::clamp(profile.CatchUpSprint, 0.f, 2.f);
		}

		for (football::CharacterSettings* team : { Friends, Enemies })
		{
			const int count = team == Friends ? football::kFriendTypeCount : football::kRolledEnemyTypeCount;
			for (int type = 0; type < count; ++type)
			{
				football::CharacterSettings& c = team[type];
				c.SpeedScale = std::clamp(c.SpeedScale, 0.1f, 4.f);
				c.ReactionScale = std::clamp(c.ReactionScale, 0.f, 5.f);
				c.ReactionMin = std::clamp(c.ReactionMin, 0.f, 2.f);
			}
		}
		football::ArmsCrossedSettings& f4 = ArmsCrossed;
		f4.WakeAfterMin = std::clamp(f4.WakeAfterMin, 0.f, 60.f);
		f4.WakeAfterMax = std::clamp(f4.WakeAfterMax, f4.WakeAfterMin, 60.f);
		f4.RunSpeedScale = std::clamp(f4.RunSpeedScale, 0.1f, 4.f);
		f4.LookAhead = std::clamp(f4.LookAhead, 50.f, 3000.f);
		f4.Repick = std::clamp(f4.Repick, 0.1f, 10.f);
		football::ChaserSettings& chaser = Chaser;
		chaser.AfterPasses = std::clamp(chaser.AfterPasses, 0, 9999);
		chaser.Chance = std::clamp(chaser.Chance, 0.f, 1.f);
		chaser.Speed = std::clamp(chaser.Speed, 0.f, 3000.f);
		chaser.SpawnDistanceMin = std::clamp(chaser.SpawnDistanceMin, 300.f, 20000.f);
		chaser.SpawnDistanceMax = std::clamp(chaser.SpawnDistanceMax, chaser.SpawnDistanceMin, 20000.f);
		chaser.RespawnDelayMin = std::clamp(chaser.RespawnDelayMin, 0.f, 120.f);
		chaser.RespawnDelayMax = std::clamp(chaser.RespawnDelayMax, chaser.RespawnDelayMin, 120.f);
		chaser.GiveUpDistance = std::max(chaser.GiveUpDistance, chaser.SpawnDistanceMax + 500.f);
		chaser.ReactionScale = std::clamp(chaser.ReactionScale, 0.f, 5.f);

		football::PresserSettings& p = Presser;
		p.AfterPasses = std::clamp(p.AfterPasses, 0, 9999);
		p.Chance = std::clamp(p.Chance, 0.f, 1.f);
		p.MarkerWithin = std::clamp(p.MarkerWithin, 0.f, 20000.f);
		p.Speed = std::clamp(p.Speed, 0.f, 3000.f);
		p.ReactionScale = std::clamp(p.ReactionScale, 0.f, 5.f);
		p.ReactionMin = std::clamp(p.ReactionMin, 0.f, 2.f);
		p.StandOff = std::clamp(p.StandOff, 80.f, 2000.f);
		p.TackleAfterMin = std::clamp(p.TackleAfterMin, 0.f, 60.f);
		p.TackleAfterMax = std::clamp(p.TackleAfterMax, p.TackleAfterMin, 60.f);
		p.FakeCrouch = std::clamp(p.FakeCrouch, 0.f, 1.f);
		p.FallsForFake = std::clamp(p.FallsForFake, 0.f, 1.f);
		p.BlockPass = std::clamp(p.BlockPass, 0.f, 1.f);
		p.LookBackEvery = std::clamp(p.LookBackEvery, 0.f, 60.f);
		p.WatchFor = std::clamp(p.WatchFor, 0.f, 5.f);
		p.PredictAhead = std::clamp(p.PredictAhead, 0.f, 5.f);
		p.ViewCone = std::clamp(p.ViewCone, 0.f, 360.f);
		p.ShiftSpeedScale = std::clamp(p.ShiftSpeedScale, 1.f, 4.f);
		p.LaneAngle = std::clamp(p.LaneAngle, 0.f, 180.f);
		p.LaneDistance = std::clamp(p.LaneDistance, 0.f, 10000.f);
		p.Lean = std::clamp(p.Lean, 0.5f, 1.f);
		p.LeanEvery = std::clamp(p.LeanEvery, 0.f, 10.f);
		football::FakePassSettings& fake = FakePasses;
		fake.Chance = std::clamp(fake.Chance, 0.f, 1.f);
		fake.AgainScale = std::clamp(fake.AgainScale, 0.f, 1.f);
		fake.FooledMin = std::clamp(fake.FooledMin, 0.f, 10.f);
		fake.FooledMax = std::clamp(fake.FooledMax, fake.FooledMin, 10.f);

		League.FromLevel = std::clamp(League.FromLevel, 1, 5);
		League.Spread = std::clamp(League.Spread, 0.f, 5.f);

		football::TackleSettings& t = Tackles;
		t.FromLevel = std::clamp(t.FromLevel, 1, 5);
		t.Chance = std::clamp(t.Chance, 0.f, 1.f);
		t.FakeChance = std::clamp(t.FakeChance, 0.f, 1.f);
		t.WindUp = std::max(t.WindUp, 0.3f);
		t.WindUpHardest = std::max(t.WindUpHardest, 0.3f);
		t.LungeTime = std::max(t.LungeTime, 0.05f);
		t.LungeDistance = std::max(t.LungeDistance, 0.f);
		t.Reach = std::max(t.Reach, 0.f);
		t.Recovery = std::max(t.Recovery, 0.f);
		t.Cooldown = std::max(t.Cooldown, 0.f);

		football::SneakSettings& s = Sneak;
		s.Range = std::max(s.Range, 0.f);
		s.LookedAtAngle = std::clamp(s.LookedAtAngle, 5.f, 180.f);
		s.SpeedScale = std::clamp(s.SpeedScale, 0.2f, 4.f);
		s.CommitDistance = std::max(s.CommitDistance, 0.f);
		s.PokeFrom = std::clamp(s.PokeFrom, 50.f, 1000.f);
		s.PokeTime = std::max(s.PokeTime, 0.05f);
		s.PokeDistance = std::max(s.PokeDistance, 0.f);
		s.Reach = std::max(s.Reach, 0.f);
		s.Recovery = std::max(s.Recovery, 0.f);
		s.FreezeTime = std::max(s.FreezeTime, 0.f);
		s.ChargeSpeedScale = std::clamp(s.ChargeSpeedScale, 0.1f, 5.f);
		s.ChargeTime = std::clamp(s.ChargeTime, 0.f, 30.f);
		s.Cooldown = std::max(s.Cooldown, 0.f);
		s.FootstepVolume = std::clamp(s.FootstepVolume, 0.f, 1.f);
		s.E4After = std::max(s.E4After, 0.f);
		s.E4RangeScale = std::clamp(s.E4RangeScale, 0.1f, 5.f);
		s.E4SpeedScale = std::clamp(s.E4SpeedScale, 0.2f, 4.f);
		s.E4CooldownScale = std::clamp(s.E4CooldownScale, 0.f, 4.f);

		football::TeamRulesSettings& team = TeamRules;
		team.FromLevel = std::clamp(team.FromLevel, 1, 99);
		LaneBlockerDistance = std::clamp(LaneBlockerDistance, 0.f, 3000.f);
		team.GapLean = std::clamp(team.GapLean, 0.f, 2000.f);
		team.GapLeanFalloff = std::clamp(team.GapLeanFalloff, 0.f, 2.f);
		team.SwapGain = std::max(team.SwapGain, 0.f);
		team.SwapEvery = std::clamp(team.SwapEvery, 0.05f, 10.f);
		team.SwitchWithin = std::clamp(team.SwitchWithin, 10.f, 5000.f);
		team.HoldUntilWithin = std::clamp(team.HoldUntilWithin, 10.f, 3000.f);

		football::ListenSettings& l = Listen;
		l.Delay = std::clamp(l.Delay, 0.f, 10.f);
		l.AngleError = std::clamp(l.AngleError, 0.f, 180.f);
		l.PositionError = std::clamp(l.PositionError, 0.f, 3000.f);
		l.GuessAhead = std::clamp(l.GuessAhead, 0.f, 5.f);
		l.RepeatEvery = std::clamp(l.RepeatEvery, 0.f, 10.f);
		l.RunSpeed = std::clamp(l.RunSpeed, 10.f, 2000.f);
		l.TurnAngle = std::clamp(l.TurnAngle, 5.f, 180.f);

		football::CrossSettings& x = Cross;
		x.Within = std::clamp(x.Within, 100.f, 5000.f);
		x.Chance = std::clamp(x.Chance, 0.f, 1.f);
		x.CheckEvery = std::clamp(x.CheckEvery, 0.05f, 30.f);
		x.RunTime = std::clamp(x.RunTime, 0.2f, 30.f);
		x.Cooldown = std::clamp(x.Cooldown, 0.f, 60.f);
		x.SpeedScale = std::clamp(x.SpeedScale, 0.2f, 4.f);
		x.PassApart = std::clamp(x.PassApart, 0.f, 1000.f);

		football::EndlessDirectorSettings& d = Director;
		d.FromLevel = std::clamp(d.FromLevel, 1, 5);
		d.LevelsPerBatch = std::clamp(d.LevelsPerBatch, 1, 100);
		d.MaxChanges = std::clamp(d.MaxChanges, 0, 5);
		d.MaxStepsPerChange = std::clamp(d.MaxStepsPerChange, 1, 5);
		d.Threads = std::clamp(d.Threads, 1, 16);
		d.TimeoutSeconds = std::clamp(d.TimeoutSeconds, 1.f, 300.f);
		d.MaxTokens = std::clamp(d.MaxTokens, 32, 1000);

		football::CutSettings& c = Cuts;
		c.MarkerWithin = std::max(c.MarkerWithin, 0.f);
		c.MinWatched = std::clamp(c.MinWatched, 0.f, 5.f);
		c.SpeedScale = std::clamp(c.SpeedScale, 0.2f, 4.f);
		c.AwayFromMarker = std::clamp(c.AwayFromMarker, 0.f, 5.f);
		c.MaxTime = std::clamp(c.MaxTime, 0.1f, 10.f);
		c.Cooldown = std::clamp(c.Cooldown, 0.f, 30.f);
		c.WaitAtSpotMin = std::clamp(c.WaitAtSpotMin, 0.f, 10.f);
		c.WaitAtSpotMax = std::clamp(c.WaitAtSpotMax, c.WaitAtSpotMin, 10.f);
	}

	void AiManagerComponent::Save(Json& out, const SerializationContext& /*context*/) const
	{
		// The same keys the Game Manager used before the split, so either can be read (Load).
		Json levels = Json::array();
		for (const football::AiProfile& profile : Levels)
		{
			Json level = Json::object();
			level["reactionTime"] = profile.ReactionTime;
			level["visionHalfAngle"] = profile.VisionHalfAngle;
			level["shoulderCheckInterval"] = profile.ShoulderCheckInterval;
			level["glanceMin"] = profile.GlanceMin;
			level["glanceMax"] = profile.GlanceMax;
			level["catchUpFrom"] = profile.CatchUpFrom;
			level["catchUpFull"] = profile.CatchUpFull;
			level["slowFrom"] = profile.SlowFrom;
			level["readTheEyes"] = profile.ReadTheEyes;
			level["interceptRange"] = profile.InterceptRange;
			level["getOpenRadius"] = profile.GetOpenRadius;
			level["sneakAfter"] = profile.SneakAfter;
			level["reactUnseenWithin"] = profile.ReactUnseenWithin;
			level["visionRange"] = profile.VisionRange;
			level["headTurnRate"] = profile.HeadTurnRate;
			level["predictManFor"] = profile.PredictManFor;
			level["glanceWhenUnsure"] = profile.GlanceWhenUnsure;
			level["catchUpSprint"] = profile.CatchUpSprint;
			levels.push_back(std::move(level));
		}
		out["aiLevels"] = std::move(levels);
		out["botTypes"] = BotTypes;
		out["solidBots"] = SolidBots;
		out["thinkInParallel"] = ThinkInParallel;

		Json tackles = Json::object();
		tackles["enabled"] = Tackles.Enabled;
		tackles["fromLevel"] = Tackles.FromLevel;
		Json byType = Json::array();
		for (const bool on : Tackles.ByType)
		{
			byType.push_back(Json(on));
		}
		tackles["byType"] = std::move(byType);
		tackles["chance"] = Tackles.Chance;
		tackles["fakeChance"] = Tackles.FakeChance;
		tackles["onReceiveDistance"] = Tackles.OnReceiveDistance;
		tackles["receiveWindow"] = Tackles.ReceiveWindow;
		tackles["closeDistance"] = Tackles.CloseDistance;
		tackles["windUp"] = Tackles.WindUp;
		tackles["windUpHardest"] = Tackles.WindUpHardest;
		tackles["lungeTime"] = Tackles.LungeTime;
		tackles["lungeDistance"] = Tackles.LungeDistance;
		tackles["reach"] = Tackles.Reach;
		tackles["recovery"] = Tackles.Recovery;
		tackles["cooldown"] = Tackles.Cooldown;
		tackles["needsToSee"] = Tackles.NeedsToSee;
		out["tackles"] = std::move(tackles);

		Json characters = Json::object();
		const auto saveTeam = [](const football::CharacterSettings* team, int count)
		{
			Json list = Json::array();
			for (int type = 0; type < count; ++type)
			{
				Json c = Json::object();
				c["spawn"] = team[type].Spawn;
				c["speedScale"] = team[type].SpeedScale;
				c["reactionScale"] = team[type].ReactionScale;
				c["reactionMin"] = team[type].ReactionMin;
				list.push_back(std::move(c));
			}
			return list;
		};
		characters["friends"] = saveTeam(Friends, football::kFriendTypeCount);
		characters["enemies"] = saveTeam(Enemies, football::kRolledEnemyTypeCount);
		Json f4 = Json::object();
		f4["wakesUp"] = ArmsCrossed.WakesUp;
		f4["wakeAfterMin"] = ArmsCrossed.WakeAfterMin;
		f4["wakeAfterMax"] = ArmsCrossed.WakeAfterMax;
		f4["runSpeedScale"] = ArmsCrossed.RunSpeedScale;
		f4["lookAhead"] = ArmsCrossed.LookAhead;
		f4["repick"] = ArmsCrossed.Repick;
		characters["f4"] = std::move(f4);
		Json chaser = Json::object();
		chaser["spawn"] = Chaser.Spawn;
		chaser["afterPasses"] = Chaser.AfterPasses;
		chaser["chance"] = Chaser.Chance;
		chaser["speed"] = Chaser.Speed;
		chaser["spawnDistanceMin"] = Chaser.SpawnDistanceMin;
		chaser["spawnDistanceMax"] = Chaser.SpawnDistanceMax;
		chaser["respawnDelayMin"] = Chaser.RespawnDelayMin;
		chaser["respawnDelayMax"] = Chaser.RespawnDelayMax;
		chaser["giveUpDistance"] = Chaser.GiveUpDistance;
		chaser["reactionScale"] = Chaser.ReactionScale;
		characters["chaser"] = std::move(chaser);
		Json presser = Json::object();
		presser["enabled"] = Presser.Enabled;
		presser["afterPasses"] = Presser.AfterPasses;
		presser["chance"] = Presser.Chance;
		presser["markerWithin"] = Presser.MarkerWithin;
		presser["speed"] = Presser.Speed;
		presser["reactionScale"] = Presser.ReactionScale;
		presser["reactionMin"] = Presser.ReactionMin;
		presser["standOff"] = Presser.StandOff;
		presser["tackleAfterMin"] = Presser.TackleAfterMin;
		presser["tackleAfterMax"] = Presser.TackleAfterMax;
		presser["goesOnCharge"] = Presser.GoesOnCharge;
		presser["fakeCrouch"] = Presser.FakeCrouch;
		presser["fallsForFake"] = Presser.FallsForFake;
		presser["blockPass"] = Presser.BlockPass;
		presser["lookBackEvery"] = Presser.LookBackEvery;
		presser["watchFor"] = Presser.WatchFor;
		presser["predictAhead"] = Presser.PredictAhead;
		presser["othersShift"] = Presser.OthersShift;
		presser["viewCone"] = Presser.ViewCone;
		presser["shiftSpeedScale"] = Presser.ShiftSpeedScale;
		presser["laneAngle"] = Presser.LaneAngle;
		presser["laneDistance"] = Presser.LaneDistance;
		presser["lean"] = Presser.Lean;
		presser["leanEvery"] = Presser.LeanEvery;
		characters["presser"] = std::move(presser);
		characters["laneBlockerDistance"] = LaneBlockerDistance;
		out["characters"] = std::move(characters);

		Json fake = Json::object();
		fake["enabled"] = FakePasses.Enabled;
		fake["chance"] = FakePasses.Chance;
		fake["againScale"] = FakePasses.AgainScale;
		fake["fooledMin"] = FakePasses.FooledMin;
		fake["fooledMax"] = FakePasses.FooledMax;
		out["fakePass"] = std::move(fake);

		Json league = Json::object();
		league["fromLevel"] = League.FromLevel;
		league["onePerBot"] = League.OnePerBot;
		league["topSpeed"] = League.TopSpeed;
		league["reactionTime"] = League.ReactionTime;
		league["spread"] = League.Spread;
		out["premierLeague"] = std::move(league);

		Json sneak = Json::object();
		sneak["enabled"] = Sneak.Enabled;
		sneak["range"] = Sneak.Range;
		sneak["lookedAtAngle"] = Sneak.LookedAtAngle;
		sneak["speedScale"] = Sneak.SpeedScale;
		sneak["commitDistance"] = Sneak.CommitDistance;
		sneak["pokeFrom"] = Sneak.PokeFrom;
		sneak["pokeTime"] = Sneak.PokeTime;
		sneak["pokeDistance"] = Sneak.PokeDistance;
		sneak["reach"] = Sneak.Reach;
		sneak["recovery"] = Sneak.Recovery;
		sneak["freezeTime"] = Sneak.FreezeTime;
		sneak["keepGoingWhenCaught"] = Sneak.KeepGoingWhenCaught;
		sneak["chargeSpeedScale"] = Sneak.ChargeSpeedScale;
		sneak["chargeTime"] = Sneak.ChargeTime;
		sneak["cooldown"] = Sneak.Cooldown;
		sneak["seenStealsFail"] = Sneak.SeenStealsFail;
		sneak["footsteps"] = Sneak.Footsteps;
		sneak["footstepVolume"] = Sneak.FootstepVolume;
		sneak["e4After"] = Sneak.E4After;
		sneak["e4RangeScale"] = Sneak.E4RangeScale;
		sneak["e4SpeedScale"] = Sneak.E4SpeedScale;
		sneak["e4CooldownScale"] = Sneak.E4CooldownScale;
		out["sneak"] = std::move(sneak);

		Json cuts = Json::object();
		cuts["enabled"] = Cuts.Enabled;
		cuts["markerWithin"] = Cuts.MarkerWithin;
		cuts["minWatched"] = Cuts.MinWatched;
		cuts["speedScale"] = Cuts.SpeedScale;
		cuts["awayFromMarker"] = Cuts.AwayFromMarker;
		cuts["maxTime"] = Cuts.MaxTime;
		cuts["cooldown"] = Cuts.Cooldown;
		cuts["waitAtSpotMin"] = Cuts.WaitAtSpotMin;
		cuts["waitAtSpotMax"] = Cuts.WaitAtSpotMax;
		out["cuts"] = std::move(cuts);

		Json marking = Json::object();
		marking["brakeInTime"] = Marking.BrakeInTime;
		out["marking"] = std::move(marking);

		Json listen = Json::object();
		listen["enabled"] = Listen.Enabled;
		listen["delay"] = Listen.Delay;
		listen["angleError"] = Listen.AngleError;
		listen["positionError"] = Listen.PositionError;
		listen["guessAhead"] = Listen.GuessAhead;
		listen["repeatEvery"] = Listen.RepeatEvery;
		listen["runSpeed"] = Listen.RunSpeed;
		listen["turnAngle"] = Listen.TurnAngle;
		out["listening"] = std::move(listen);

		Json cross = Json::object();
		cross["enabled"] = Cross.Enabled;
		cross["within"] = Cross.Within;
		cross["chance"] = Cross.Chance;
		cross["checkEvery"] = Cross.CheckEvery;
		cross["runTime"] = Cross.RunTime;
		cross["cooldown"] = Cross.Cooldown;
		cross["speedScale"] = Cross.SpeedScale;
		cross["passApart"] = Cross.PassApart;
		out["crossingRuns"] = std::move(cross);

		Json director = Json::object();
		director["enabled"] = Director.Enabled;
		director["startGame"] = Director.InStartGame;
		director["freePlay"] = Director.InFreePlay;
		director["fromLevel"] = Director.FromLevel;
		director["levelsPerBatch"] = Director.LevelsPerBatch;
		director["maxChanges"] = Director.MaxChanges;
		director["maxStepsPerChange"] = Director.MaxStepsPerChange;
		director["useLlm"] = Director.UseLlm;
		director["modelPath"] = Director.ModelPath;
		director["threads"] = Director.Threads;
		director["timeoutSeconds"] = Director.TimeoutSeconds;
		director["maxTokens"] = Director.MaxTokens;
		out["endlessDirector"] = std::move(director);

		Json team = Json::object();
		team["fromLevel"] = TeamRules.FromLevel;
		team["coverFreeMan"] = TeamRules.CoverFreeMan;
		team["gapLean"] = TeamRules.GapLean;
		team["gapLeanFalloff"] = TeamRules.GapLeanFalloff;
		team["oneAttackAtATime"] = TeamRules.OneAttackAtATime;
		team["swapMarks"] = TeamRules.SwapMarks;
		team["swapGain"] = TeamRules.SwapGain;
		team["swapEvery"] = TeamRules.SwapEvery;
		team["switchOnCross"] = TeamRules.SwitchOnCross;
		team["switchWithin"] = TeamRules.SwitchWithin;
		team["holdUntilWithin"] = TeamRules.HoldUntilWithin;
		out["enemyTeamRules"] = std::move(team);
	}

	void AiManagerComponent::Load(const Json& in, const SerializationContext& /*context*/)
	{
		const Json& levels = JsonGet(in, "aiLevels");
		for (size_t i = 0; i < 5 && i < levels.size(); ++i)
		{
			const Json& level = JsonAt(levels, i);
			football::AiProfile& profile = Levels[i];
			ReadField(level, "reactionTime", profile.ReactionTime);
			ReadField(level, "visionHalfAngle", profile.VisionHalfAngle);
			ReadField(level, "shoulderCheckInterval", profile.ShoulderCheckInterval);
			ReadField(level, "glanceMin", profile.GlanceMin);	// older files: 0.35-0.55 s (as before)
			ReadField(level, "glanceMax", profile.GlanceMax);
			ReadField(level, "catchUpFrom", profile.CatchUpFrom);	// older files: 150 / 450 / 0 cm (as before)
			ReadField(level, "catchUpFull", profile.CatchUpFull);
			ReadField(level, "slowFrom", profile.SlowFrom);
			ReadField(level, "readTheEyes", profile.ReadTheEyes);
			ReadField(level, "interceptRange", profile.InterceptRange);
			ReadField(level, "getOpenRadius", profile.GetOpenRadius);
			ReadField(level, "sneakAfter", profile.SneakAfter);	// older files: the default for the level
			ReadField(level, "reactUnseenWithin", profile.ReactUnseenWithin);
			ReadField(level, "visionRange", profile.VisionRange);	// older files: the default for the level
			ReadField(level, "headTurnRate", profile.HeadTurnRate);
			ReadField(level, "predictManFor", profile.PredictManFor);			// older files: the default for the level
			ReadField(level, "glanceWhenUnsure", profile.GlanceWhenUnsure);
			ReadField(level, "catchUpSprint", profile.CatchUpSprint);			// older files: the default for the level
		}
		ReadField(in, "botTypes", BotTypes);
		ReadField(in, "solidBots", SolidBots);
		ReadField(in, "thinkInParallel", ThinkInParallel);

		const Json& tackles = JsonGet(in, "tackles");
		ReadField(tackles, "enabled", Tackles.Enabled);
		ReadField(tackles, "fromLevel", Tackles.FromLevel);
		const Json& byType = JsonGet(tackles, "byType");
		for (size_t i = 0; i < byType.size() && i < (size_t)football::kEnemyTypeCount; ++i)
		{
			Tackles.ByType[i] = JsonBool(JsonAt(byType, i), Tackles.ByType[i]);
		}
		ReadField(tackles, "chance", Tackles.Chance);
		ReadField(tackles, "fakeChance", Tackles.FakeChance);
		ReadField(tackles, "onReceiveDistance", Tackles.OnReceiveDistance);
		ReadField(tackles, "receiveWindow", Tackles.ReceiveWindow);
		ReadField(tackles, "closeDistance", Tackles.CloseDistance);
		ReadField(tackles, "windUp", Tackles.WindUp);
		ReadField(tackles, "windUpHardest", Tackles.WindUpHardest);
		ReadField(tackles, "lungeTime", Tackles.LungeTime);
		ReadField(tackles, "lungeDistance", Tackles.LungeDistance);
		ReadField(tackles, "reach", Tackles.Reach);
		ReadField(tackles, "recovery", Tackles.Recovery);
		ReadField(tackles, "cooldown", Tackles.Cooldown);
		ReadField(tackles, "needsToSee", Tackles.NeedsToSee);

		const Json& characters = JsonGet(in, "characters");
		const auto loadTeam = [](const Json& list, football::CharacterSettings* team, int count)
		{
			for (size_t i = 0; i < list.size() && i < (size_t)count; ++i)
			{
				const Json& c = JsonAt(list, i);
				ReadField(c, "spawn", team[i].Spawn);
				ReadField(c, "speedScale", team[i].SpeedScale);
				ReadField(c, "reactionScale", team[i].ReactionScale);
				ReadField(c, "reactionMin", team[i].ReactionMin);
			}
		};
		loadTeam(JsonGet(characters, "friends"), Friends, football::kFriendTypeCount);
		loadTeam(JsonGet(characters, "enemies"), Enemies, football::kRolledEnemyTypeCount);
		ReadField(characters, "laneBlockerDistance", LaneBlockerDistance);	// older files: none (2 m)
		const Json& f4 = JsonGet(characters, "f4");
		ReadField(f4, "wakesUp", ArmsCrossed.WakesUp);
		ReadField(f4, "wakeAfterMin", ArmsCrossed.WakeAfterMin);
		ReadField(f4, "wakeAfterMax", ArmsCrossed.WakeAfterMax);
		ReadField(f4, "runSpeedScale", ArmsCrossed.RunSpeedScale);
		ReadField(f4, "lookAhead", ArmsCrossed.LookAhead);
		ReadField(f4, "repick", ArmsCrossed.Repick);
		const Json& chaser = JsonGet(characters, "chaser");
		ReadField(chaser, "spawn", Chaser.Spawn);
		ReadField(chaser, "afterPasses", Chaser.AfterPasses);	// older files: none (from the start, every time)
		ReadField(chaser, "chance", Chaser.Chance);
		ReadField(chaser, "speed", Chaser.Speed);
		ReadField(chaser, "spawnDistanceMin", Chaser.SpawnDistanceMin);
		ReadField(chaser, "spawnDistanceMax", Chaser.SpawnDistanceMax);
		ReadField(chaser, "respawnDelayMin", Chaser.RespawnDelayMin);
		ReadField(chaser, "respawnDelayMax", Chaser.RespawnDelayMax);
		ReadField(chaser, "giveUpDistance", Chaser.GiveUpDistance);
		ReadField(chaser, "reactionScale", Chaser.ReactionScale);
		const Json& presser = JsonGet(characters, "presser");	// older files: none (the defaults: on, after 10 passes)
		ReadField(presser, "enabled", Presser.Enabled);
		ReadField(presser, "afterPasses", Presser.AfterPasses);
		ReadField(presser, "chance", Presser.Chance);
		ReadField(presser, "markerWithin", Presser.MarkerWithin);
		ReadField(presser, "speed", Presser.Speed);
		ReadField(presser, "reactionScale", Presser.ReactionScale);
		ReadField(presser, "reactionMin", Presser.ReactionMin);
		ReadField(presser, "standOff", Presser.StandOff);
		ReadField(presser, "tackleAfterMin", Presser.TackleAfterMin);
		ReadField(presser, "tackleAfterMax", Presser.TackleAfterMax);
		ReadField(presser, "goesOnCharge", Presser.GoesOnCharge);
		ReadField(presser, "fakeCrouch", Presser.FakeCrouch);
		ReadField(presser, "fallsForFake", Presser.FallsForFake);
		ReadField(presser, "blockPass", Presser.BlockPass);	// older files: none (the defaults: in the way, looking back)
		ReadField(presser, "lookBackEvery", Presser.LookBackEvery);
		ReadField(presser, "watchFor", Presser.WatchFor);
		ReadField(presser, "predictAhead", Presser.PredictAhead);
		ReadField(presser, "othersShift", Presser.OthersShift);
		ReadField(presser, "viewCone", Presser.ViewCone);	// older files: none (100)
		ReadField(presser, "shiftSpeedScale", Presser.ShiftSpeedScale);
		ReadField(presser, "laneAngle", Presser.LaneAngle);
		ReadField(presser, "laneDistance", Presser.LaneDistance);
		ReadField(presser, "lean", Presser.Lean);
		ReadField(presser, "leanEvery", Presser.LeanEvery);

		const Json& fake = JsonGet(in, "fakePass");	// older files: none (the defaults: on)
		ReadField(fake, "enabled", FakePasses.Enabled);
		ReadField(fake, "chance", FakePasses.Chance);
		ReadField(fake, "againScale", FakePasses.AgainScale);
		ReadField(fake, "fooledMin", FakePasses.FooledMin);
		ReadField(fake, "fooledMax", FakePasses.FooledMax);

		const Json& league = JsonGet(in, "premierLeague");	// older files: none (the defaults: level 5, one per bot)
		ReadField(league, "fromLevel", League.FromLevel);
		ReadField(league, "onePerBot", League.OnePerBot);
		ReadField(league, "topSpeed", League.TopSpeed);
		ReadField(league, "reactionTime", League.ReactionTime);
		ReadField(league, "spread", League.Spread);

		const Json& team = JsonGet(in, "enemyTeamRules");	// older files: none (the defaults: on)
		ReadField(team, "fromLevel", TeamRules.FromLevel);
		ReadField(team, "coverFreeMan", TeamRules.CoverFreeMan);
		ReadField(team, "gapLean", TeamRules.GapLean);	// older files: none (150 cm, 1)
		ReadField(team, "gapLeanFalloff", TeamRules.GapLeanFalloff);
		ReadField(team, "oneAttackAtATime", TeamRules.OneAttackAtATime);
		ReadField(team, "swapMarks", TeamRules.SwapMarks);
		ReadField(team, "swapGain", TeamRules.SwapGain);
		ReadField(team, "swapEvery", TeamRules.SwapEvery);
		ReadField(team, "switchOnCross", TeamRules.SwitchOnCross);	// older files: none (on, 4 m, 3 m)
		ReadField(team, "switchWithin", TeamRules.SwitchWithin);
		ReadField(team, "holdUntilWithin", TeamRules.HoldUntilWithin);

		const Json& cuts = JsonGet(in, "cuts");	// older files: none (the defaults: on)
		ReadField(cuts, "enabled", Cuts.Enabled);
		ReadField(cuts, "markerWithin", Cuts.MarkerWithin);
		ReadField(cuts, "minWatched", Cuts.MinWatched);
		ReadField(cuts, "speedScale", Cuts.SpeedScale);
		ReadField(cuts, "awayFromMarker", Cuts.AwayFromMarker);
		ReadField(cuts, "maxTime", Cuts.MaxTime);
		ReadField(cuts, "cooldown", Cuts.Cooldown);
		ReadField(cuts, "waitAtSpotMin", Cuts.WaitAtSpotMin);
		ReadField(cuts, "waitAtSpotMax", Cuts.WaitAtSpotMax);

		const Json& marking = JsonGet(in, "marking");	// older files: none (the default: on)
		ReadField(marking, "brakeInTime", Marking.BrakeInTime);

		const Json& listen = JsonGet(in, "listening");	// older files: none (the defaults: on)
		ReadField(listen, "enabled", Listen.Enabled);
		ReadField(listen, "delay", Listen.Delay);
		ReadField(listen, "angleError", Listen.AngleError);
		ReadField(listen, "positionError", Listen.PositionError);
		ReadField(listen, "guessAhead", Listen.GuessAhead);
		ReadField(listen, "repeatEvery", Listen.RepeatEvery);	// v19 files: none (0.5 s)
		ReadField(listen, "runSpeed", Listen.RunSpeed);
		ReadField(listen, "turnAngle", Listen.TurnAngle);

		const Json& cross = JsonGet(in, "crossingRuns");	// older files: none (the defaults: on)
		ReadField(cross, "enabled", Cross.Enabled);
		ReadField(cross, "within", Cross.Within);
		ReadField(cross, "chance", Cross.Chance);
		ReadField(cross, "checkEvery", Cross.CheckEvery);
		ReadField(cross, "runTime", Cross.RunTime);
		ReadField(cross, "cooldown", Cross.Cooldown);
		ReadField(cross, "speedScale", Cross.SpeedScale);
		ReadField(cross, "passApart", Cross.PassApart);

		const Json& director = JsonGet(in, "endlessDirector");	// older files: none (the defaults: on)
		ReadField(director, "enabled", Director.Enabled);
		ReadField(director, "startGame", Director.InStartGame);	// older files: none (on, from level 5)
		ReadField(director, "freePlay", Director.InFreePlay);
		ReadField(director, "fromLevel", Director.FromLevel);
		ReadField(director, "levelsPerBatch", Director.LevelsPerBatch);
		ReadField(director, "maxChanges", Director.MaxChanges);
		ReadField(director, "maxStepsPerChange", Director.MaxStepsPerChange);
		ReadField(director, "useLlm", Director.UseLlm);
		ReadField(director, "modelPath", Director.ModelPath);
		ReadField(director, "threads", Director.Threads);
		ReadField(director, "timeoutSeconds", Director.TimeoutSeconds);
		ReadField(director, "maxTokens", Director.MaxTokens);

		const Json& sneak = JsonGet(in, "sneak");
		ReadField(sneak, "enabled", Sneak.Enabled);
		ReadField(sneak, "range", Sneak.Range);
		ReadField(sneak, "lookedAtAngle", Sneak.LookedAtAngle);
		ReadField(sneak, "speedScale", Sneak.SpeedScale);
		ReadField(sneak, "commitDistance", Sneak.CommitDistance);
		ReadField(sneak, "pokeFrom", Sneak.PokeFrom);
		ReadField(sneak, "pokeTime", Sneak.PokeTime);
		ReadField(sneak, "pokeDistance", Sneak.PokeDistance);
		ReadField(sneak, "reach", Sneak.Reach);
		ReadField(sneak, "recovery", Sneak.Recovery);
		ReadField(sneak, "freezeTime", Sneak.FreezeTime);
		ReadField(sneak, "keepGoingWhenCaught", Sneak.KeepGoingWhenCaught);	// older files: the default (on)
		ReadField(sneak, "chargeSpeedScale", Sneak.ChargeSpeedScale);
		ReadField(sneak, "chargeTime", Sneak.ChargeTime);
		ReadField(sneak, "cooldown", Sneak.Cooldown);
		ReadField(sneak, "seenStealsFail", Sneak.SeenStealsFail);
		ReadField(sneak, "footsteps", Sneak.Footsteps);
		ReadField(sneak, "footstepVolume", Sneak.FootstepVolume);
		ReadField(sneak, "e4After", Sneak.E4After);
		ReadField(sneak, "e4RangeScale", Sneak.E4RangeScale);
		ReadField(sneak, "e4SpeedScale", Sneak.E4SpeedScale);
		ReadField(sneak, "e4CooldownScale", Sneak.E4CooldownScale);
		OnValidate();
	}
}
