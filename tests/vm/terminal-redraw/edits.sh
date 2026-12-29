#!/bin/bash
# the same few hundred changes every time, for a picture to compare with that of another build: run.py with ARGON_STAGE
w=(plain '│ ─ ╭╮' '日本語' '● ✻ •' 'fi ~~ ==>' 'WWWW' '████▒' 'é ñ ß' '⏵⏵' '👍 ok')
# not in $( ), which has random numbers of its own
s=7; r() { s=$(((s * 1103515245 + 12345) & 0x7fffffff)); n=$(((s >> 12) % $1)); }
at() { r $1; row=$((n + 1)); r $2; col=$((n + 1)); }
printf '\033[2J\033[?25h'
for i in $(seq 1 420); do
    printf '\033[?2026h'
    for k in 1 2 3; do at 24 70; r 5; a=$n; r 8; f=$n; r 8; b=$n; r 10; printf '\033[%d;%dH\033[0;%d;3%d;4%dm%s' $row $col $a $f $b "${w[n]}"; done
    at 24 60
    case $((i % 12)) in 3) r 8; printf '\033[0m\033[%d;%dr\033[24;1H\n\033[r' $((row % 6 + 1)) $((n + 14)) ;; 6) printf '\033[%dH\033[0m\033[K' $row ;; 8) printf '\033[%dH\033[0m\033[L' $row ;; 9) printf '\033[%d;%dH\033[3P' $row $col ;; esac
    at 24 70; printf '\033[%d;%dH\033[?2026l' $row $col; sleep .02
done
printf '\033[0m\033[12;5H'; sleep 60
