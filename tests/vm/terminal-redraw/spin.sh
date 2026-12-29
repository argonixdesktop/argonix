#!/bin/bash
# a full window of text, and a program that moves a little star in one line and keeps the cursor in another, 15 times a second
printf '\033[2J\033[H'; for i in $(seq 1 30); do printf '\033[%d;1H\033[3%dm%s\033[0m ordinary text of line %d, │ with a border │ and — dashes • and dots' $i $((i % 7 + 1)) "● item" $i; done
s=(· ✢ ✳ ✶ ✻ ✽); : > /tmp/spinning
for i in $(seq 1 ${1:-450}); do printf '\033[?2026h\033[5;1H\033[35m%s\033[0m Working (%ds)\033[28;3H\033[?2026l' "${s[i % 6]}" $((i / 15)); sleep .06; done
