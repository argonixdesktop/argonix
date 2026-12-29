while ! pgrep -x Terminal > /dev/null; do sleep .2; done; sleep 4; touch /out/1
for i in $(seq 300); do [ -e /out/again.png ] && break; sleep .2; done
pgrep -x Dock > /dev/null && echo "PASS: the Dock runs"; coredumpctl --no-pager 2>&1 | tail -2; echo done
