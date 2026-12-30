# Android syntax check for engine sources, without a full APK build.
# Run from the repo root: python3 engine/tools/ndk_syntax_check.py game/duel_hands.cpp xr/hand_filter.cpp ...
# (paths relative to engine/). It reuses the pico release build's compile_commands.json (engine/android/app/.cxx, made by
# engine/tools/build_android.sh pico) and the desktop build's generated shader header (engine/build/render/generated); a file
# the Android build has not compiled yet borrows a sibling's flags. Prints "ALL OK 0" when every file passes.
import json,subprocess,shlex,sys,os
root=os.getcwd()
cc=json.load(open('engine/android/app/.cxx/tools/picoRelease/arm64-v8a/compile_commands.json'))
gen=os.path.join(root,'engine/build/render/generated')
bad=0
for name in sys.argv[1:]:
    full=os.path.join(root,'engine',name)
    m=[x for x in cc if x['file'].endswith('/'+name)]
    borrowed=''
    if m: e=m[0]
    else:
        d=os.path.dirname(name)
        sib=[x for x in cc if os.path.dirname(x['file']).endswith('/'+d)]
        if not sib: print(name,'no sibling command'); bad+=1; continue
        e=sib[0]; borrowed=' (borrowed '+os.path.basename(e['file'])+')'
    args=shlex.split(e.get('command') or ' '.join(e['arguments']))
    out=[];skip=False
    for a in args:
        if skip: skip=False; continue
        if a=='-o': skip=True; continue
        if a=='-c': continue
        if a==e['file']: a=full
        out.append(a)
    out.insert(1,'-I'+gen)
    r=subprocess.run(out+['-fsyntax-only'],cwd=e['directory'],capture_output=True,text=True)
    errs=[l for l in (r.stdout+r.stderr).splitlines() if 'error' in l]
    print(name,'exit',r.returncode,borrowed)
    if r.returncode: bad+=1; print('\n'.join(errs[:8]))
print('FAILED' if bad else 'ALL OK', bad)
