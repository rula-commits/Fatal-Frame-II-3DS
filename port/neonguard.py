import re,sys
NEON=re.compile(r'arm_neon|float32x[24]|uint32x[24]|int32x[24]|int16x|uint8x|v(ld|st)[1-4]q?_|v(mul|mla|add|sub|dup|get|set|cvt|min|max|cgt|clt|cge|cle|and|orr|bsl|combine|shl|shr|qmovn|reinterpret)\w*q?_[fsu]\d+')
for path in sys.argv[1:]:
    L=open(path,encoding='utf-8',errors='surrogateescape').read().split('\n')
    stack=[];blocks=[]
    for i,l in enumerate(L):
        m=re.match(r'\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)',l)
        if not m: continue
        k=m.group(1)
        if k.startswith('if'): stack.append([(i,k,m.group(2))])
        elif k in('elif','else'): stack[-1].append((i,k,m.group(2)))
        else:
            b=stack.pop(); b.append((i,'endif','')); blocks.append(b)
    n=0
    for b in blocks:
        i,k,cond=b[0]; end=b[1][0]
        if '__vita__' in cond and k!='ifndef' and NEON.search('\n'.join(L[i+1:end])):
            c=cond.split('//')[0].split('/*')[0].strip()
            c='defined(__vita__)' if k=='ifdef' else '(%s)'%c
            L[i]='#if %s && defined(__ARM_NEON)'%c; n+=1
    open(path,'w',encoding='utf-8',errors='surrogateescape').write('\n'.join(L))
    print(path.split('/src/')[1],n)
