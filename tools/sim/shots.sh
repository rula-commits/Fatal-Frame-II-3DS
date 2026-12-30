#!/bin/bash
# shots.sh name...: join the top screens of earlier screenshots into c7_pair.png
python3 -I -c "
import sys
from PIL import Image
n=sys.argv[1:]; c=Image.new('RGB',(340*len(n)-20,240),'red')
[c.paste(Image.open(f).crop((352,193,672,433)),(340*i,0)) for i,f in enumerate(n)]
c.resize((c.width*2 if len(n)<3 else c.width*3//2, 480 if len(n)<3 else 360)).save('c7_pair.png')" "$@"
