/***
 * Dismemberment mod - server side interface.
 ***/

#pragma once

class CBaseMonster;

namespace Dismember
{
// Call from GameDLLInit() in game.cpp.
void RegisterCvars();

// Call from CWorld::Precache() in world.cpp.
void Precache();

// Call at the top of CBaseMonster::TraceAttack() in combat.cpp.
void RecordHit(CBaseMonster* monster, TraceResult* ptr, float damage, int damageBits, const Vector& dir);

// Call at the top of CBaseMonster::Killed() in combat.cpp (see README for the exact line).
// Returns true if the monster should be gibbed outright (small creatures hit hard).
bool OnKilled(CBaseMonster* monster);
}
