#!/usr/bin/env python3
"""Usage: python3 engine/tools/shader_cost.py <out-dir>  (docs/XR_RELEASE_GOAL.md W4; the NDK shader tools, or WARLOK_SHADER_TOOLS)

Static cost of each fragment shader the engine uses, from its compiled SPIR-V: the NDK's glslc -O (as the build makes
them), spirv-opt for dead-branch clean-up, spirv-dis for the text. Counted in function bodies:
  instr   instructions that compute (not labels, branches, merges, phis, variables)
  tex     texture samples (OpImageSample*)
  transc  transcendental ops (pow exp log sin cos atan acos asin sqrt inversesqrt normalize length distance)
  live    peak of live SSA values, in scalar components, by a linear scan of the text (a proxy for register footprint)
A loop that is left in the module counts its body once statically; ITER gives the trip counts (from the source) for the
dynamic figure. The library shader is compiled once a family (-DWARLOK_FAMILY=n) for the family's own path; the shared
module's path for a family is that plus the dispatch chain's failed compares (CHAIN, from lib_scene.frag main())."""
import subprocess, sys, os, re, json
SH=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'render', 'shaders')
T=os.environ.get('WARLOK_SHADER_TOOLS', os.path.expanduser('~/Library/Android/sdk/ndk/28.2.13676358/shader-tools/darwin-x86_64'))
OUT=sys.argv[1]
TRANS={'Pow','Exp','Exp2','Log','Log2','Sin','Cos','Tan','Atan','Atan2','Acos','Asin','Sqrt','InverseSqrt','Normalize','Length','Distance'}
SKIP={'OpLabel','OpBranch','OpBranchConditional','OpSelectionMerge','OpLoopMerge','OpPhi','OpReturn','OpReturnValue','OpFunction','OpFunctionEnd','OpFunctionParameter','OpVariable','OpLine','OpNoLine','OpKill','OpUnreachable','OpSwitch'}
FAM=['Default','Tile3D','XRSet','HallBaked','HallBakedRefl','HallVC','HallGlass','HallGlow','Figure','Glow','AddGlow','RealmLit','Translucent','Fx','DuelSmoke','DuelFloor','TileMarble','TileTopWorld','FxWater','FxLava','FxDisk','FxVoid','FxGlowPulse','FxHighlight','FxStarGround','Tile3DEmissive']
# Trip counts of the loops left in a family's module, in the order they appear (UENoise's octaves).
ITER={16:[3,5,3,4], 25:[3]}
# Compares a fragment of a family runs in the shared module before its own code (the if-else chain's order).
CHAIN={'DuelSmoke':3,'DuelFloor':3,'HallBaked':3,'HallBakedRefl':4,'HallVC':5,'HallGlass':6,'HallGlow':7,'AddGlow':8,'Glow':9,'XRSet':10,'Figure':11,
       'TileMarble':12,'TileTopWorld':13,'Tile3DEmissive':14,'FxLava':15,'FxWater':16,'FxDisk':17,'FxVoid':18,'FxGlowPulse':19,'FxHighlight':20,
       'FxStarGround':21,'RealmLit':22,'Default':22,'Tile3D':22,'Translucent':22,'Fx':22}
def cost(src, defs, iters=None):
    spv=os.path.join(OUT,'t.spv'); spv2=os.path.join(OUT,'t2.spv')
    subprocess.check_call([T+'/glslc','--target-env=vulkan1.1','-O',*defs,'-I',SH,os.path.join(SH,src),'-o',spv])
    r=subprocess.run([T+'/spirv-opt','--eliminate-dead-branches','--merge-blocks','--eliminate-dead-code-aggressive',spv,'-o',spv2],capture_output=True)
    use=spv2 if r.returncode==0 else spv
    dis=subprocess.check_output([T+'/spirv-dis',use],text=True).splitlines()
    width={}
    for l in dis:
        m=re.match(r'\s*(%\S+) = (OpType\w+)(.*)', l)
        if not m: continue
        i,op,rest=m.group(1),m.group(2),m.group(3).split()
        if op in ('OpTypeFloat','OpTypeInt','OpTypeBool'): width[i]=1
        elif op in ('OpTypeVector','OpTypeMatrix'): width[i]=width.get(rest[0],1)*int(rest[1])
        else: width[i]=0
    infn=False; n=tex=tr=loops=br=0
    # loops: header label .. merge label, textually
    lines=[]; label_at={}
    for idx,l in enumerate(dis):
        m=re.search(r'\b(Op[A-Za-z0-9]+)\b', l)
        if not m: continue
        op=m.group(1)
        if op=='OpFunction': infn=True; continue
        if op=='OpFunctionEnd': infn=False; continue
        if not infn: continue
        lines.append((op,l))
        if op=='OpLabel': label_at[l.split('=')[0].strip()]=len(lines)-1
    loop_spans=[]; cur_label=0
    for k,(op,l) in enumerate(lines):
        if op=='OpLabel': cur_label=k
        if op=='OpLoopMerge':
            merge=l.split('OpLoopMerge')[1].split()[0]
            loop_spans.append((cur_label,label_at.get(merge,k)))
    def body(k): return [j for j,(a,b) in enumerate(loop_spans) if a<=k<b]
    dyn_n=dyn_tex=dyn_tr=0.0
    for k,(op,l) in enumerate(lines):
        if op=='OpLoopMerge': loops+=1
        if op in ('OpBranchConditional','OpSwitch'): br+=1
        if op in SKIP: continue
        mult=1
        for j in body(k): mult*= (iters[j] if iters and j<len(iters) else 1)
        n+=1; dyn_n+=mult
        if op.startswith('OpImageSample'): tex+=1; dyn_tex+=mult
        if op=='OpExtInst':
            e=l.split('OpExtInst')[1].split()
            if len(e)>2 and e[2] in TRANS: tr+=1; dyn_tr+=mult
    # peak live values (scalar components), linear scan; a value used inside a loop it was defined before lives to the loop's end
    first={}; last={}; w={}
    for k,(op,l) in enumerate(lines):
        m=re.match(r'\s*(%\S+) = (Op\w+) (%\S+)', l)
        ids=re.findall(r'%[\w.]+', l)
        if m and op not in ('OpLabel','OpVariable','OpAccessChain','OpInBoundsAccessChain','OpSampledImage','OpImage'):
            first[m.group(1)]=k; w[m.group(1)]=width.get(m.group(3),0)
            uses=ids[2:]
        else: uses=ids
        for u in uses:
            if u in first:
                end=k
                for (a,b) in loop_spans:
                    if a<=k<b and first[u]<a: end=max(end,b)
                last[u]=max(last.get(u,0),end)
    ev=[0]*(len(lines)+2)
    for i,f in first.items():
        if i in last and last[i]>f: ev[f]+=w[i]; ev[last[i]]-=w[i]
    live=peak=0
    for x in ev: live+=x; peak=max(peak,live)
    return dict(instr=n, tex=tex, transc=tr, loops=loops, branches=br, bytes=os.path.getsize(spv), dyn_instr=dyn_n, dyn_tex=dyn_tex, dyn_transc=dyn_tr, live=peak)
res={'lib_generic':cost('lib_scene.frag',[]), 'lib_family':{}}
for i,name in enumerate(FAM): res['lib_family'][name]=dict(id=i, chain=CHAIN[name], **cost('lib_scene.frag',['-DWARLOK_FAMILY=%d'%i], ITER.get(i)))
res['pbr_plain']=cost('pbr_scene.frag',[]); res['pbr_cutout']=cost('pbr_scene.frag',['-DWARLOK_DISCARD'])
res['fx_quad']=cost('fx_quad.frag',[]); res['ghost_hand']=cost('ghost_hand.frag',[])
json.dump(res,open(os.path.join(OUT,'costs.json'),'w'),indent=1)
g=res['lib_generic']
print('| Shader | Instructions (static) | dynamic | Texture samples | Transcendental | Loops left | Branches | Peak live scalars | SPIR-V bytes | Shared module: compares before its code | Shared path (dynamic + 2 a compare) | Dispatch share |')
print('|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|')
print('| library, shared module (all 26 families) | %d | - | %d | %d | %d | %d | %d | %d | - | - | - |'%(g['instr'],g['tex'],g['transc'],g['loops'],g['branches'],g['live'],g['bytes']))
for k,v in res['lib_family'].items():
    sh=v['dyn_instr']+2*v['chain']
    print('| %s (%d) | %d | %d | %d | %d | %d | %d | %d | %d | %d | %d | %.1f %% |'%(k,v['id'],v['instr'],v['dyn_instr'],v['dyn_tex'],v['dyn_transc'],v['loops'],v['branches'],v['live'],v['bytes'],v['chain'],sh,100.0*2*v['chain']/sh))
for k in ('pbr_plain','pbr_cutout','fx_quad','ghost_hand'):
    v=res[k]; print('| %s | %d | %d | %d | %d | %d | %d | %d | %d | - | - | - |'%(k,v['instr'],v['dyn_instr'],v['tex'],v['transc'],v['loops'],v['branches'],v['live'],v['bytes']))
for mode in ('shared','family'):
    with open(os.path.join(OUT,'costs_%s.txt'%mode),'w') as f:
        for k,v in res['lib_family'].items():
            f.write('lib %d %g %g %g\n'%(v['id'], v['dyn_instr']+(2*v['chain'] if mode=='shared' else 0), v['dyn_tex'], v['dyn_transc']))
        for key,name in (('pbr_plain','pbr'),('fx_quad','fx'),('ghost_hand','hand')):
            v=res[key]; f.write('%s %g %g %g\n'%(name,v['dyn_instr'],v['dyn_tex'],v['dyn_transc']))
