# prof13.sh <3dsx name> <samples> <out>: walk to the forest, then sample the main thread there
cd $SIM && . ./env.sh
kill -0 $(cat xvfb.pid) 2>/dev/null || { setsid Xvfb :77 -screen 0 1024x768x24 >xvfb.log 2>&1 < /dev/null & echo $! > xvfb.pid; sleep 2; }
cp ../out/$1.3dsx ./t.3dsx
(setsid $AZ $PWD/t.3dsx > az.log 2>&1 < /dev/null & echo $! > az.pid)
sleep 2
(timeout 1500 python3 -I prof/sample.py 135 $2 $3 > prof/sample.out 2>&1; echo done > prof/sample.done) &
rm -f prof/sample.done
sleep 40; python3 -I keys.py click; sleep 3; python3 -I keys.py click; sleep 1; python3 -I keys.py s 0.8; sleep 5
python3 -I keys.py f 0.1; sleep 2; python3 -I keys.py s; sleep 22; python3 -I keys.py m; sleep 6
python3 -I keys.py s; sleep 8; python3 -I keys.py s; sleep 30; import -window root p_forest.png
for i in $(seq 1 100); do [ -f prof/sample.done ] && break; sleep 5; done
import -window root p_forest_end.png
kill -9 $(cat az.pid) 2>/dev/null; true
