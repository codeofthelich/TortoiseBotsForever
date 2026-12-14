#pragma once

#include <cmath>
#include <cstdint>

// Pure decision rules for the GM/console `.tb travel` command: pre-flight
// validation, arrival radius, pinned-target protection against autonomous
// travel/RPG overrides and rescue teleports, and distance/event helpers.
// Core-free C++17 so `tools/test_tb_travel_policy.cpp` compiles standalone.
namespace ai
{
    inline constexpr float kTbTravelArriveRadiusYd = 5.0f;
    inline constexpr float kTbTravelGroundProbeAboveYd = 3.0f;
    inline constexpr float kTbTravelGroundSearchYd = 50.0f;
    inline constexpr char kTbTravelEventName[] = "TbTravel";
    inline constexpr char kTbTravelLentStrategyKey[] = "tb travel lent strategy";

    enum class TbTravelStartCode : std::uint8_t
    {
        Ok = 0,
        NotABot,
        NoEngine,
        Dead,
        Teleporting,
        InFlight,
        BadCoords,
        NoRoute,
        NoGround,
    };

    struct TbTravelStartInputs
    {
        bool isBot = false;
        bool hasEngine = false;
        bool alive = false;
        bool beingTeleported = false;
        bool inFlight = false;
        bool validCoords = false;
        bool sameMap = false;
        bool hasCrossMapRoute = false;
        bool hasGround = false;
    };

    struct TbTravelStartDecision
    {
        bool accepted = false;
        TbTravelStartCode code = TbTravelStartCode::Ok;
        char const* codeText = "";
        char const* detail = "";
    };

    inline TbTravelStartDecision DecideTbTravelStart(TbTravelStartInputs const& in)
    {
        if (!in.isBot)
            return { false, TbTravelStartCode::NotABot, "not-a-bot", "the character is not a host bot" };
        if (!in.hasEngine)
            return { false, TbTravelStartCode::NoEngine, "no-engine", "the bot has no engine running" };
        if (!in.alive)
            return { false, TbTravelStartCode::Dead, "dead", "the bot is dead" };
        if (in.beingTeleported)
            return { false, TbTravelStartCode::Teleporting, "teleporting", "the bot is being teleported" };
        if (in.inFlight)
            return { false, TbTravelStartCode::InFlight, "in-flight", "the bot is on a taxi" };
        if (!in.validCoords)
            return { false, TbTravelStartCode::BadCoords, "bad-argument", "invalid map or coordinates" };
        if (!in.sameMap && !in.hasCrossMapRoute)
            return { false, TbTravelStartCode::NoRoute, "no-route", "no known travel route to that map" };
        if (!in.hasGround)
            return { false, TbTravelStartCode::NoGround, "no-ground", "no ground at the target coordinates" };
        return { true, TbTravelStartCode::Ok, "", "" };
    }

    inline float TbTravelDistance3d(float ax, float ay, float az, float bx, float by, float bz)
    {
        float const dx = bx - ax;
        float const dy = by - ay;
        float const dz = bz - az;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }

    inline std::int32_t TbTravelRoundedDistanceYd(float distanceYd)
    {
        if (!std::isfinite(distanceYd) || distanceYd < 0.0f)
            return -1;
        return static_cast<std::int32_t>(std::lround(distanceYd));
    }

    inline bool TbTravelArrived(bool sameMap, bool onTransport, float distanceYd,
        float radiusYd = kTbTravelArriveRadiusYd)
    {
        return sameMap && !onTransport && std::isfinite(distanceYd) && distanceYd <= radiusYd;
    }

    inline bool TbTravelAllowsLift(bool pinned, bool alive, bool inCombat, bool inFlight,
        bool beingTeleported, bool onTransport)
    {
        return pinned && alive && !inCombat && !inFlight && !beingTeleported && !onTransport;
    }

    inline bool TbTravelBlocksOtherTravel(bool pinned)
    {
        return pinned;
    }

    inline bool TbTravelBlocksRpg(bool pinned)
    {
        return pinned;
    }

    inline bool TbTravelSuppressesShortcutTeleport(bool pinned)
    {
        return pinned;
    }

    inline bool TbTravelSuppressesRescueTeleport(bool pinned)
    {
        return pinned;
    }

    inline bool TbTravelSuppressesGroupMovement(bool pinned)
    {
        return pinned;
    }

    inline bool TbTravelAllowsCatchUpTeleport(bool pinned)
    {
        return !pinned;
    }
}
