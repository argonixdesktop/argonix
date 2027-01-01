#!/usr/bin/env python3
"""Generate build/build.ninja: everything of Argonix that is C and Objective-C, as one graph.

src/ grew from PureDarwin's Argon, linux/ is what Linux needs beside it. The programs in Rust are scripts/rust.sh's."""
import os, pathlib, re, shlex, shutil, subprocess, sys, hashlib

TOP = pathlib.Path(__file__).resolve().parent.parent
# the libraries a second time, for processors from about 2013 on (x86-64-v3): build/v3. The loader takes them by itself from
# lib/glibc-hwcaps where the processor has all they need. Both round alike, so that both draw the same
FAST = 'fast' in sys.argv[1:]
S, B = TOP, TOP/'build/v3' if FAST else TOP/'build'; D = B/'stage'
ORIGIN = '$$ORIGIN/../..' if FAST else '$$ORIGIN'
FW, U = S/'src/Frameworks', S/'src/Userspace/Argon'
INC, LIB = D/'include', D/'lib'

def pc(flag, *mods):
    return subprocess.check_output(['pkg-config', flag, *mods], text=True).strip()

def put(src, dst):
    """Copy when different, so unchanged headers do not trigger rebuilds."""
    dst.parent.mkdir(parents=True, exist_ok=True)
    data = src.read_bytes()
    if not dst.exists() or dst.read_bytes() != data:
        dst.write_bytes(data)

def headers(srcdir, name, recurse=True):
    for h in sorted((srcdir.rglob if recurse else srcdir.glob)('*.h')):
        put(h, INC/name/h.name)

for f in (S/'linux/objc-compat/include').rglob('*.h'):
    put(f, INC/'argon-compat'/f.relative_to(S/'linux/objc-compat/include'))
put(FW/'CoreFoundation/Base.subproj/SwiftRuntime/TargetConditionals.h', INC/'argon-compat/TargetConditionals.h')
headers(FW/'Foundation', 'Foundation')
headers(FW/'OpenGL/include/OpenGL', 'OpenGL', False)
headers(FW/'CoreVideo', 'CoreVideo', False)
headers(FW/'CoreAudio', 'CoreAudio', False)
headers(FW/'Carbon', 'Carbon', False)
headers(S/'src/Libraries/CoreServices/include/CoreServices', 'CoreServices', False)
headers(S/'linux/iokit/include/IOKit', 'IOKit', False)
for f in 'Onyx2D CoreGraphics CoreText QuartzCore AppKit WindowServer ApplicationServices'.split():
    headers(FW/f, f)

out = []
w = out.append
ACFLAGS = '-fobjc-runtime=gnustep-2.2 -fblocks -fno-objc-arc -fPIC -fno-omit-frame-pointer ' + os.environ.get('ARGON_OPT', '-O2 -gline-tables-only') + ' ' + (HARD := os.environ.get('ARGON_HARD', 
    # old code counts on what C leaves open, -O2 must not make use of that. The rest stops a mistake before it is made use of
    '-fwrapv -fno-strict-aliasing -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3 -fstack-protector-strong -fstack-clash-protection' + (' -fcf-protection' if os.uname().machine == 'x86_64' else '')))
# CachyOS's own startup objects mark every program as one for x86_64_v3, those of Arch in build/crt (deps.sh) do not.
# The same goes for libgcc.a, its 128 bit division stopped older processors
if not os.path.exists(f'{TOP}/build/crt/libgcc.a'): sys.exit('build/crt is missing: scripts/deps.sh fetches it')
if FAST: HARD += ' -march=x86-64-v3 -ffp-contract=off'; ACFLAGS += ' -march=x86-64-v3 -ffp-contract=off'
HARDLD = f'-B{TOP}/build/crt -L{TOP}/build/crt -Wl,-z,relro,-z,now,-z,noexecstack'
DEFS = '-D__PUREDARWIN__=1 -DARGON_LIBOBJC2=1 -D_GNU_SOURCE'
SYS = pc('--cflags', *'freetype2 fontconfig libpng libjpeg libtiff-4 wayland-client xkbcommon libxml-2.0 libffi egl gl'.split())
fcinc = pc('--variable=includedir', 'fontconfig') + '/fontconfig'
base = (f'{ACFLAGS} {DEFS} -DDEPLOYMENT_RUNTIME_OBJC=1 -DINCLUDE_OBJC=1 -include argon-darwin.h -I{INC}/argon-compat '
        f'-I{INC} -I{INC}/Foundation -I{D}/objc/include -Wno-everything -Werror=shadow-ivar -Werror=implicit-function-declaration -Werror=int-conversion {SYS} -I{fcinc}')
L = f'-L{LIB} -L{D}/objc/lib -Wl,-rpath-link,{LIB}'
core = '-lFoundation -lCoreFoundation -largonobjc -lobjc -ldispatch -lm -lpthread'

w(f'''ninja_required_version = 1.10
base = {base}
rule objc
  command = ccache clang -x $lang $base $extra -MMD -MF $out.d -c $in -o $out
  depfile = $out.d
  deps = gcc
  description = CC $out
rule so
  command = clang -shared {HARDLD} -Wl,-soname,$soname -Wl,-rpath,'{ORIGIN}' -o $out $objs {L} $libs -Wl,--no-undefined
  description = LINK $out
rule exe
  command = clang -pie {HARDLD} -o $out $objs {L} -Wl,-rpath,'$rpath' $libs
  description = LINK $out
rule run
  command = $cmd
  description = $desc
  restat = 1
''')

def objs(name, d, srcs, extra='', order=''):
    r = []
    for s in srcs:
        p = pathlib.Path(s) if str(s).startswith('/') else d/s
        rel = str(s).lstrip('/').replace('/', '_')
        o = f'{B}/obj/{name}/{rel}.o'
        w(f'build {o}: objc {p} || {order or f"{B}/cf.stamp"}')
        w(f'  lang = {"c" if p.suffix == ".c" else "objective-c"}')
        if extra: w(f'  extra = {extra}')
        r.append(o)
    return r

libs_built = []
def lib(name, o, libs, extra_dep=''):
    deps = [f'{LIB}/lib{l[2:]}.so' for l in libs.split() if f'{LIB}/lib{l[2:]}.so' in libs_built]
    t = f'{LIB}/lib{name}.so'
    w(f'build {t}: so {" ".join(o)} | {" ".join(deps)} {extra_dep}')
    w(f'  objs = {" ".join(o)}\n  soname = lib{name}.so\n  libs = {libs}')
    libs_built.append(t)

# libobjc2, from GNUstep
w(f'build {D}/objc/lib/libobjc.so: run\n  desc = libobjc2\n  cmd = cmake -S {S}/src/ThirdParty/libobjc2 -B {B}/libobjc2 -G Ninja '
  f'-DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_OBJC_COMPILER=clang -DCMAKE_OBJCXX_COMPILER=clang++ '
  f'-DGNUSTEP_INSTALL_TYPE=NONE -DTESTS=OFF "-DCMAKE_SHARED_LINKER_FLAGS={HARDLD}" -DCMAKE_INSTALL_PREFIX={D}/objc -DCMAKE_INSTALL_LIBDIR=lib '
  f'> {B}/libobjc2.log 2>&1 && ninja -C {B}/libobjc2 install >> {B}/libobjc2.log 2>&1 && mkdir -p {LIB} && cp -a {D}/objc/lib/libobjc.so* {LIB}/ || (tail -40 {B}/libobjc2.log; false)')
OBJ = f'{D}/objc/lib/libobjc.so'

oc = S/'linux/objc-compat'
o = []
for s in sorted(p.name for p in oc.glob('*.[cm]')):
    t = f'{B}/obj/argonobjc/{s}.o'
    w(f'build {t}: objc {oc/s} || {OBJ}\n  lang = {"c" if s.endswith(".c") else "objective-c"}')
    w(f'  base = {ACFLAGS} -DARGON_LIBOBJC2=1 -I{oc}/include -I{D}/objc/include')
    o.append(t)
lib('argonobjc', o, '-lobjc -ldl -ldispatch', OBJ)
w(f'build {LIB}/libargonnotify.a: run {B}/obj/argonobjc/notify-compat.c.o\n  desc = AR notify\n  cmd = rm -f {LIB}/libargonnotify.a && ar rcs {LIB}/libargonnotify.a {B}/obj/argonobjc/notify-compat.c.o')

# CoreFoundation has its own CMake build
cff = (f'-I{INC}/argon-compat -I{D}/cfheaders -I{D}/objc/include -fobjc-runtime=gnustep-2.2 -fblocks -DDEPLOYMENT_RUNTIME_OBJC=1 '
       f'-DINCLUDE_OBJC=1 -DARGON_LIBOBJC2=1 -D_GNU_SOURCE {HARD}')
for h in (FW/'Foundation').rglob('*.h'):
    put(h, D/'cfheaders/Foundation'/h.name)
cfsrc = ' '.join(str(p) for p in sorted((FW/'CoreFoundation').rglob('*')) if p.suffix in ('.c', '.m', '.h', '.txt', '.S'))
ld = f'-L{LIB} -L{D}/objc/lib'
w(f'build {B}/cf.stamp: run {cfsrc} | {LIB}/libargonobjc.so\n  desc = CoreFoundation\n  cmd = cmake -S {FW}/CoreFoundation -B {B}/cf -G Ninja '
  f'-DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_OBJC_COMPILER=clang -DCMAKE_ASM_COMPILER=clang -DBUILD_SHARED_LIBS=ON '
  f'"-DCMAKE_C_FLAGS={cff}" "-DCMAKE_OBJC_FLAGS={cff} -fno-objc-arc" "-DCMAKE_EXE_LINKER_FLAGS=-lobjc {ld} -largonobjc" '
  f'"-DCMAKE_SHARED_LINKER_FLAGS={HARDLD} {ld} -largonobjc -lobjc -ldispatch -licui18n -licuuc -licudata -luuid -Wl,--no-undefined" '
  f'> {B}/cf.log 2>&1 && ninja -C {B}/cf >> {B}/cf.log 2>&1 && mkdir -p {INC}/CoreFoundation && '
  f'cp -a {B}/cf/CoreFoundation.framework/Headers/. {B}/cf/CoreFoundation.framework/PrivateHeaders/. {INC}/CoreFoundation/ && '
  f'cp -a {B}/cf/CoreFoundation.framework/libCoreFoundation.so {LIB}/ && patchelf --set-rpath \'{ORIGIN}\' {LIB}/libCoreFoundation.so '
  f'&& touch {B}/cf.stamp || (grep -E "error|undefined" -A3 {B}/cf.log | head -60; tail -20 {B}/cf.log; false)')

srcs = (FW/'Foundation/SOURCES').read_text().split()
skip = {'RunLoop.subproj/NSPort', 'RunLoop.subproj/NSPortMessage', 'URL.subproj/NSNetServices'}
F = objs('Foundation', FW/'Foundation', [s + '.m' for s in srcs if s not in skip] + ['String.subproj/NSConstantString.m'], '-DNSBUILDINGFOUNDATION=1')
CF = f'{B}/cf.stamp'
lib('Foundation', F, f'-lCoreFoundation -largonobjc -lobjc -ldispatch {pc("--libs", "libxml-2.0", "libffi", "icu-uc", "icu-i18n")} -lpthread -luuid -lm', CF)

def ms(d, skip=()): return sorted(p.name for p in d.glob('*.m') if p.name not in skip)
lib('IOKit', objs('IOKit', S/'linux/iokit', ['IOKit.c']), '-lCoreFoundation -lpthread', CF)
lib('CoreAudio', objs('CoreAudio', S/'linux/coreaudio', ['CoreAudio.c']), f'-lCoreFoundation -lobjc -ldispatch -lpthread {pc("--libs", "libpulse")}', CF)
lib('Onyx2D', objs('Onyx2D', FW/'Onyx2D', ms(FW/'Onyx2D')), f'{core} {pc("--libs", *"freetype2 fontconfig libpng libjpeg libtiff-4".split())} -lz')
lib('CoreGraphics', objs('CoreGraphics', FW/'CoreGraphics', ms(FW/'CoreGraphics', ('CGLPixelSurface.m', 'CGDirectDisplay.m', 'KTFont+PDF.m'))), f'-lOnyx2D {core}')
lib('Carbon', objs('Carbon', FW/'Carbon', ['Carbon.c', 'KeyLayouts.c']), f'-lCoreGraphics -lCoreServices {core}')
lib('CoreText', objs('CoreText', FW/'CoreText', ms(FW/'CoreText'), pc('--cflags', 'harfbuzz', 'fribidi') + ' -DU_DISABLE_RENAMING=0'), f'-lCoreGraphics -lOnyx2D {core} {pc("--libs", *"harfbuzz fribidi freetype2 fontconfig icu-uc icu-i18n".split())}')
lib('CGL', objs('CGL', FW/'OpenGL', ['CGL.c', 'GLITable.c'], '-DPD_CGL_USE_EGL'), f'{pc("--libs", "gl")} -lCoreFoundation -lpthread', CF)
lib('CoreVideo', objs('CoreVideo', FW/'CoreVideo', ['CVDisplayLink.m']), f'-lCGL -lCoreGraphics {core}')
lib('CoreServices', objs('CoreServices', S/'src/Libraries/CoreServices', sorted(p.name for p in (S/'src/Libraries/CoreServices').glob('*.c')
    # Carbon resource, component and FSEvents calls, which only Mac binaries make
    if p.name not in ('CarbonCoreExtras.c', 'ComponentManager.c', 'FSEvents.c')), '-include argon-files.h'), f'{core} {pc("--libs", "icu-uc", "icu-i18n")}')
lib('QuartzCore', objs('QuartzCore', FW/'QuartzCore', ms(FW/'QuartzCore')), f'-lCoreVideo -lCGL -lCoreText -lCoreGraphics -lOnyx2D {core} {pc("--libs", "egl", "gl")}')

wp = pathlib.Path(pc('--variable=pkgdatadir', 'wayland-protocols'))
def protocol(xml, name, d):
    d.mkdir(parents=True, exist_ok=True)
    h, c = d/f'{name}-client-protocol.h', d/f'{name}-protocol.c'
    if not c.exists() or c.stat().st_mtime < xml.stat().st_mtime:
        subprocess.check_call(['wayland-scanner', 'client-header', xml, h])
        subprocess.check_call(['wayland-scanner', 'private-code', xml, c])
    return str(c)
ws = B/'gen/ws'
wsrc = [protocol(x, n, ws) for x, n in (
    (wp/'stable/xdg-shell/xdg-shell.xml', 'xdg-shell'), (wp/'stable/linux-dmabuf/linux-dmabuf-v1.xml', 'linux-dmabuf-v1'),
    (wp/'staging/alpha-modifier/alpha-modifier-v1.xml', 'alpha-modifier-v1'),
    (FW/'WindowServer/wlr-layer-shell-unstable-v1.xml', 'wlr-layer-shell-unstable-v1'),
    (FW/'WindowServer/wlr-output-management-unstable-v1.xml', 'wlr-output-management-unstable-v1'),
    (FW/'WindowServer/pd-window-position-v1.xml', 'pd-window-position-v1'),
    (FW/'WindowServer/pd-surface-host-v1.xml', 'pd-surface-host-v1'),
    (wp/'unstable/pointer-constraints/pointer-constraints-unstable-v1.xml', 'pointer-constraints-unstable-v1'),
    (wp/'unstable/relative-pointer/relative-pointer-unstable-v1.xml', 'relative-pointer-unstable-v1'),
    (wp/'unstable/xdg-output/xdg-output-unstable-v1.xml', 'xdg-output-unstable-v1'),
    (wp/'unstable/xdg-decoration/xdg-decoration-unstable-v1.xml', 'xdg-decoration-unstable-v1'),
    (wp/'staging/xdg-activation/xdg-activation-v1.xml', 'xdg-activation-v1'),
    (wp/'staging/ext-session-lock/ext-session-lock-v1.xml', 'ext-session-lock-v1'),
    (wp/'staging/ext-background-effect/ext-background-effect-v1.xml', 'ext-background-effect-v1'))]
wl = pc('--libs', 'wayland-client', 'wayland-cursor', 'xkbcommon')
lib('WindowServer', objs('WindowServer', FW/'WindowServer', ['rpc_wayland.c'] + wsrc, f'-I{ws}'), f'-lCoreGraphics -lCoreFoundation {wl} {core}')
ak = sorted(str(p.relative_to(FW/'AppKit')) for p in (FW/'AppKit').rglob('*.m') if 'CoreData_/' not in str(p))
lz = [str(S/'src/ThirdParty/lzfse/src'/f'{n}.c') for n in 'lzfse_decode lzfse_decode_base lzfse_fse lzvn_decode_base lzfse_encode lzfse_encode_base lzvn_encode_base'.split()]
allfw = '-lWindowServer -lQuartzCore -lCoreVideo -lCGL -lCoreServices -lCoreText -lCoreGraphics -lOnyx2D'
lib('AppKit', objs('AppKit', FW/'AppKit', ak + lz, f'-I{S}/src/ThirdParty/lzfse/src'), f'{allfw} {core} {pc("--libs", *"egl gl wayland-client wayland-cursor xkbcommon fontconfig freetype2 zlib".split())}')
# what AppKit looks up in its own bundle: translations, key bindings, control images, the colour picker's pictures
akres = LIB/'AppKit.framework/Resources'; akres.mkdir(parents=True, exist_ok=True)
shutil.copy(FW/'AppKit/Info.plist', akres)
for d in (FW/'AppKit').glob('*.lproj'):
    shutil.copytree(d, akres/d.name, dirs_exist_ok=True)
for r in (FW/'AppKit').rglob('*'):
    if r.suffix in ('.keyBindings', '.tiff', '.tif', '.png', '.pdf', '.plist', '.txt') and r.name not in ('Info.plist', 'CMakeLists.txt') and '.lproj' not in str(r):
        shutil.copy(r, akres/r.name)

# compositor: neuwld and neuswc are Meson projects, pdwm is Argon's policy on top
W = D/'wm'
mes = sorted(str(p) for t in ('neuwld', 'neuswc') for p in (S/'src/ThirdParty'/t).rglob('*') if p.is_file() and p.suffix in ('.c', '.h', '.xml', '.build', '.options'))
mes += [str(S/"linux/controlcenter/GlassBlur.h"), str(S/"linux/input/InputConf.h")]
notify = f'-Wl,--push-state,--whole-archive {LIB}/libargonnotify.a -Wl,--pop-state -lobjc -ldispatch'
opts = os.environ.get('NEUSWC_OPTS', '-Dvideo=drm -Dinput=libinput -Dxwayland=enabled -Dlibseat=enabled -Dgpu=true')
wopts = os.environ.get('NEUWLD_OPTS', '-Dgpu=enabled -Ddoxygen=disabled')
# meson takes flags from the environment only the first time: others get folders of their own
wmflags = hashlib.sha256(repr((HARD, HARDLD, notify, opts, wopts)).encode()).hexdigest()[:8]
WLD, SWC = B/f'neuwld-{wmflags}', B/f'neuswc-{wmflags}'
w(f'build {B}/wm.stamp: run {" ".join(mes)} | {LIB}/libargonnotify.a {OBJ}\n  desc = neuwld, neuswc\n  cmd = ( '
  f'export CC=clang LD_LIBRARY_PATH={LIB} PKG_CONFIG_PATH={W}/lib/pkgconfig; R=; [ -d {WLD}/meson-info ] && R=--reconfigure; '
  f'CFLAGS="{HARD}" LDFLAGS="{HARDLD}" meson setup $$R {WLD} {S}/src/ThirdParty/neuwld --prefix {W} --libdir lib --buildtype debugoptimized {wopts} && ninja -C {WLD} install && '
  f'R=; [ -d {SWC}/meson-info ] && R=--reconfigure; '
  f'CFLAGS="{HARD} -I{INC}/argon-compat" LDFLAGS="{HARDLD} -L{D}/objc/lib {notify}" '
  f'meson setup $$R {SWC} {S}/src/ThirdParty/neuswc --prefix {W} --libdir lib --buildtype plain -Doptimization=2 -Ddebug=true {opts} && ninja -C {SWC} install && '
  f'cp -a {W}/lib/lib*.so* {LIB}/ && patchelf --set-rpath \'{ORIGIN}\' {LIB}/libswc.so && '
  f'mkdir -p {D}/bin && cp -a {W}/bin/swc-launch {D}/bin/ '
  f') > {B}/wm.log 2>&1 && touch {B}/wm.stamp || (grep -E "error|ERROR|undefined" -A4 {B}/wm.log | head -80; false)')
w(f'build {D}/bin/neuswc: run {U}/pdwm/pdwm.c | {B}/wm.stamp\n  desc = pdwm\n  cmd = clang -pie -fPIE {HARD} {HARDLD} -O2 -g -fno-omit-frame-pointer -o {D}/bin/neuswc {U}/pdwm/pdwm.c -I{W}/include '
  f'-L{LIB} -lswc {notify} -rdynamic -Wl,-rpath-link,{LIB} -Wl,-rpath,\'$$ORIGIN/../lib\' {pc("--cflags", "--libs", "wayland-server", "xkbcommon")}')

apps = []
SOURCE = 'https://github.com/argonixdesktop/argonix'
wifi = S/'src/Userspace/CLI/Network/wifiutil'
def bundle(where, plist, called=None):
    exe = re.search(r'<key>CFBundleExecutable</key>\s*<string>(.*?)</string>', plist.read_text()).group(1)
    c = D/where/f'{called or exe}.app/Contents'
    res = c/'Resources'; res.mkdir(parents=True, exist_ok=True)
    shutil.copy(plist, c/'Info.plist')
    if called:
        # what they open is in packaging/argon/*.desktop, there the choice of the person counts, and other programs find them too
        (c/'Info.plist').write_text(re.sub(r'\t<key>CFBundleDocumentTypes</key>\n\t<array>.*?\n\t</array>\n', '', plist.read_text(), flags=re.S))
    for l in plist.parent.glob('*.lproj'): shutil.copytree(l, res/l.name, dirs_exist_ok=True)
    return exe, c, res
def app(name, where, extra=(), libs='', cflags='', sources=None, plist=None, called=None):
    if da in (sources or extra):
        cflags += ' ' + pc('--cflags', 'librsvg-2.0')
    # sources: when several programs share a directory
    plist = plist or U/name/'Info.plist'
    exe, c, res = bundle(where, plist, called)
    if (U/name/'Resources').is_dir(): shutil.copytree(U/name/'Resources', res, dirs_exist_ok=True)
    o = objs('app-' + name, U/name if sources is None else sources[0].parent, [str(e) for e in sources] if sources else sorted(p.name for p in (U/name).glob('*.m')) + [str(e) for e in extra],
             f'-DARGON_DARWIN_STATFS -I{INC}/AppKit -I{wifi} {cflags}')
    t = f'{c}/MacOS/{exe}'.replace(' ', '$ ')
    depth = '../' * (len(pathlib.Path(where).parts) + 3)
    w(f'build {t}: exe {" ".join(o)} | {" ".join(libs_built)}\n  objs = {" ".join(o)}\n  rpath = $$ORIGIN/{depth}lib')
    w(f'  libs = -Wl,--no-as-needed -largonobjc -Wl,--as-needed -lAppKit {allfw} -lIOKit {core} {libs}')
    apps.append(t)
CS, UT = 'System/Library/CoreServices', 'Applications/Utilities'
da, gc = S/'linux/desktop-apps/ArgonDesktopApps.m', S/'linux/gpu/argon_gpu.c'
nm = [S/'linux/pdwifi-nm.c', wifi/'PDWiFiUI.m']
app('Calculator', 'Applications')
app('Finder', CS, [S/'linux/pdai-linux.c', S/'linux/finder/filewalk.c', S/'linux/finder/FinderOpen.m', S/'linux/finder/FinderHistory.m', S/'linux/finder/FinderNetwork.m', S/'linux/finder/FinderShare.m', S/'linux/print/PrintFiles.m', da, gc], libs='-lsystemd',
    cflags=f'-DARGON_FINDER_SERVICES -I{U}/Finder -I{S}/linux/desktop-apps -I{S}/linux/gpu -I{S}/linux/finder -I{S}/linux/print -I{U}/Dock -I{U}/AppInstall')
app('Dock', CS, [da, gc, U/'loginwindow/LoginStyle.m'], cflags=f'-I{S}/linux/gpu -I{S}/linux/desktop-apps -I{U}/loginwindow -I{U}/MenuBar -I{S}/linux/controlcenter'); app('SystemInformation', UT)
app('Terminal', UT, libs='-lvterm')
app('Screenshot', UT, [U/'UtilityKit/PDUtility.m'], cflags=f'-I{U}/UtilityKit')
PDU = [U/'UtilityKit/PDUtility.m']
pf = S/'linux/print/PrintFiles.m'
app('TextEditor', 'Applications', PDU + [pf], cflags=f'-I{U}/UtilityKit -I{S}/linux/print', called='Text Editor')
app('ImageViewer', 'Applications', PDU + [pf], cflags=f'-I{U}/UtilityKit -I{S}/linux/print', called='Image Viewer')
app('Disks', UT, PDU, cflags=f'-I{U}/UtilityKit -I{S}/linux/disks')
app('Logs', UT, PDU, cflags=f'-I{U}/UtilityKit -I{S}/linux/logs', libs='-lsystemd')
mo = S/'linux/monitor'
app('SystemMonitor', UT, [], '-lsystemd', f'-I{mo} -I{S}/linux/gpu -I{S}/linux/desktop-apps', sources=[mo/'main.m', mo/'MonitorView.m', mo/'sysstat.c', mo/'units.c', da, gc], plist=mo/'Info.plist')
ma = S/'linux/mail/app'
# the program itself is linux/rust/apps, stage.sh puts it in
bundle('Applications', ma/'Info.plist')
ka = S/'linux/calendar/app'
app('Calendar', 'Applications', [], '', f'-I{ka} -I{ma} -I{U}/UtilityKit', sources=[*sorted(ka.glob('*.m')), *(ma/f'{n}.m' for n in ('Common', 'Client', 'Accounts')), U/'UtilityKit/PDUtility.m'], plist=ka/'Info.plist')
ins = S/'linux/installer'
app('InstallArgonix', 'Applications', [], '-lsystemd', f'-I{U}/UtilityKit', sources=[ins/'main.m', U/'UtilityKit/PDUtility.m', *nm], plist=ins/'Info.plist')
cc = S/'linux/controlcenter'
controls = sorted(cc.glob('*.m')) + sorted((cc/'modules').glob('*.m')) + [cc/'ccbus.c']
app('MenuBar', CS, nm + controls + [da, gc, S/'linux/mail/MailSearch.m', S/'linux/keys/MediaKeys.m', S/'linux/power/PowerDialog.m', S/'linux/rfkill/rfkill.c', U/'Settings/SoundPane.m', S/'linux/fans/fans.c'],
    f'-lCoreAudio -lsystemd -ldl {pc("--libs", "gio-2.0")}',
    f'{pc("--cflags", "gio-2.0")} -I{cc} -I{S}/linux/fans -I{S}/linux/mail -I{U}/MenuBar -I{S}/linux/keys -I{S}/linux/power -I{S}/linux/rfkill -I{S}/linux/update -I{U}/Settings -I{S}/linux/lock -I{S}/linux/gpu -I{S}/linux/desktop-apps -I{S}/linux/notifications')
nc = S/'linux/notifications'
app('NotificationCenter', CS, [], '-lsystemd', f'-I{nc} -I{S}/linux/mail -I{S}/linux/controlcenter -I{S}/linux/gpu -I{S}/linux/desktop-apps -I{U}/MenuBar',
    sources=[nc/'NotificationCenter.m', nc/'bus.c', U/'MenuBar/CalendarMenu.m', S/'linux/mail/MailSearch.m', *nm, da, gc], plist=nc/'Info.plist')
aa = S/'linux/assistant/app'
app('Assistant', CS, [], '', f'-I{aa} -I{cc} -I{S}/linux/gpu -I{S}/linux/desktop-apps', sources=[*sorted(aa.glob('*.m')), da, gc], plist=aa/'Info.plist')
app('Settings', 'Applications', nm + [U/'Finder/FinderView.m', S/'linux/finder/filewalk.c', S/'linux/pdai-linux.c', S/'linux/pdsys-linux.c', U/'Settings/amdgpu_ids.c', S/'linux/accounts/pdaccounts-linux.c', S/'linux/bluetooth/bt.c', S/'linux/rfkill/rfkill.c', S/'linux/fans/fans.c', da, gc], f'-lCoreAudio -lCarbon -lsystemd -lcrypt {pc("--libs", "gio-2.0")}',
    f'{pc("--cflags", "gio-2.0")} -DARGONIX_SOURCE=@\\"{SOURCE}\\" -I{S}/linux/settings -I{S}/linux/bluetooth -I{S}/linux/rfkill -I{S}/linux/fans -I{S}/linux/input -DARGON_PICTURE_PICKER -I{S}/linux/finder -I{U}/AppInstall -I{cc} -I{U}/Settings -I{U}/MenuBar -I{U}/loginwindow -I{U}/Dock -I{nc} -I{S}/linux/lock -I{S}/linux/displays -I{S}/linux/desktop-apps -I{S}/linux/gpu')
wn = S/'linux/whatsnew'
app('WhatsNew', CS, [], '', f'-I{U}/UtilityKit', sources=[wn/'main.m', U/'UtilityKit/PDUtility.m'], plist=wn/'Info.plist')
fb = S/'linux/feedback'
app('Feedback', UT, [], '', f'-I{U}/UtilityKit', sources=[fb/'main.m', U/'UtilityKit/PDUtility.m'], plist=fb/'Info.plist')
an = S/'linux/android'
app('AndroidInstaller', CS, [], '', f'-I{U}/UtilityKit', sources=[an/'main.m', U/'UtilityKit/PDUtility.m'], plist=an/'Info.plist')
fq = S/'linux/forcequit'
app('ForceQuit', CS, [], '', f'-I{fq} -I{U}/UtilityKit', sources=[fq/'main.m', fq/'ForceQuit.m', U/'UtilityKit/PDUtility.m'], plist=fq/'Info.plist')
app('SecurityAgent', CS, sources=[U/'loginwindow/SecurityAgent.m', U/'loginwindow/LoginStyle.m'], plist=U/'loginwindow/SecurityAgent-Info.plist', cflags=f'-I{U}/loginwindow')
app('loginwindow', CS, [], '', f'-I{S}/linux/login -I{S}/linux/lock -I{U}/Dock', sources=[U/'loginwindow/main.m', U/'loginwindow/LoginStyle.m'])
g = B/'gen/lock'
app('LockScreen', CS, [], '-lsystemd -lpam -lwayland-client', f'-I{S}/linux/lock -I{g} -I{U}/loginwindow -I{U}/Dock',
    sources=[S/'linux/lock/LockScreen.m', S/'linux/lock/system.c', U/'loginwindow/LoginStyle.m', protocol(wp/'staging/ext-idle-notify/ext-idle-notify-v1.xml', 'ext-idle-notify-v1', g)],
    plist=S/'linux/lock/Info.plist')
g = B/'gen/pddecor'
app('pddecor', CS, [protocol(S/'src/ThirdParty/neuswc/protocol/pd-decoration-v1.xml', 'pd-decoration-v1', g), da, gc], '-lwayland-client', f'-I{S}/linux/gpu -I{g} -I{S}/linux/desktop-apps')

w(f'build {D}/bin/argon-gpu: run {S}/linux/gpu/argon-gpu.c {gc} | {S}/linux/gpu/argon_gpu.h\n  desc = argon-gpu\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {D}/bin/argon-gpu {S}/linux/gpu/argon-gpu.c {gc}')
w(f'build {D}/bin/argon-polkit-agent: run {S}/linux/accounts/argon-polkit-agent.c\n  desc = argon-polkit-agent\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {D}/bin/argon-polkit-agent {S}/linux/accounts/argon-polkit-agent.c {pc("--cflags", "--libs", "polkit-agent-1", "gio-unix-2.0")}')
w(f'build {D}/bin/argon-displays: run {S}/linux/displays/argon-displays.c {FW}/WindowServer/rpc_displays.h | {" ".join(libs_built)}\n  desc = argon-displays\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -I{FW} -o {D}/bin/argon-displays {S}/linux/displays/argon-displays.c -L{D}/lib -Wl,-rpath,\'$$ORIGIN/../lib\' -Wl,-rpath-link,{D}/lib -lWindowServer -lm')
w(f'build {D}/bin/argon-fans: run {S}/linux/fans/argon-fans.c {S}/linux/fans/fans.c | {S}/linux/fans/fans.h\n  desc = argon-fans\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -Wall -O2 -o {D}/bin/argon-fans {S}/linux/fans/argon-fans.c {S}/linux/fans/fans.c -ldl')
w(f'build {D}/bin/argonix-update-notify: run {S}/linux/update/argonix-update-notify.c\n  desc = argonix-update-notify\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {D}/bin/argonix-update-notify {S}/linux/update/argonix-update-notify.c {pc("--cflags", "--libs", "libsystemd")}')
w(f'build {D}/bin/argonix-volumes: run {S}/linux/volumes/argonix-volumes.c\n  desc = argonix-volumes\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {D}/bin/argonix-volumes {S}/linux/volumes/argonix-volumes.c {pc("--cflags", "--libs", "libsystemd")}')
w(f'build {D}/bin/argon-screen-hold: run {S}/linux/login/argon-screen-hold.c\n  desc = argon-screen-hold\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {D}/bin/argon-screen-hold {S}/linux/login/argon-screen-hold.c {pc("--cflags", "--libs", "libdrm", "libsystemd")}')
w(f'build {D}/bin/argonix-voice: run {S}/linux/assistant/argonix-voice.c {S}/linux/assistant/sherpa-onnx.h {S}/linux/assistant/argonix-mics.h\n  desc = argonix-voice\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {D}/bin/argonix-voice {S}/linux/assistant/argonix-voice.c {pc("--cflags", "--libs", "libpulse-simple")} -lm')
w(f'build {LIB}/argonix-mic.so: run {S}/linux/assistant/argonix-mic.c {S}/linux/assistant/argonix-mics.h {S}/linux/assistant/sherpa-onnx.h\n  desc = argonix-mic.so\n  cmd = clang -std=gnu17 -shared -fPIC -fvisibility=hidden {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -o {LIB}/argonix-mic.so {S}/linux/assistant/argonix-mic.c -lm -ldl')
g = B/'gen/tablet'
tab = [protocol(S/'src/ThirdParty/neuswc/protocol/pd-tablet-v1.xml', 'pd-tablet-v1', g), protocol(FW/'WindowServer/wlr-layer-shell-unstable-v1.xml', 'wlr-layer-shell-unstable-v1', g), protocol(wp/'stable/xdg-shell/xdg-shell.xml', 'xdg-shell', g)]
w(f'build {D}/bin/argonix-tablet: run {S}/linux/tablet/argonix-tablet.c {" ".join(tab)}\n  desc = argonix-tablet\n  cmd = clang -std=gnu17 -pie -fPIE {HARD} {HARDLD} -D_GNU_SOURCE -Wall -O2 -I{g} -o {D}/bin/argonix-tablet {S}/linux/tablet/argonix-tablet.c {" ".join(tab)} {pc("--cflags", "--libs", "cairo", "xkbcommon", "wayland-client")} -lm')
tools = [f'{D}/bin/argonix-tablet', f'{D}/bin/argonix-voice', f'{LIB}/argonix-mic.so', f'{D}/bin/argon-screen-hold', f'{D}/bin/argonix-volumes', f'{D}/bin/argonix-update-notify', f'{D}/bin/argon-fans', f'{D}/bin/argon-displays', f'{D}/bin/argon-gpu', f'{D}/bin/argon-polkit-agent']
w(f'build frameworks: phony {" ".join(libs_built)}')
w(f'build wm: phony {D}/bin/neuswc')
w(f'build libraries: phony frameworks {B}/wm.stamp')
w(f'build apps: phony {" ".join(apps + tools)}')
w('build all: phony frameworks wm apps\ndefault all')
(B/'build.ninja').write_text('\n'.join(out) + '\n')
print(f'configured: {len(libs_built)} libraries, {len(apps)} apps')
