/***
 * Dismemberment mod - client side.
 *
 * Hides severed body parts by collapsing their bones (and every child bone)
 * onto the joint they were cut at, so no new models are needed.
 * For a flying limb entity it does the reverse: keeps only the limb and
 * re-centres it on the entity origin so it tumbles around its own joint.
 *
 * Include this in StudioModelRenderer.cpp after the existing includes, and call
 * Dismember_ApplyToBones() as the very last statement of
 * CStudioModelRenderer::StudioSetupBones().
 ***/

#pragma once

#include "dismember_shared.h"

inline void Dismember_CollapseBone(float m[3][4], const float pos[3])
{
	for (int r = 0; r < 3; ++r)
	{
		m[r][0] = m[r][1] = m[r][2] = 0.0f;
		m[r][3] = pos[r];
	}
}

inline void Dismember_CollapseSubtree(studiohdr_t* hdr, float (*mats)[3][4], int root)
{
	const float joint[3] = {mats[root][0][3], mats[root][1][3], mats[root][2][3]};

	for (int i = 0; i < hdr->numbones; ++i)
	{
		if (Dismember_IsInSubtree(hdr, i, root))
			Dismember_CollapseBone(mats[i], joint);
	}
}

inline void Dismember_ApplyToArray(cl_entity_t* ent, studiohdr_t* hdr, float (*mats)[3][4], int mask)
{
	if ((mask & DISMEMBER_LIMBGIB) == 0)
	{
		for (int slot = 0; slot < DISMEMBER_MAX_CUTS; ++slot)
		{
			const int bone = Dismember_GetCut(mask, slot);
			if (bone >= 0 && bone < hdr->numbones)
				Dismember_CollapseSubtree(hdr, mats, bone);
		}
		return;
	}

	// Flying limb: slot 0 is the limb, slots 1..3 are parts already cut off it.
	const float origin[3] = {ent->origin[0], ent->origin[1], ent->origin[2]};
	const int root = Dismember_GetCut(mask, 0);

	if (root < 0 || root >= hdr->numbones)
	{
		for (int i = 0; i < hdr->numbones; ++i)
			Dismember_CollapseBone(mats[i], origin);
		return;
	}

	for (int slot = 1; slot < DISMEMBER_MAX_CUTS; ++slot)
	{
		const int bone = Dismember_GetCut(mask, slot);
		if (bone >= 0 && bone < hdr->numbones && Dismember_IsInSubtree(hdr, bone, root))
			Dismember_CollapseSubtree(hdr, mats, bone);
	}

	const float shift[3] = {
		origin[0] - mats[root][0][3],
		origin[1] - mats[root][1][3],
		origin[2] - mats[root][2][3]};

	for (int i = 0; i < hdr->numbones; ++i)
	{
		if (Dismember_IsInSubtree(hdr, i, root))
		{
			mats[i][0][3] += shift[0];
			mats[i][1][3] += shift[1];
			mats[i][2][3] += shift[2];
		}
		else
		{
			Dismember_CollapseBone(mats[i], origin);
		}
	}
}

inline void Dismember_ApplyToBones(cl_entity_t* ent, studiohdr_t* hdr, float (*bones)[3][4], float (*light)[3][4])
{
	if (!ent || !hdr || ent->player)
		return;

	const int mask = ent->curstate.iuser4;
	if ((mask & DISMEMBER_MAGIC) == 0)
		return;

	Dismember_ApplyToArray(ent, hdr, bones, mask);

	if (light && light != bones)
		Dismember_ApplyToArray(ent, hdr, light, mask);
}
