import re, os
def read(p):
    return open(p,'rb').read().decode('cp1251','replace')
def parse(root, rel, seen=None, out=None):
    """returns list of (section, parents, dict, file) following #include"""
    if out is None: out=[]
    p=os.path.join(root, rel.replace('\\','/'))
    if not os.path.exists(p):
        # case-insensitive
        d=os.path.dirname(p); b=os.path.basename(p).lower()
        if os.path.isdir(d):
            for f in os.listdir(d):
                if f.lower()==b: p=os.path.join(d,f); break
    if not os.path.exists(p):
        out.append(('!missing_include', [], {}, rel)); return out
    cur=None
    for line in read(p).splitlines():
        s=line.split(';')[0].strip()
        if not s: continue
        m=re.match(r'#include\s+"([^"]+)"',s)
        if m:
            parse(root, os.path.join(os.path.dirname(rel), m.group(1)).replace('\\','/'), seen, out); continue
        m=re.match(r'\[([^\]]+)\]\s*(?::\s*(.*))?$',s)
        if m:
            cur=(m.group(1).strip().lower(), [x.strip().lower() for x in (m.group(2) or '').split(',') if x.strip()], {}, rel)
            out.append(cur); continue
        if cur and '=' in s:
            k,v=s.split('=',1); cur[2][k.strip().lower()]=v.strip()
        elif cur: cur[2][s.lower()]=''
    return out
