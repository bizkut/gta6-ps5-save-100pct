#!/usr/bin/env python3
"""Generate src/ui.h from src/ui.html + src/i18n (replaces the Makefile's GNU-sed recipe)."""
from pathlib import Path
import re
base=Path('src'); html=(base/'ui.html').read_text()
version=re.search(r'^VERSION \?= (.+)$', Path('Makefile').read_text(), re.M).group(1)
html=html.replace('__VERSION__','v'+version)
files=sorted((base/'i18n').glob('*.js')) if (base/'i18n').is_dir() else []
out=[]
for line in html.splitlines():
    if line.strip()=='"__I18N_DICTIONARIES__";':
        out.extend(p.read_text() for p in files)
    else: out.append(line)
data=('\n'.join(out)+'\n').encode()
body=',\n'.join(', '.join('0x%02x'%b for b in data[i:i+12]) for i in range(0,len(data),12))
(base/'ui.h').write_text(f'unsigned char src_ui_html[] = {{\n{body}\n}};\nunsigned int src_ui_html_len = {len(data)}u;\n')
print('ui.h',len(data),'bytes')
