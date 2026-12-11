/***
 * Dismemberment mod - server side.
 *
 * For every hit it works out which bone was struck (from the hit group on humans,
 * or the nearest skeleton segment on anything else) and which limb that belongs to.
 * When the monster dies (or a corpse is shot hard enough), that limb is severed:
 *   - the corpse gets the cut bone in pev->iuser4, which the client uses to hide it
 *   - a "dismember_limb" entity is spawned showing only that limb, flung away
 *   - blood bursts from the stump and keeps spurting for a few seconds
 *
 * Extra gore that also covers creatures without severable parts:
 *   - flesh chunks and a blood burst on heavy kills and on corpse hits
 *   - small creatures (headcrabs, rats...) splatter on a heavy hit
 ***/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "monsters.h"
#include "basemonster.h"
#include "studio.h"

#include <iterator>

#include "dismember_shared.h"
#include "dismember.h"

namespace
{
cvar_t dismember_enable = {"dismember_enable", "1", FCVAR_SERVER};
cvar_t dismember_aliens = {"dismember_aliens", "1", FCVAR_SERVER};
cvar_t dismember_threshold = {"dismember_threshold", "30", FCVAR_SERVER};
cvar_t dismember_chance = {"dismember_chance", "0.75", FCVAR_SERVER};
cvar_t dismember_blast = {"dismember_blast", "50", FCVAR_SERVER};
cvar_t dismember_corpses = {"dismember_corpses", "1", FCVAR_SERVER};
cvar_t dismember_chunks = {"dismember_chunks", "1", FCVAR_SERVER};
cvar_t dismember_splat = {"dismember_splat", "40", FCVAR_SERVER};
cvar_t dismember_splat_size = {"dismember_splat_size", "24", FCVAR_SERVER};
cvar_t dismember_limb_life = {"dismember_limb_life", "30", FCVAR_SERVER};
cvar_t dismember_max_limbs = {"dismember_max_limbs", "24", FCVAR_SERVER};
cvar_t dismember_spurt_time = {"dismember_spurt_time", "3", FCVAR_SERVER};

constexpr int kEligibleDamage = DMG_BULLET | DMG_SLASH | DMG_CLUB | DMG_BLAST | DMG_CRUSH | DMG_ENERGYBEAM | DMG_ALWAYSGIB;

// Bosses and scripted creatures whose fights or scenes would break.
const char* const kExcludedClasses[] =
	{
		"monster_nihilanth",
		"monster_geneworm",
		"monster_pitworm",
		"monster_pitworm_up",
		"monster_tentacle",
		"monster_tentaclemaw",
		"monster_gargantua",
		"monster_bigmomma",
		"monster_gman",
};

const char* const kFleshSounds[] =
	{
		"debris/flesh1.wav",
		"debris/flesh2.wav",
		"debris/flesh3.wav",
		"debris/flesh5.wav",
		"debris/flesh6.wav",
		"debris/flesh7.wav",
};

constexpr int kHumanGibCount = 6; // hgibs.mdl: body 0 is the skull, 1..5 are chunks
constexpr int kAlienGibCount = 4; // agibs.mdl: bodies 0..3

constexpr int kMaxTracked = 2048;
constexpr int kMaxHitBones = 8;

struct HitRecord
{
	float time = -1.0f;
	int cutBone[kMaxHitBones] = {};
	float cutDamage[kMaxHitBones] = {};
	int numCuts = 0;
	float total = 0.0f;
	int bits = 0;
	Vector dir;
	Vector pos;
};

HitRecord g_Hits[kMaxTracked];
float g_NextChunkTime[kMaxTracked];

bool GibsAllowed(int bloodColor)
{
	if (bloodColor == DONT_BLEED)
		return false;
	if (bloodColor == BLOOD_COLOR_RED)
		return CVAR_GET_FLOAT("violence_hgibs") != 0;
	if (dismember_aliens.value <= 0)
		return false;
	return CVAR_GET_FLOAT("violence_agibs") != 0;
}

bool IsExcluded(CBaseMonster* monster)
{
	if ((monster->pev->flags & FL_CLIENT) != 0)
		return true;
	for (auto name : kExcludedClasses)
	{
		if (FClassnameIs(monster->pev, name))
			return true;
	}
	return false;
}

studiohdr_t* GetStudioHeader(CBaseEntity* entity)
{
	return static_cast<studiohdr_t*>(GET_MODEL_PTR(entity->edict()));
}

int TrackedIndex(CBaseEntity* entity)
{
	const int index = ENTINDEX(entity->edict());
	return (index > 0 && index < kMaxTracked) ? index : -1;
}

// Humans have proper hit groups; use them to pick the named limb directly.
int BoneFromHitgroup(studiohdr_t* hdr, int hitgroup)
{
	const char* a = nullptr;
	const char* b = nullptr;

	switch (hitgroup)
	{
	case HITGROUP_HEAD:
		a = "Bip01 Head";
		break;
	case HITGROUP_LEFTARM:
		a = "Bip01 L UpperArm";
		b = "Bip01 L Arm";
		break;
	case HITGROUP_RIGHTARM:
		a = "Bip01 R UpperArm";
		b = "Bip01 R Arm";
		break;
	case HITGROUP_LEFTLEG:
		a = "Bip01 L Thigh";
		b = "Bip01 L Leg";
		break;
	case HITGROUP_RIGHTLEG:
		a = "Bip01 R Thigh";
		b = "Bip01 R Leg";
		break;
	default:
		return -1;
	}

	int bone = Dismember_FindBone(hdr, a);
	if (bone < 0 && b)
		bone = Dismember_FindBone(hdr, b);
	return bone;
}

// Finds the bone whose segment (parent joint -> child joint) is closest to the hit point.
int BoneFromPosition(CBaseMonster* monster, studiohdr_t* hdr, const Vector& hitPos)
{
	const mstudiobone_t* bones = Dismember_Bones(hdr);
	const int count = hdr->numbones < MAXSTUDIOBONES ? hdr->numbones : MAXSTUDIOBONES;

	Vector pos[MAXSTUDIOBONES];
	Vector angles;
	for (int i = 0; i < count; ++i)
		GET_BONE_POSITION(monster->edict(), i, pos[i], angles);

	int best = -1;
	float bestDist = 1e9f;

	for (int i = 0; i < count; ++i)
	{
		const int parent = bones[i].parent;
		if (parent < 0)
			continue;

		const Vector seg = pos[i] - pos[parent];
		const float len2 = DotProduct(seg, seg);
		float t = 1.0f;
		if (len2 > 0.01f)
		{
			t = DotProduct(hitPos - pos[parent], seg) / len2;
			t = t < 0 ? 0 : (t > 1 ? 1 : t);
		}

		const float dist = (pos[parent] + seg * t - hitPos).Length();
		if (dist < bestDist)
		{
			bestDist = dist;
			// The far end of a segment belongs to the child bone (e.g. the head past the neck).
			best = t > 0.9f ? i : parent;
		}
	}

	return best;
}

bool IsAlreadyCut(studiohdr_t* hdr, int mask, int bone)
{
	if ((mask & DISMEMBER_MAGIC) == 0)
		return false;
	for (int slot = 0; slot < DISMEMBER_MAX_CUTS; ++slot)
	{
		const int cut = Dismember_GetCut(mask, slot);
		if (cut >= 0 && Dismember_IsInSubtree(hdr, bone, cut))
			return true;
	}
	return false;
}
} // namespace

//=========================================================
// Flying limb
//=========================================================
class CDismemberLimb : public CBaseEntity
{
public:
	int ObjectCaps() override { return (CBaseEntity::ObjectCaps() & ~FCAP_ACROSS_TRANSITION) | FCAP_DONT_SAVE; }

	void LimbTouch(CBaseEntity* pOther);
	void LimbThink();

	static void Create(CBaseMonster* monster, int limbMask, const Vector& pos, const Vector& dir);

	int m_bloodColor = DONT_BLEED;
	int m_decals = 0;
	float m_dieTime = 0;
	float m_dripUntil = 0;
	float m_nextSound = 0;
};

LINK_ENTITY_TO_CLASS(dismember_limb, CDismemberLimb);

static void EnforceLimbLimit()
{
	const int maxLimbs = static_cast<int>(dismember_max_limbs.value);

	for (;;)
	{
		int count = 0;
		CDismemberLimb* oldest = nullptr;

		CBaseEntity* ent = nullptr;
		while ((ent = UTIL_FindEntityByClassname(ent, "dismember_limb")) != nullptr)
		{
			auto limb = static_cast<CDismemberLimb*>(ent);
			if ((limb->pev->flags & FL_KILLME) != 0)
				continue;
			++count;
			if (!oldest || limb->m_dieTime < oldest->m_dieTime)
				oldest = limb;
		}

		if (count < maxLimbs || !oldest)
			return;

		UTIL_Remove(oldest);
	}
}

void CDismemberLimb::Create(CBaseMonster* monster, int limbMask, const Vector& pos, const Vector& dir)
{
	EnforceLimbLimit();

	CDismemberLimb* limb = GetClassPtr((CDismemberLimb*)nullptr);
	limb->pev->classname = MAKE_STRING("dismember_limb");

	SET_MODEL(limb->edict(), STRING(monster->pev->model));

	limb->pev->movetype = MOVETYPE_BOUNCE;
	limb->pev->solid = SOLID_SLIDEBOX;
	limb->pev->friction = 0.55f;
	limb->pev->owner = monster->edict();

	UTIL_SetSize(limb->pev, Vector(-2, -2, -2), Vector(2, 2, 2));
	UTIL_SetOrigin(limb->pev, pos);

	// Freeze the pose the monster was in when the part came off.
	limb->pev->angles = monster->pev->angles;
	limb->pev->sequence = monster->pev->sequence;
	limb->pev->frame = monster->pev->frame;
	limb->pev->framerate = 0;
	limb->pev->animtime = gpGlobals->time;
	limb->pev->body = monster->pev->body;
	limb->pev->skin = monster->pev->skin;
	limb->pev->scale = monster->pev->scale;

	limb->pev->iuser4 = limbMask;

	limb->pev->velocity = dir * RANDOM_FLOAT(150, 300) + Vector(RANDOM_FLOAT(-60, 60), RANDOM_FLOAT(-60, 60), RANDOM_FLOAT(140, 240));
	limb->pev->avelocity = Vector(RANDOM_FLOAT(-400, 400), RANDOM_FLOAT(-400, 400), RANDOM_FLOAT(-400, 400));

	limb->m_bloodColor = monster->BloodColor();
	limb->m_decals = 5;
	limb->m_dieTime = gpGlobals->time + dismember_limb_life.value;
	limb->m_dripUntil = gpGlobals->time + 2.0f;

	limb->SetTouch(&CDismemberLimb::LimbTouch);
	limb->SetThink(&CDismemberLimb::LimbThink);
	limb->pev->nextthink = gpGlobals->time + 0.1f;
}

void CDismemberLimb::LimbTouch(CBaseEntity* pOther)
{
	if ((pev->flags & FL_ONGROUND) != 0)
	{
		pev->velocity = pev->velocity * 0.8f;
		pev->avelocity = pev->avelocity * 0.5f;
	}

	if (m_decals > 0 && pev->velocity.Length() > 50)
	{
		TraceResult tr;
		const Vector start = pev->origin + Vector(0, 0, 8);
		UTIL_TraceLine(start, start + Vector(0, 0, -24), ignore_monsters, edict(), &tr);
		UTIL_BloodDecalTrace(&tr, m_bloodColor);
		--m_decals;
	}

	if (gpGlobals->time >= m_nextSound && pev->velocity.Length() > 80)
	{
		EMIT_SOUND(edict(), CHAN_VOICE, kFleshSounds[RANDOM_LONG(0, std::size(kFleshSounds) - 1)], 0.6f, ATTN_NORM);
		m_nextSound = gpGlobals->time + 0.4f;
	}
}

void CDismemberLimb::LimbThink()
{
	if (gpGlobals->time < m_dieTime)
	{
		if ((pev->flags & FL_ONGROUND) != 0 && pev->velocity.Length() < 10)
			pev->avelocity = g_vecZero;

		if (gpGlobals->time < m_dripUntil)
			UTIL_BloodDrips(pev->origin, Vector(0, 0, -1), m_bloodColor, 20);

		pev->nextthink = gpGlobals->time + 0.25f;
		return;
	}

	if (pev->rendermode == kRenderNormal)
	{
		pev->rendermode = kRenderTransTexture;
		pev->renderamt = 255;
	}

	pev->renderamt -= 15;
	if (pev->renderamt <= 0)
	{
		UTIL_Remove(this);
		return;
	}

	pev->nextthink = gpGlobals->time + 0.1f;
}

//=========================================================
// Stump blood spurt
//=========================================================
class CDismemberSpurt : public CBaseEntity
{
public:
	int ObjectCaps() override { return (CBaseEntity::ObjectCaps() & ~FCAP_ACROSS_TRANSITION) | FCAP_DONT_SAVE; }

	void SpurtThink();

	static void Start(CBaseMonster* monster, int bone, int bloodColor);

	EHANDLE m_hMonster;
	int m_bone = -1;
	int m_bloodColor = DONT_BLEED;
	float m_startTime = 0;
	float m_endTime = 0;
};

LINK_ENTITY_TO_CLASS(dismember_spurt, CDismemberSpurt);

void CDismemberSpurt::Start(CBaseMonster* monster, int bone, int bloodColor)
{
	if (dismember_spurt_time.value <= 0)
		return;

	CDismemberSpurt* spurt = GetClassPtr((CDismemberSpurt*)nullptr);
	spurt->pev->classname = MAKE_STRING("dismember_spurt");
	spurt->pev->movetype = MOVETYPE_NONE;
	spurt->pev->solid = SOLID_NOT;
	UTIL_SetOrigin(spurt->pev, monster->pev->origin);

	spurt->m_hMonster = monster;
	spurt->m_bone = bone;
	spurt->m_bloodColor = bloodColor;
	spurt->m_startTime = gpGlobals->time;
	spurt->m_endTime = gpGlobals->time + dismember_spurt_time.value;

	spurt->SetThink(&CDismemberSpurt::SpurtThink);
	spurt->pev->nextthink = gpGlobals->time + 0.1f;
}

void CDismemberSpurt::SpurtThink()
{
	CBaseEntity* monster = m_hMonster;

	if (!monster || gpGlobals->time >= m_endTime)
	{
		UTIL_Remove(this);
		return;
	}

	studiohdr_t* hdr = GetStudioHeader(monster);
	if (!hdr || m_bone < 0 || m_bone >= hdr->numbones)
	{
		UTIL_Remove(this);
		return;
	}

	Vector joint, angles;
	GET_BONE_POSITION(monster->edict(), m_bone, joint, angles);

	// Spray outward along the limb direction (parent bone -> cut joint).
	Vector dir(0, 0, 1);
	const mstudiobone_t* bones = Dismember_Bones(hdr);
	if (bones[m_bone].parent >= 0)
	{
		Vector parentPos;
		GET_BONE_POSITION(monster->edict(), bones[m_bone].parent, parentPos, angles);
		const Vector delta = joint - parentPos;
		if (delta.Length() > 0.1f)
			dir = delta.Normalize();
	}

	dir = (dir + Vector(RANDOM_FLOAT(-0.2f, 0.2f), RANDOM_FLOAT(-0.2f, 0.2f), RANDOM_FLOAT(0.0f, 0.3f))).Normalize();

	const float frac = 1.0f - (gpGlobals->time - m_startTime) / (m_endTime - m_startTime);
	UTIL_BloodStream(joint, dir, m_bloodColor, static_cast<int>(40 + 120 * frac));

	if (RANDOM_LONG(0, 3) == 0)
		UTIL_BloodDrips(joint, dir, m_bloodColor, 30);

	// Pulse like a heartbeat, slowing down as it fades.
	pev->nextthink = gpGlobals->time + 0.15f + 0.35f * (1.0f - frac);
}

//=========================================================
// Gore
//=========================================================

// Throws a few flesh chunks plus a blood burst from the wound.
static void ChunkBurst(CBaseMonster* monster, const Vector& pos, const Vector& dir, int count)
{
	const int bloodColor = monster->BloodColor();
	if (dismember_chunks.value <= 0 || !GibsAllowed(bloodColor))
		return;

	const bool human = bloodColor == BLOOD_COLOR_RED;

	for (int i = 0; i < count; ++i)
	{
		CGib* gib = GetClassPtr((CGib*)nullptr);
		gib->Spawn(human ? "models/hgibs.mdl" : "models/agibs.mdl");
		gib->pev->body = human ? RANDOM_LONG(1, kHumanGibCount - 1) : RANDOM_LONG(0, kAlienGibCount - 1);
		gib->pev->origin = pos;
		gib->pev->velocity = dir * RANDOM_FLOAT(150, 300) + Vector(RANDOM_FLOAT(-100, 100), RANDOM_FLOAT(-100, 100), RANDOM_FLOAT(100, 250));
		gib->pev->avelocity = Vector(RANDOM_FLOAT(100, 200), RANDOM_FLOAT(100, 300), 0);
		gib->m_bloodColor = bloodColor;
		gib->m_cBloodDecals = 3;
		gib->m_lifeTime = 15;
		gib->LimitVelocity();
	}

	UTIL_BloodStream(pos, (dir + Vector(0, 0, 0.5f)).Normalize(), bloodColor, 160);
	UTIL_BloodDrips(pos, dir, bloodColor, 80);

	TraceResult tr;
	UTIL_TraceLine(pos, pos + dir * 128, ignore_monsters, monster->edict(), &tr);
	UTIL_BloodDecalTrace(&tr, bloodColor);
}

static bool SeverBone(CBaseMonster* monster, int bone, const Vector& dir)
{
	entvars_t* pev = monster->pev;

	if (IsExcluded(monster))
		return false;

	const int bloodColor = monster->BloodColor();
	if (!GibsAllowed(bloodColor))
		return false;

	studiohdr_t* hdr = GetStudioHeader(monster);
	if (!hdr || bone < 0 || bone >= hdr->numbones || bone > DISMEMBER_MAX_BONE)
		return false;

	if (IsAlreadyCut(hdr, pev->iuser4, bone))
		return false;

	const int newMask = Dismember_AddCut(pev->iuser4, bone);
	if (newMask == pev->iuser4)
		return false; // all cut slots used

	// The flying limb shows this subtree minus anything already cut off it (e.g. a hand).
	int limbMask = DISMEMBER_MAGIC | DISMEMBER_LIMBGIB | (bone + 1);
	for (int slot = 0, used = 1; slot < DISMEMBER_MAX_CUTS && used < DISMEMBER_MAX_CUTS; ++slot)
	{
		const int cut = Dismember_GetCut(pev->iuser4, slot);
		if ((pev->iuser4 & DISMEMBER_MAGIC) != 0 && cut >= 0 && Dismember_IsInSubtree(hdr, cut, bone))
		{
			limbMask |= (cut + 1) << (used * 7);
			++used;
		}
	}

	Vector joint, angles;
	GET_BONE_POSITION(monster->edict(), bone, joint, angles);

	pev->iuser4 = newMask;

	CDismemberLimb::Create(monster, limbMask, joint, dir);

	EMIT_SOUND(monster->edict(), CHAN_BODY, "common/bodysplat.wav", 1.0f, ATTN_NORM);

	UTIL_BloodStream(joint, (dir + Vector(0, 0, 0.6f)).Normalize(), bloodColor, 200);
	UTIL_BloodDrips(joint, dir, bloodColor, 120);

	TraceResult tr;
	UTIL_TraceLine(joint, joint + dir * 172, ignore_monsters, monster->edict(), &tr);
	UTIL_BloodDecalTrace(&tr, bloodColor);

	CDismemberSpurt::Start(monster, bone, bloodColor);

	return true;
}

// Severs a random limb (used for explosions).
static bool SeverRandom(CBaseMonster* monster, const Vector& dir)
{
	studiohdr_t* hdr = GetStudioHeader(monster);
	if (!hdr)
		return false;

	int candidates[MAXSTUDIOBONES];
	int count = 0;

	for (int b = 0; b < hdr->numbones && b < MAXSTUDIOBONES; ++b)
	{
		const int cut = Dismember_ChooseCutBone(hdr, b);
		if (cut < 0 || IsAlreadyCut(hdr, monster->pev->iuser4, cut))
			continue;

		bool seen = false;
		for (int i = 0; i < count; ++i)
			seen = seen || candidates[i] == cut;
		if (!seen)
			candidates[count++] = cut;
	}

	if (count == 0)
		return false;

	return SeverBone(monster, candidates[RANDOM_LONG(0, count - 1)], dir);
}

namespace Dismember
{
void RegisterCvars()
{
	CVAR_REGISTER(&dismember_enable);
	CVAR_REGISTER(&dismember_aliens);
	CVAR_REGISTER(&dismember_threshold);
	CVAR_REGISTER(&dismember_chance);
	CVAR_REGISTER(&dismember_blast);
	CVAR_REGISTER(&dismember_corpses);
	CVAR_REGISTER(&dismember_chunks);
	CVAR_REGISTER(&dismember_splat);
	CVAR_REGISTER(&dismember_splat_size);
	CVAR_REGISTER(&dismember_limb_life);
	CVAR_REGISTER(&dismember_max_limbs);
	CVAR_REGISTER(&dismember_spurt_time);
}

void Precache()
{
	PRECACHE_MODEL("models/hgibs.mdl");
	PRECACHE_MODEL("models/agibs.mdl");
	PRECACHE_SOUND("common/bodysplat.wav");
	for (auto sound : kFleshSounds)
		PRECACHE_SOUND(sound);
}

void RecordHit(CBaseMonster* monster, TraceResult* ptr, float damage, int damageBits, const Vector& dir)
{
	if (!monster || !ptr || dismember_enable.value <= 0)
		return;

	if (monster->pev->takedamage == DAMAGE_NO || (damageBits & kEligibleDamage) == 0)
		return;

	if (IsExcluded(monster) || !GibsAllowed(monster->BloodColor()))
		return;

	const int index = TrackedIndex(monster);
	if (index < 0)
		return;

	HitRecord& record = g_Hits[index];
	if (record.time != gpGlobals->time)
	{
		record = HitRecord{};
		record.time = gpGlobals->time;
	}

	record.total += damage;
	record.bits |= damageBits;
	record.dir = dir;
	record.pos = ptr->vecEndPos;

	// Work out which limb was hit.
	int cutBone = -1;
	int entry = -1;
	if (studiohdr_t* hdr = GetStudioHeader(monster); hdr && (damageBits & DMG_BLAST) == 0)
	{
		int hitBone = BoneFromHitgroup(hdr, ptr->iHitgroup);
		if (hitBone < 0)
			hitBone = BoneFromPosition(monster, hdr, ptr->vecEndPos);
		cutBone = Dismember_ChooseCutBone(hdr, hitBone);
	}

	if (cutBone >= 0)
	{
		for (int i = 0; i < record.numCuts; ++i)
		{
			if (record.cutBone[i] == cutBone)
				entry = i;
		}
		if (entry < 0 && record.numCuts < kMaxHitBones)
		{
			entry = record.numCuts++;
			record.cutBone[entry] = cutBone;
			record.cutDamage[entry] = 0;
		}
		if (entry >= 0)
			record.cutDamage[entry] += damage;
	}

	// Shooting a corpse: sever right away, no chance roll; otherwise knock chunks off it.
	if (monster->pev->deadflag != DEAD_NO && dismember_corpses.value > 0)
	{
		bool severed = false;

		if (entry >= 0 && record.cutDamage[entry] >= dismember_threshold.value)
			severed = SeverBone(monster, cutBone, dir);
		else if ((damageBits & DMG_BLAST) != 0 && record.total >= dismember_blast.value)
			severed = SeverRandom(monster, dir);

		if (!severed && damage >= 15 && gpGlobals->time >= g_NextChunkTime[index])
		{
			ChunkBurst(monster, ptr->vecEndPos, dir, 1);
			g_NextChunkTime[index] = gpGlobals->time + 0.3f;
		}
	}
}

bool OnKilled(CBaseMonster* monster)
{
	if (!monster || dismember_enable.value <= 0)
		return false;

	const int index = TrackedIndex(monster);
	if (index < 0)
		return false;

	HitRecord& record = g_Hits[index];
	if (record.time != gpGlobals->time)
		return false; // not killed by a traced hit this frame (falling, scripted, etc.)

	record.time = -1.0f;

	if (IsExcluded(monster) || !GibsAllowed(monster->BloodColor()))
		return false;

	// Small creatures just burst.
	if (dismember_splat.value > 0 && monster->pev->size.z > 0 && monster->pev->size.z <= dismember_splat_size.value && record.total >= dismember_splat.value)
		return true;

	int severed = 0;

	if ((record.bits & DMG_BLAST) != 0 && record.total >= dismember_blast.value)
	{
		const int count = RANDOM_LONG(1, 3);
		for (int i = 0; i < count; ++i)
		{
			const Vector dir = (record.dir + Vector(RANDOM_FLOAT(-0.5f, 0.5f), RANDOM_FLOAT(-0.5f, 0.5f), RANDOM_FLOAT(0.2f, 0.8f))).Normalize();
			if (SeverRandom(monster, dir))
				++severed;
		}
	}

	for (int i = 0; i < record.numCuts; ++i)
	{
		if (record.cutDamage[i] >= dismember_threshold.value && RANDOM_FLOAT(0, 1) <= dismember_chance.value)
		{
			if (SeverBone(monster, record.cutBone[i], record.dir))
				++severed;
		}
	}

	// Nothing came off but it was a big hit: blow chunks out of the wound instead.
	if (severed == 0 && record.total >= dismember_threshold.value)
		ChunkBurst(monster, record.pos, record.dir, RANDOM_LONG(1, 3));

	return false;
}
} // namespace Dismember
