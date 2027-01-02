until [ -e /out/end ]; do sleep .2; done; cp /home/tester/*.txt /out/ 2> /dev/null; echo done
