#!/usr/bin/env python3
"""Minimal MSBuild (.vcxproj) evaluator -> ninja, for cross-building OGSR with clang-cl on Linux.

Usage: vcx2ninja.py <solution_dir> <out_dir> <proj.vcxproj> [...]
Produces <out_dir>/build.ninja and <out_dir>/projects.json
"""
import json, os, re, sys, ntpath, shlex
import xml.etree.ElementTree as ET

NS = '{http://schemas.microsoft.com/developer/msbuild/2003}'
CONFIG, PLATFORM = 'Release', 'x64'
EXCLUDE = {'BCDirectCompute.cpp', 'DirectXTexCompressGPU.cpp'}

def win2unix(p):
    return p.replace('\\', '/')

def norm(p):
    p = win2unix(p)
    p = re.sub(r'/+', '/', p)
    return os.path.normpath(p) if p else p


class Proj:
    def __init__(self, path, sln, env):
        self.path = os.path.abspath(path)
        self.dir = os.path.dirname(self.path)
        self.name = os.path.splitext(os.path.basename(path))[0]
        self.props = dict(env)
        self.props.update({
            'Configuration': CONFIG, 'Platform': PLATFORM, 'PlatformShortName': 'x64', 'PlatformTarget': 'x64',
            'SolutionDir': sln.rstrip('/') + '/', 'ProjectDir': self.dir + '/', 'ProjectName': self.name,
            'MSBuildProjectDirectory': self.dir, 'MSBuildThisFileDirectory': self.dir + '/',
            'VCTargetsPath': '/nonexistent', 'UserRootDir': '/nonexistent', 'VisualStudioVersion': '17.0',
            'TargetExt': '', 'Configuration_GA': '',
        })
        self.itemdefs = {}  # kind -> {meta: value}
        self.items = []     # (kind, include, meta, cond_ok)
        self.refs = []
        self.pending = []
        self.load(self.path)
        self.materialize()
        self.props.setdefault('TargetName', self.name)

    # ---------- expansion / conditions ----------
    def expand(self, s, meta=None, thisdir=None):
        if s is None:
            return ''
        def fn_call(m):
            name, func, arg = m.group(1), m.group(2), m.group(3)
            v = self.props.get(name, '')
            if func == 'Contains':
                return 'true' if arg in v else 'false'
            if func == 'StartsWith':
                return 'true' if v.startswith(arg) else 'false'
            if func == 'ToLower':
                return v.lower()
            return ''
        s = re.sub(r"\$\((\w+)\.(\w+)\('([^']*)'\)\)", fn_call, s)
        s = re.sub(r"\$\(\[[^\]]*\]::[^)]*\)\)?", '', s)  # property functions -> empty
        if thisdir:
            s = s.replace('$(MSBuildThisFileDirectory)', thisdir + '/')
        for _ in range(5):
            n = re.sub(r'\$\((\w+)\)', lambda m: self.props.get(m.group(1), os.environ.get(m.group(1), '')), s)
            if n == s:
                break
            s = n
        if meta is not None:
            s = re.sub(r'%\((\w+(?:\.\w+)?)\)', lambda m: meta.get(m.group(1).split('.')[-1], ''), s)
        return s

    def cond(self, c, thisdir=None, meta=None):
        if not c:
            return True
        e = self.expand(c, meta, thisdir)
        def exists(m):
            p = norm(m.group(1))
            return "'true'" if os.path.exists(p) else "'false'"
        e = re.sub(r"exists\(\s*'([^']*)'\s*\)", exists, e, flags=re.I)
        # tokens: 'a'=='b'
        e = re.sub(r"'([^']*)'\s*==\s*'([^']*)'", lambda m: ' True ' if m.group(1).lower() == m.group(2).lower() else ' False ', e)
        e = re.sub(r"'([^']*)'\s*!=\s*'([^']*)'", lambda m: ' True ' if m.group(1).lower() != m.group(2).lower() else ' False ', e)
        e = re.sub(r"'true'", ' True ', e, flags=re.I)
        e = re.sub(r"'false'", ' False ', e, flags=re.I)
        e = re.sub(r'\btrue\b', ' True ', e, flags=re.I)
        e = re.sub(r'\bfalse\b', ' False ', e, flags=re.I)
        e = re.sub(r'\bAnd\b', ' and ', e, flags=re.I)
        e = re.sub(r'\bOr\b', ' or ', e, flags=re.I)
        e = e.replace('!', ' not ')
        try:
            return bool(eval(e, {}, {}))
        except Exception:
            sys.stderr.write(f'[cond?] {self.name}: {c!r} -> {e!r}\n')
            return False

    # ---------- loading ----------
    def load(self, path):
        try:
            root = ET.parse(path).getroot()
        except Exception as ex:
            sys.stderr.write(f'[skip import] {path}: {ex}\n')
            return
        thisdir = os.path.dirname(os.path.abspath(path))
        self.walk(root, thisdir)

    def walk(self, el, thisdir):
        for ch in el:
            tag = ch.tag.replace(NS, '')
            if not self.cond(ch.get('Condition'), thisdir):
                continue
            if tag == 'Import':
                p = norm(self.expand(ch.get('Project'), thisdir=thisdir))
                if not os.path.isabs(p):
                    p = os.path.normpath(os.path.join(thisdir, p))
                if os.path.exists(p):
                    self.load(p)
            elif tag == 'ImportGroup':
                self.walk(ch, thisdir)
            elif tag == 'PropertyGroup':
                for pe in ch:
                    if not self.cond(pe.get('Condition'), thisdir):
                        continue
                    k = pe.tag.replace(NS, '')
                    self.props[k] = self.expand((pe.text or '').strip(), thisdir=thisdir)
            elif tag == 'ItemDefinitionGroup':
                for kind_el in ch:
                    kind = kind_el.tag.replace(NS, '')
                    if not self.cond(kind_el.get('Condition'), thisdir):
                        continue
                    d = self.itemdefs.setdefault(kind, {})
                    for me in kind_el:
                        if not self.cond(me.get('Condition'), thisdir, d):
                            continue
                        mk = me.tag.replace(NS, '')
                        d[mk] = self.expand(' '.join((me.text or '').split()) if mk not in ('Command',) else (me.text or ''), d, thisdir)
            elif tag == 'ItemGroup':
                for it in ch:
                    kind = it.tag.replace(NS, '')
                    if not self.cond(it.get('Condition'), thisdir):
                        continue
                    inc = it.get('Include')
                    if not inc:
                        continue
                    self.pending.append((kind, inc, it, thisdir))

    def materialize(self):
        for kind, inc, it, thisdir in self.pending:
                    meta = dict(self.itemdefs.get(kind, {}))
                    for me in it:
                        if not self.cond(me.get('Condition'), thisdir, meta):
                            continue
                        mk = me.tag.replace(NS, '')
                        meta[mk] = self.expand(' '.join((me.text or '').split()), meta, thisdir)
                    for one in re.sub(r'%([0-9A-Fa-f]{2})', lambda m: chr(int(m.group(1),16)), self.expand(inc, thisdir=thisdir)).split(';'):
                        one = one.strip()
                        if one:
                            self.items.append((kind, one, meta))

    # ---------- helpers ----------
    def abspath(self, p):
        p = norm(p)
        if not p:
            return p
        return p if os.path.isabs(p) else os.path.normpath(os.path.join(self.dir, p))

    def listval(self, s):
        return [x.strip() for x in re.split(r'[;]', s or '') if x.strip() and not x.strip().startswith('%(')]


def find_hdr(p, meta, hdr, src):
    cands = [os.path.dirname(src), p.dir] + [p.abspath(i) for i in p.listval(meta.get('AdditionalIncludeDirectories'))]
    for d in cands:
        f = os.path.join(d, hdr)
        if os.path.exists(f):
            return os.path.normpath(f)
    sys.stderr.write(f'[pch hdr?] {p.name}: {hdr}\n')
    return hdr


def cl_flags(p, meta):
    f = ['/nologo', '/c', '/w', '/bigobj', '-fms-compatibility', '-fms-extensions', '-fdelayed-template-parsing',
         '-Wno-error', '/Zc:twoPhase-', '/Zc:__cplusplus', '-fno-strict-aliasing', '/Gy', '/GF',
         '-D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH', '/clang:-Wno-everything']
    if p.name in ('xrGame', 'XR_3DA', 'xrRender_R4'):
        f += ['-Xclang', '-fno-access-control']
    rt = meta.get('RuntimeLibrary') or 'MultiThreaded'
    f.append({'MultiThreaded': '/MT', 'MultiThreadedDLL': '/MD', 'MultiThreadedDebug': '/MT', 'MultiThreadedDebugDLL': '/MD'}.get(rt, '/MT'))
    opt = meta.get('Optimization') or 'MaxSpeed'
    f.append({'Disabled': '/Od', 'MinSpace': '/O1', 'MaxSpeed': '/O2', 'Full': '/O2'}.get(opt, '/O2'))
    eh = meta.get('ExceptionHandling', 'Sync')
    if eh in ('', 'Sync'):
        f.append('/EHsc')
    elif eh == 'Async':
        f.append('/EHa')
    elif eh == 'SyncCThrow':
        f.append('/EHs')
    f.append('/GR' if meta.get('RuntimeTypeInfo', 'true') != 'false' else '/GR-')
    if meta.get('FloatingPointModel') == 'Fast':
        f.append('/fp:fast')
    isa = meta.get('EnableEnhancedInstructionSet', '')
    f += {'AdvancedVectorExtensions': ['/arch:AVX'], 'AdvancedVectorExtensions2': ['/arch:AVX2'],
          'AdvancedVectorExtensions512': ['/arch:AVX512']}.get(isa, [])
    if meta.get('ConformanceMode') == 'true':
        f.append('/Zc:twoPhase-')
    cs = p.props.get('CharacterSet', '')
    if cs == 'Unicode':
        f += ['/DUNICODE', '/D_UNICODE']
    elif cs == 'MultiByte':
        f += ['/D_MBCS']
    for d in p.listval(meta.get('PreprocessorDefinitions')):
        f.append('/D' + d)
    for u in p.listval(meta.get('UndefinePreprocessorDefinitions')):
        f.append('/U' + u)
    for inc in p.listval(meta.get('AdditionalIncludeDirectories')):
        f.append('/I' + p.abspath(inc))
    for fi in p.listval(meta.get('ForcedIncludeFiles')):
        f.append('/FI' + win2unix(fi))
    for o in (meta.get('AdditionalOptions') or '').split():
        if o.startswith(('/analyze', '/we', '/wd', '/Ob3', '/MP', '/Zc:inline', '/Zc:preprocessor', '/d2', '/Qspectre', '%(')):
            continue
        f.append(o)
    return f


def lang_flags(meta, is_c):
    if is_c:
        ls = meta.get('LanguageStandard_C', '')
        return ['/TC'] + ({'stdc11': ['/std:c11'], 'stdc17': ['/std:c17']}.get(ls, []))
    ls = meta.get('LanguageStandard', '')
    return ['/TP'] + ({'stdcpp14': ['/std:c++14'], 'stdcpp17': ['/std:c++17'], 'stdcpp20': ['/std:c++20'],
                        'stdcpplatest': ['/std:c++latest'], 'stdcpp23': ['/std:c++latest']}.get(ls, ['/std:c++17']))


def main():
    sln = os.path.abspath(sys.argv[1]); out = os.path.abspath(sys.argv[2]); projs = sys.argv[3:]
    env = {'APPVEYOR_BUILD_VERSION': os.environ.get('APPVEYOR_BUILD_VERSION', '3.0'),
           'APPVEYOR_REPO_NAME': os.environ.get('APPVEYOR_REPO_NAME', 'Kitsune'),
           'CONFIGURATION_GA': 'Release'}
    os.makedirs(out, exist_ok=True)
    nj = ['ninja_required_version = 1.5',
          'cl = clang-cl-20', 'lib = llvm-lib-20', 'link = lld-link-20', 'rc = llvm-rc-20',
          'xwin = /ci/xwin',
          'sysinc = /imsvc$xwin/crt/include /imsvc$xwin/sdk/include/ucrt /imsvc$xwin/sdk/include/um /imsvc$xwin/sdk/include/shared /imsvc$xwin/sdk/include/winrt --target=x86_64-pc-windows-msvc -fuse-ld=lld',
          'rule cc', '  command = $cl $sysinc $flags /showIncludes:user /Fo$out $in', '  deps = msvc', '  description = CC $in',
          'rule ccpch', '  command = $cl $sysinc $flags /Fo$objout $in && touch $out', '  description = PCH $in',
          'rule ar', '  command = $lib /nologo /out:$out @$out.rsp', '  rspfile = $out.rsp', '  rspfile_content = $in_newline',
          '  description = LIB $out',
          'rule rc', '  command = $rc /nologo /I$xwin/sdk/include/um /I$xwin/sdk/include/shared $flags /FO $out $in', '  description = RC $in',
          'rule ld',
          '  command = $link /nologo /machine:x64 /libpath:$xwin/crt/lib/x86_64 /libpath:$xwin/sdk/lib/um/x86_64 /libpath:$xwin/sdk/lib/ucrt/x86_64 $flags /out:$out @$out.rsp',
          '  rspfile = $out.rsp', '  rspfile_content = $in_newline', '  description = LINK $out', '']
    info = {}
    for pp in projs:
        p = Proj(pp, sln, env)
        ctype = p.props.get('ConfigurationType', '')
        pdir = os.path.join(out, 'obj', p.name)
        objs = []
        pchs = {}
        cl_items = [(k, i, m) for (k, i, m) in p.items if k == 'ClCompile']
        # PCH creators first
        for kind, inc, meta in cl_items:
            if meta.get('ExcludedFromBuild', 'false') == 'true':
                continue
            if meta.get('PrecompiledHeader') == 'Create':
                hdr = win2unix(meta.get('PrecompiledHeaderFile') or 'stdafx.h')
                src = p.abspath(inc)
                hdrabs = find_hdr(p, meta, hdr, src)
                pchfile = os.path.join(pdir, 'pch_' + re.sub(r'\W', '_', hdr) + '.pch')
                obj = os.path.join(pdir, os.path.splitext(os.path.basename(src))[0] + '_pch.obj')
                fl = cl_flags(p, meta) + lang_flags(meta, False) + [f'/Yc{hdrabs}', f'/FI{hdrabs}', f'/Fp{pchfile}']
                nj.append(f'build {pchfile}: ccpch {src}')
                nj.append(f'  flags = {" ".join(shlex.quote(x) for x in fl)}')
                nj.append(f'  objout = {obj}')
                objs.append(obj)
                pchs[hdr] = (pchfile, obj, hdrabs)
                nj.append(f'build {obj}: phony {pchfile}')
        seen = set()
        for kind, inc, meta in cl_items:
            if meta.get('ExcludedFromBuild', 'false') == 'true' or meta.get('PrecompiledHeader') == 'Create':
                continue
            src = p.abspath(inc)
            if os.path.basename(src) in EXCLUDE:
                continue
            ext = os.path.splitext(src)[1].lower()
            if ext not in ('.c', '.cpp', '.cc', '.cxx'):
                continue
            ca = meta.get('CompileAs', 'Default')
            is_c = (ca == 'CompileAsC') or (ca in ('', 'Default') and ext == '.c')
            base = os.path.splitext(os.path.basename(src))[0]
            on = meta.get('ObjectFileName', '')
            if on and not on.endswith(('/', '\\')) and on.lower().endswith('.obj'):
                base = os.path.splitext(os.path.basename(win2unix(on)))[0]
            base = re.sub(r'[^\w.-]', '_', base)
            name = base
            k = 1
            while name.lower() in seen:
                k += 1; name = f'{base}_{k}'
            seen.add(name.lower())
            obj = os.path.join(pdir, name + '.obj')
            fl = cl_flags(p, meta) + lang_flags(meta, is_c)
            implicit = ''
            if meta.get('PrecompiledHeader') == 'Use' and not is_c:
                hdr = win2unix(meta.get('PrecompiledHeaderFile') or 'stdafx.h')
                if hdr in pchs:
                    fl += [f'/Yu{pchs[hdr][2]}', f'/FI{pchs[hdr][2]}', f'/Fp{pchs[hdr][0]}', '/I' + os.path.dirname(pchs[hdr][2])]
                    implicit = ' | ' + pchs[hdr][0]
                else:
                    fl += [f'/FI{hdr}']
            nj.append(f'build {obj}: cc {src}{implicit}')
            nj.append(f'  flags = {" ".join(shlex.quote(x) for x in fl)}')
            objs.append(obj)
        res = []
        for kind, inc, meta in p.items:
            if kind == 'ResourceCompile':
                src = p.abspath(inc)
                ro = os.path.join(pdir, os.path.splitext(os.path.basename(src))[0] + '.res')
                defs = ' '.join('/D' + d for d in p.listval(meta.get('PreprocessorDefinitions')))
                incs = ' '.join('/I' + p.abspath(i) for i in p.listval(meta.get('AdditionalIncludeDirectories')))
                nj.append(f'build {ro}: rc {src}')
                nj.append(f'  flags = /I{os.path.dirname(src)} {defs} {incs}')
                res.append(ro)
            if kind == 'ProjectReference':
                p.refs.append(os.path.normpath(p.abspath(inc)))
        tname = p.props.get('TargetName') or p.name
        link = p.itemdefs.get('Link', {})
        libm = p.itemdefs.get('Lib', {})
        if ctype == 'StaticLibrary':
            outf = os.path.join(out, 'lib', tname + '.lib')
            nj.append(f'build {outf}: ar {" ".join(objs)}')
        else:
            outf = os.path.join(out, 'bin', tname + '.exe' if ctype == 'Application' else tname + '.dll')
        info[p.path] = {'name': p.name, 'type': ctype, 'out': outf, 'objs': objs, 'res': res, 'refs': p.refs,
                        'link_deps': p.listval(link.get('AdditionalDependencies')),
                        'link_dirs': [p.abspath(d) for d in p.listval(link.get('AdditionalLibraryDirectories'))],
                        'subsystem': link.get('SubSystem', 'Windows'), 'stack': link.get('StackReserveSize', ''),
                        'def': p.abspath(link.get('ModuleDefinitionFile', '')) if link.get('ModuleDefinitionFile') else '',
                        'lib_deps': p.listval(libm.get('AdditionalDependencies')),
                        'props': {k: p.props.get(k, '') for k in ('ConfigurationType', 'CharacterSet', 'TargetName', 'OutDir')}}
    json.dump(info, open(os.path.join(out, 'projects.json'), 'w'), indent=1)
    open(os.path.join(out, 'build.ninja'), 'w').write('\n'.join(nj) + '\n')
    for k, v in info.items():
        print(f"{v['name']:28s} {v['type']:15s} objs={len(v['objs'])}")


if __name__ == '__main__':
    main()
