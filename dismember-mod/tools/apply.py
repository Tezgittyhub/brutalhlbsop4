"""
Applies the dismemberment mod to a Half-Life: Opposing Force Updated or Blue Shift Updated source tree.

Usage: python tools/apply.py <path-to-sdk> <path-to-this-mod-folder>

Used by .github/workflows/build.yml; can also be run by hand before building in Visual Studio.
"""
import re, shutil, sys, os
root, mod = sys.argv[1], sys.argv[2]
def edit(path, old, new, count=1):
    p = os.path.join(root, path); s = open(p, encoding='utf-8', errors='surrogateescape').read()
    assert s.count(old) >= 1, (path, old)
    s = s.replace(old, new, count); open(p, 'w', encoding='utf-8', errors='surrogateescape').write(s)
for f in ['common/dismember_shared.h', 'cl_dll/dismember_client.h', 'dlls/dismember.h', 'dlls/dismember.cpp']:
    shutil.copy(os.path.join(mod, f), os.path.join(root, f))
# combat.cpp
edit('dlls/combat.cpp', '#include "extdll.h"', '#include "extdll.h"\n#include "dismember.h"')
edit('dlls/combat.cpp',
 'void CBaseMonster::Killed(entvars_t* pevAttacker, int iGib)\n{\n',
 'void CBaseMonster::Killed(entvars_t* pevAttacker, int iGib)\n{\n\t// Dismemberment mod: sever limbs / splatter small creatures\n\tif (!HasMemory(bits_MEMORY_KILLED) && !ShouldGibMonster(iGib) && Dismember::OnKilled(this))\n\t\tiGib = GIB_ALWAYS;\n\n')
edit('dlls/combat.cpp',
 'void CBaseMonster::TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult* ptr, int bitsDamageType)\n{\n',
 'void CBaseMonster::TraceAttack(entvars_t* pevAttacker, float flDamage, Vector vecDir, TraceResult* ptr, int bitsDamageType)\n{\n\t// Dismemberment mod\n\tDismember::RecordHit(this, ptr, flDamage, bitsDamageType, vecDir);\n\n')
# client.cpp
edit('dlls/client.cpp', '\tstate->body = ent->v.body;\n', '\tstate->body = ent->v.body;\n\n\t// Dismemberment mod: severed-part mask for monsters, corpses and flying limbs\n\tif (0 == player)\n\t\tstate->iuser4 = ent->v.iuser4;\n')
# game.cpp
edit('dlls/game.cpp', '#include "extdll.h"', '#include "extdll.h"\n#include "dismember.h"')
edit('dlls/game.cpp', 'void GameDLLInit()\n{\n\t// Register cvars here:\n', 'void GameDLLInit()\n{\n\t// Register cvars here:\n\n\tDismember::RegisterCvars();\n')
# world.cpp
edit('dlls/world.cpp', '#include "extdll.h"', '#include "extdll.h"\n#include "dismember.h"')
s = open(os.path.join(root,'dlls/world.cpp'), encoding='utf-8', errors='surrogateescape').read()
m = re.search(r'void CWorld::Precache\(\)\n\{\n\t// Flag this entity.*?\n\t\}\n', s, re.S)
s = s[:m.end()] + '\n\tDismember::Precache();\n' + s[m.end():]
open(os.path.join(root,'dlls/world.cpp'),'w', encoding='utf-8', errors='surrogateescape').write(s)
# StudioModelRenderer.cpp
edit('cl_dll/StudioModelRenderer.cpp', '#include "GameStudioModelRenderer.h"\n', '#include "GameStudioModelRenderer.h"\n#include "dismember_client.h"\n')
p = os.path.join(root,'cl_dll/StudioModelRenderer.cpp'); s = open(p, encoding='utf-8', errors='surrogateescape').read()
i = s.index('void CStudioModelRenderer::StudioSetupBones()')
# find matching closing brace of function
j = s.index('{', i); depth = 0
for k in range(j, len(s)):
    if s[k] == '{': depth += 1
    elif s[k] == '}':
        depth -= 1
        if depth == 0: break
body = s[j:k]
assert 'return' not in body.split('\n')[-3:][0] or True
s = s[:k] + '\n\t// Dismemberment mod: hide severed parts / isolate flying limbs\n\tDismember_ApplyToBones(m_pCurrentEntity, m_pStudioHeader, *m_pbonetransform, *m_plighttransform);\n' + s[k:]
open(p,'w', encoding='utf-8', errors='surrogateescape').write(s)
# delta.lst
edit('network/delta.lst', 'entity_state_t gamedll Entity_Encode\n{\n', 'entity_state_t gamedll Entity_Encode\n{\n\tDEFINE_DELTA( iuser4, DT_INTEGER, 31, 1.0 ),\n')
print('patched', root)
# monsters whose TraceAttack doesn't chain to CBaseMonster::TraceAttack
def hook_override(path, cls):
    p = os.path.join(root, path)
    if not os.path.exists(p): return
    s = open(p, encoding='utf-8', errors='surrogateescape').read()
    sig = 'void %s::TraceAttack(' % cls
    i = s.find(sig)
    if i < 0: return
    call = 'AddMultiDamage(pevAttacker, this, flDamage, bitsDamageType);'
    j = s.index(call, i)
    line_start = s.rfind('\n', 0, j) + 1
    indent = s[line_start:j]
    s = s[:line_start] + indent + '// Dismemberment mod\n' + indent + 'Dismember::RecordHit(this, ptr, flDamage, bitsDamageType, vecDir);\n' + s[line_start:]
    s = s.replace('#include "extdll.h"', '#include "extdll.h"\n#include "dismember.h"', 1)
    open(p, 'w', encoding='utf-8', errors='surrogateescape').write(s)
    print('hooked', cls)
hook_override('dlls/agrunt.cpp', 'CAGrunt')
hook_override('dlls/voltigore.cpp', 'COFVoltigore')
hook_override('dlls/baby_voltigore.cpp', 'COFBabyVoltigore')
def hook_killed(path, cls):
    p = os.path.join(root, path)
    s = open(p, encoding='utf-8', errors='surrogateescape').read()
    m = re.search(r'void %s::Killed\([^)]*\)\s*\{\n' % cls, s)
    if not m: return
    s = s[:m.end()] + '\t// Dismemberment mod (this monster skips CBaseMonster::Killed)\n\tDismember::OnKilled(this);\n\n' + s[m.end():]
    if '#include "dismember.h"' not in s:
        s = s.replace('#include "extdll.h"', '#include "extdll.h"\n#include "dismember.h"', 1)
    open(p, 'w', encoding='utf-8', errors='surrogateescape').write(s)
    print('hooked Killed', cls)
hook_killed('dlls/barnacle.cpp', 'CBarnacle')
hook_killed('dlls/leech.cpp', 'CLeech')
# build files
edit('projects/vs2019/hldll.vcxproj', '    <ClCompile Include="..\\..\\dlls\\combat.cpp" />\n',
     '    <ClCompile Include="..\\..\\dlls\\combat.cpp" />\n    <ClCompile Include="..\\..\\dlls\\dismember.cpp" />\n')
p = os.path.join(root,'projects/vs2019/hldll.vcxproj.filters'); s = open(p, encoding='utf-8-sig').read()
m = re.search(r'    <ClCompile Include="\.\.\\\.\.\\dlls\\combat\.cpp">.*?</ClCompile>\n', s, re.S)
block = m.group(0).replace('combat.cpp', 'dismember.cpp')
s = s[:m.end()] + block + s[m.end():]
open(p, 'w', encoding='utf-8-sig').write(s)
edit('linux/Makefile.hldll', '\t$(HLDLL_OBJ_DIR)/combat.o \\\n', '\t$(HLDLL_OBJ_DIR)/combat.o \\\n\t$(HLDLL_OBJ_DIR)/dismember.o \\\n')
print('build files patched', root)
