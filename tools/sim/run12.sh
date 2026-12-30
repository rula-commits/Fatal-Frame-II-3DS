cd $SIM && . ./env.sh
LOG=home/.local/share/azahar-emu/sdmc/fatalframe2/log.txt
shot() { import -window root "$1.png"; }
rm -f $LOG; cp ../out/$1.3dsx ./t.3dsx
(setsid $AZ $PWD/t.3dsx > az.log 2>&1 < /dev/null & echo $! > az.pid)
sleep 40; python3 -I keys.py click; sleep 3; python3 -I keys.py click; sleep 1; python3 -I keys.py s 0.8; sleep 5
python3 -I keys.py f 0.1; sleep 2; python3 -I keys.py s; sleep 22; python3 -I keys.py m; sleep 6; shot x_title
python3 -I keys.py s; sleep 8; shot x_diff; python3 -I keys.py s; sleep 30; shot x_forest
python3 -I tap.py 500 655 0.3; sleep 8; shot x_off
python3 -I tap.py 500 655 0.3; sleep 8; shot x_on
python3 -I keys.py n; sleep 9; shot x_map; python3 -I keys.py z; sleep 6; shot x_back
cp $LOG x_log.txt
python3 -I keys.py m+n 0.6; sleep 8; shot x_quit
cp $LOG x_log.txt
kill -0 $(cat az.pid) 2>/dev/null && echo "emulator still up"; kill -9 $(cat az.pid) 2>/dev/null; true
