cd $SIM && . ./env.sh
LOG=home/.local/share/azahar-emu/sdmc/fatalframe2/log.txt
shot() { import -window root "$1.png"; }
rm -f $LOG; cp ../out/$1.3dsx ./t.3dsx
(setsid $AZ $PWD/t.3dsx > az.log 2>&1 < /dev/null & echo $! > az.pid)
sleep 40; python3 -I keys.py click; sleep 3; python3 -I keys.py click; sleep 1; python3 -I keys.py s 0.8; sleep 5
python3 -I keys.py f 0.1; sleep 2; python3 -I keys.py s; sleep 22; python3 -I keys.py m; sleep 6
python3 -I keys.py s; sleep 8; python3 -I keys.py s; sleep 30; shot k_start
# blending on (tap the big number), then walk, map, pause, camera, extra core off and on
python3 -I tap.py 500 500 0.3; sleep 4; shot k_blend
for i in 1 2 3 4 5 6; do
  python3 -I keys.py Up 4; python3 -I keys.py Left 1; python3 -I keys.py Up 3; sleep 1; shot k_walk$i
  python3 -I keys.py n; sleep 5; python3 -I keys.py z; sleep 3
  python3 -I keys.py m; sleep 4; shot k_pause$i; python3 -I keys.py z; sleep 3; python3 -I keys.py m; sleep 2
  python3 -I keys.py a; sleep 5; shot k_cam$i; python3 -I keys.py a; sleep 3
  python3 -I tap.py 500 655 0.3; sleep 3; python3 -I tap.py 500 655 0.3; sleep 3
done
shot k_end; cp $LOG k_log.txt
kill -0 $(cat az.pid) 2>/dev/null && echo "emulator still up"
python3 -I keys.py m+n 0.6; sleep 8; shot k_quit; cp $LOG k_log.txt; kill -9 $(cat az.pid) 2>/dev/null; true
