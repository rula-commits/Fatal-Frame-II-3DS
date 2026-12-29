#!/bin/bash
# newgame.sh <3dsx>: start it and press through to the forest
cd $SIM && . ./env.sh
rm -f home/.local/share/azahar-emu/sdmc/fatalframe2/log.txt
cp "$1" ./t.3dsx
(setsid $AZ $PWD/t.3dsx > az.log 2>&1 < /dev/null & echo $! > az.pid)
sleep 40; python3 -I keys.py click; sleep 3; python3 -I keys.py click; sleep 1; python3 -I keys.py s 0.8; sleep 5
python3 -I keys.py f 0.1; sleep 2; python3 -I keys.py s; sleep 22
python3 -I keys.py m; sleep 6; python3 -I keys.py s; sleep 8; python3 -I keys.py s
