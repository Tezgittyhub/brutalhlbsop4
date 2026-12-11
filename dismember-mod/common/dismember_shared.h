/***
 * Dismemberment mod - shared definitions (server + client)
 *
 * Cuts are stored as bone indices, so any skeleton works: humans, vortigaunts,
 * houndeyes, bullsquids, headcrabs, voltigores, Shock Troopers, etc.
 *
 * The server tells the client what to hide through entity_state_t::iuser4:
 *   bits 0..27   up to 4 cut slots, 7 bits each, value = bone index + 1 (0 = empty)
 *   bit 29       DISMEMBER_LIMBGIB - flying limb: show only the subtree of slot 0,
 *                minus the subtrees of slots 1..3 (parts already cut off it)
 *   bit 30       DISMEMBER_MAGIC   - value belongs to this mod
 *
 * Include "studio.h" before this file.
 ***/

#pragma once

constexpr int DISMEMBER_MAGIC = 1 << 30;
constexpr int DISMEMBER_LIMBGIB = 1 << 29;
constexpr int DISMEMBER_MAX_CUTS = 4;
constexpr int DISMEMBER_MAX_BONE = 126; // 7 bits, 0 reserved for "empty"

//---------------------------------------------------------
// Mask encoding
//---------------------------------------------------------
inline int Dismember_GetCut(int mask, int slot)
{
	return ((mask >> (slot * 7)) & 0x7F) - 1;
}

inline int Dismember_CutCount(int mask)
{
	if ((mask & DISMEMBER_MAGIC) == 0)
		return 0;
	int count = 0;
	for (int slot = 0; slot < DISMEMBER_MAX_CUTS; ++slot)
	{
		if (Dismember_GetCut(mask, slot) >= 0)
			++count;
	}
	return count;
}

// Returns the new mask, or the unchanged mask if every slot is taken.
inline int Dismember_AddCut(int mask, int bone)
{
	if (bone < 0 || bone > DISMEMBER_MAX_BONE)
		return mask;
	if ((mask & DISMEMBER_MAGIC) == 0)
		mask = DISMEMBER_MAGIC;
	for (int slot = 0; slot < DISMEMBER_MAX_CUTS; ++slot)
	{
		if (Dismember_GetCut(mask, slot) < 0)
			return mask | ((bone + 1) << (slot * 7));
	}
	return mask;
}

//---------------------------------------------------------
// Skeleton helpers
//---------------------------------------------------------
inline const mstudiobone_t* Dismember_Bones(const studiohdr_t* hdr)
{
	return reinterpret_cast<const mstudiobone_t*>(reinterpret_cast<const unsigned char*>(hdr) + hdr->boneindex);
}

// True if 'bone' is 'root' or one of its descendants.
inline bool Dismember_IsInSubtree(const studiohdr_t* hdr, int bone, int root)
{
	const mstudiobone_t* bones = Dismember_Bones(hdr);
	for (int guard = 0; bone >= 0 && guard < MAXSTUDIOBONES; ++guard)
	{
		if (bone == root)
			return true;
		bone = bones[bone].parent;
	}
	return false;
}

inline int Dismember_SubtreeSize(const studiohdr_t* hdr, int root)
{
	int count = 0;
	for (int i = 0; i < hdr->numbones; ++i)
	{
		if (Dismember_IsInSubtree(hdr, i, root))
			++count;
	}
	return count;
}

inline int Dismember_ChildCount(const studiohdr_t* hdr, int bone)
{
	const mstudiobone_t* bones = Dismember_Bones(hdr);
	int count = 0;
	for (int i = 0; i < hdr->numbones; ++i)
	{
		if (bones[i].parent == bone)
			++count;
	}
	return count;
}

inline char Dismember_Lower(char c)
{
	return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool Dismember_NameEquals(const char* a, const char* b)
{
	for (;; ++a, ++b)
	{
		if (Dismember_Lower(*a) != Dismember_Lower(*b))
			return false;
		if (*a == '\0')
			return true;
	}
}

inline bool Dismember_NameContains(const char* name, const char* word)
{
	for (; *name; ++name)
	{
		const char* n = name;
		const char* w = word;
		while (*w && Dismember_Lower(*n) == Dismember_Lower(*w))
		{
			++n;
			++w;
		}
		if (*w == '\0')
			return true;
	}
	return false;
}

inline int Dismember_FindBone(const studiohdr_t* hdr, const char* name)
{
	const mstudiobone_t* bones = Dismember_Bones(hdr);
	for (int i = 0; i < hdr->numbones; ++i)
	{
		if (Dismember_NameEquals(bones[i].name, name))
			return i;
	}
	return -1;
}

//---------------------------------------------------------
// Choosing where to cut
//---------------------------------------------------------
enum DismemberBoneKind
{
	DBONE_OTHER = 0,
	DBONE_LIMB,  // named limb root: a hit anywhere below it cuts here
	DBONE_HEAD,  // head: only cut when the head itself is hit
	DBONE_TRUNK, // body core: never cut, stop searching here
};

inline DismemberBoneKind Dismember_BoneKind(const studiohdr_t* hdr, int bone)
{
	static const char* const kLimbs[] =
		{
			"Bip01 L UpperArm", "Bip01 R UpperArm", "Bip01 L Arm", "Bip01 R Arm",
			"Bip01 L Thigh", "Bip01 R Thigh", "Bip01 L Leg", "Bip01 R Leg",
			"Bip01 Tail"};

	const mstudiobone_t* bones = Dismember_Bones(hdr);
	const char* name = bones[bone].name;

	if (bones[bone].parent < 0)
		return DBONE_TRUNK;

	for (const char* limb : kLimbs)
	{
		if (Dismember_NameEquals(name, limb))
			return DBONE_LIMB;
	}

	if (Dismember_NameEquals(name, "Bip01 Head"))
		return DBONE_HEAD;

	if (Dismember_NameContains(name, "spine") || Dismember_NameContains(name, "pelvis") || Dismember_NameContains(name, "neck") || Dismember_NameContains(name, "clavicle"))
		return DBONE_TRUNK;

	return DBONE_OTHER;
}

// An unnamed appendage: a branch off a bone with several children, at least 2 bones long,
// and no more than 30% of the skeleton (tentacles, tails, extra claws, alien legs).
inline bool Dismember_IsAutoLimb(const studiohdr_t* hdr, int bone)
{
	const mstudiobone_t* bones = Dismember_Bones(hdr);
	const int parent = bones[bone].parent;
	if (parent < 0 || bones[parent].parent < 0)
		return false;
	if (Dismember_ChildCount(hdr, parent) < 2)
		return false;

	const int size = Dismember_SubtreeSize(hdr, bone);
	const int maxSize = hdr->numbones * 3 / 10;
	return size >= 2 && size <= (maxSize > 2 ? maxSize : 2);
}

// Given the bone that was hit, returns the bone to cut at, or -1 if it's not a severable part.
inline int Dismember_ChooseCutBone(const studiohdr_t* hdr, int hitBone)
{
	if (!hdr || hitBone < 0 || hitBone >= hdr->numbones)
		return -1;

	const mstudiobone_t* bones = Dismember_Bones(hdr);
	int bestAuto = -1;

	for (int bone = hitBone, guard = 0; bone >= 0 && guard < MAXSTUDIOBONES; bone = bones[bone].parent, ++guard)
	{
		switch (Dismember_BoneKind(hdr, bone))
		{
		case DBONE_LIMB:
			return bone <= DISMEMBER_MAX_BONE ? bone : -1;

		case DBONE_HEAD:
			// Tentacles/jaws growing out of a head come off on their own.
			if (bone == hitBone || bestAuto < 0)
				return bone <= DISMEMBER_MAX_BONE ? bone : -1;
			return bestAuto;

		case DBONE_TRUNK:
			return bestAuto;

		default:
			if (Dismember_IsAutoLimb(hdr, bone) && bone <= DISMEMBER_MAX_BONE)
				bestAuto = bone;
			break;
		}
	}

	return bestAuto;
}
