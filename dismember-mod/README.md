# Dismemberment mod for Opposing Force and Blue Shift

Shoot a limb, head, tentacle or tail off a human or an alien (or off a corpse) and it comes off. The part flies away, the stump bursts and keeps pumping blood for a few seconds, and explosions can tear off several parts at once. Aliens also get flesh chunks on heavy hits, and small creatures like headcrabs splatter.

It's built on the community **Half-Life Updated** SDKs:

- Opposing Force: https://github.com/twhl-community/halflife-op4-updated
- Blue Shift: https://github.com/twhl-community/halflife-bs-updated

**No new models are needed.** The game simply stops drawing the severed part.

## What can be cut off

The mod works out where to cut from where the shot landed on the skeleton, so it adapts to each model. These cut points were checked against the real skeletons of the game models:

| Creature | Severable parts |
|---|---|
| Humans (scientists, guards, grunts, Otis, Black Ops, etc.) | Head, both arms, both legs |
| Vortigaunt | Head, arms, legs, and the small arm on its chest |
| Zombie / zombie soldier / gonome | Head, arms, legs, plus small body growths |
| Houndeye | Head and all 3 legs |
| Headcrab | All 4 legs (and it splatters on a hard hit) |
| Bullsquid | Head, legs, tail, and each of the 6 mouth tentacles |
| Shock Trooper | Head, arms, legs, tail, head and back growths |
| Voltigore | 9 separate limbs (its bones are unnamed, so they were picked from the skeleton shape) |
| Rat | Head, legs, tail |

Other monsters, such as alien grunts, controllers, pit drones, baby voltigores, barnacles and ichthyosaurs, are handled the same way. They weren't individually checked because their model sources weren't available.

**Gore for everything, even without severable parts:**
- A killing hit that doesn't sever anything blows 1–3 flesh chunks and a blood burst out of the wound. Aliens throw alien chunks with yellow blood.
- Shooting a corpse knocks chunks off it.
- Small creatures (24 units tall or less, such as headcrabs and baby headcrabs) splatter into gibs when hit for 40+ damage.

**Never touched:** bosses and scripted creatures (Nihilanth, Gene Worm, Pit Worm, tentacles, Gargantua, Big Momma, G-Man), robots and machines that don't bleed, and the player.

## How it works

| Piece | What it does |
|---|---|
| `dlls/dismember.cpp` (server) | Finds the bone each shot hit. Humans use their hit zones; for everything else it picks the skeleton segment nearest to the hit point. It then climbs to that limb's root and adds up damage per limb. At death (or on a corpse hit) it severs a limb that took enough damage. It stores up to 4 cut bones in `pev->iuser4` for the client, spawns the flying limb (`dismember_limb`) and the stump spurt (`dismember_spurt`), and throws flesh chunks. |
| `common/dismember_shared.h` | Chooses the cut point. A named limb (`Bip01 L UpperArm`, `Bip01 L Leg`, `Bip01 Tail`, etc.) is cut at its root. A head is cut only when the head itself is hit. Otherwise any side branch of the skeleton counts: 2 or more bones long, at most 30% of the skeleton, and not part of the spine, pelvis, neck or collarbones. Also holds the bit layout shared by both sides. |
| `cl_dll/dismember_client.h` (client) | After the model's bones are set up, it collapses each cut bone and all its child bones onto the joint, so that part disappears. A flying limb does the reverse: it keeps only that limb (minus anything cut off it earlier) and centres it on the entity, so it tumbles around its own joint. |

## Easy install (drop-in folder, no compiling)

The mod is a drop-in for the free, official community **Opposing Force Updated** and **Blue Shift Updated** mods. Install those first from their GitHub release pages ([Opposing Force](https://github.com/twhl-community/halflife-op4-updated/releases), [Blue Shift](https://github.com/twhl-community/halflife-bs-updated/releases)); their own setup converts the game's maps. After that, installing this mod is just copying two folders into your Half-Life folder. See `INSTALL.txt`.

### Getting the drop-in download (GitHub builds it for you)

The game files have to be built with Microsoft's compiler. GitHub can do that for free in the cloud:

1. Sign in to GitHub (a free account works). Click **+ → New repository**, name it anything (e.g. `dismember-mod`), and click **Create repository**.
2. Click **uploading an existing file**. Drag in everything from this folder (`cl_dll`, `common`, `dlls`, `tools`, `INSTALL.txt`, `README.md`, `patches`), then click **Commit changes**.
3. Click **Add file → Create new file**. Name it `.github/workflows/build.yml`, paste in the contents of this folder's `.github/workflows/build.yml` (a hidden folder, so it may not show in your file browser), and click **Commit changes**.
4. Open the **Actions** tab. The build takes about 10 minutes. When it shows a green check, click the run and download **Dismemberment-Mod-DropIn** under *Artifacts*.
5. Unzip it. It contains `halflife_op4_updated/` and `halflife_bs_updated/` folders plus `INSTALL.txt`. Copy the folders into your Half-Life folder and choose **Replace** when asked.

The build uses the exact source versions of the official V1.0.0 releases (`HLOP4U-V1.0.0`, `HLBSU-V1.0.0`), so the DLLs match the Updated mod you installed.

## Building it yourself

```
git clone --branch HLOP4U-V1.0.0 https://github.com/twhl-community/halflife-op4-updated.git
cd halflife-op4-updated
python path/to/dismember-mod/tools/apply.py . path/to/dismember-mod
```

For Blue Shift, use `halflife-bs-updated` with tag `HLBSU-V1.0.0`. If you prefer `git apply`, the `patches/` folder has the same changes as plain patch files for those two release tags. Then build with the SDK's own `BUILDING.md` (Visual Studio 2019/2022). Copy `hl.dll`, `client.dll` and `network/delta.lst` into the mod folder; the Visual Studio post-build step already copies `delta.lst`. **If the new `delta.lst` is missing, severed parts won't show on screen.**

Besides the 4 new files, the mod makes these small edits:

| File | Change |
|---|---|
| `dlls/combat.cpp` | `Dismember::RecordHit(...)` at the top of `CBaseMonster::TraceAttack`, and the death hook at the top of `CBaseMonster::Killed` (which can switch a small creature to a full gib) |
| `dlls/agrunt.cpp`, `dlls/voltigore.cpp`, `dlls/baby_voltigore.cpp` | `RecordHit` call, because these monsters handle hits themselves (the voltigores are Opposing Force only) |
| `dlls/barnacle.cpp`, `dlls/leech.cpp` | `OnKilled` call, because these monsters handle death themselves |
| `dlls/client.cpp` | `AddToFullPack` sends `iuser4` for non-player entities |
| `dlls/game.cpp`, `dlls/world.cpp` | Registers the cvars; precaches sounds and gib models |
| `cl_dll/StudioModelRenderer.cpp` | Calls `Dismember_ApplyToBones(...)` at the end of `StudioSetupBones` |
| `network/delta.lst` | Adds `iuser4` (31 bits) to `entity_state_t` so it reaches the client |
| `projects/vs2019/hldll.vcxproj(.filters)`, `linux/Makefile.hldll` | Adds `dismember.cpp` to the server build |

## Cvars

| Cvar | Default | Meaning |
|---|---|---|
| `dismember_enable` | 1 | Master switch |
| `dismember_aliens` | 1 | Gore for aliens (anything that doesn't bleed red) |
| `dismember_threshold` | 30 | Damage to one limb in a single frame needed to sever it. Shotgun pellets add up. For reference, the .357 does 40 and the 9mm does 8. |
| `dismember_chance` | 0.75 | Chance a qualifying killing hit severs the limb (0–1) |
| `dismember_blast` | 50 | Explosive damage that tears off 1–3 random limbs |
| `dismember_corpses` | 1 | Lets you shoot limbs and chunks off corpses |
| `dismember_chunks` | 1 | Flesh chunks on heavy hits |
| `dismember_splat` | 40 | Damage that splatters a small creature (0 = off) |
| `dismember_splat_size` | 24 | Maximum height (units) that counts as a small creature |
| `dismember_limb_life` | 30 | Seconds before a severed part fades out |
| `dismember_max_limbs` | 24 | Most loose parts at once; the oldest is removed first |
| `dismember_spurt_time` | 3 | Seconds the stump keeps spurting (0 = off) |

Damage types that can sever: bullets, slash, club (crowbar/wrench/knife), blast, crush, and energy beam (Gauss, Displacer, etc.). The game's low-violence settings are respected: `violence_hgibs 0` turns off human gore and `violence_agibs 0` turns off alien gore.

## Known limitations

- **No stump caps.** A severed part is pinched to its joint, so the cut edge is open rather than capped with a stump mesh.
- **Unnamed bones are a best guess.** On aliens with unnamed bones (voltigore, bullsquid tentacles, Shock Trooper growths), the cut point comes from the skeleton's shape. It may occasionally cut slightly higher or lower than you'd expect.
- **Hit location on aliens is approximate.** Aliens without proper hit zones use the nearest skeleton segment, so a hit right at a joint can count toward the neighbouring limb.
- **Up to 4 cuts per body.**
- **Hitboxes stay.** A headless corpse still has a head hitbox.
- **Rough limb collision.** A flying limb uses a small collision box around its joint, so it can clip into walls or the floor.
- **Save/load.** Flying limbs and spurts aren't saved; they vanish on load. Corpses keep their cuts if the engine saves `iuser4`, which hasn't been checked.
- **Testing so far.** Compile-checked against both release versions (server and client, every patched file), the cut logic was run against the real model skeletons, and the client hiding code passed unit tests. The GitHub build workflow and the mod itself haven't been run yet.
