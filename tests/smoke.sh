#!/bin/sh
#
# TextStar smoke tests. Usage: sh tests/smoke.sh [path-to-ts-binary]
# Requires: expect, xxd, python3 (tests 8 and 9 replay through tests/vt.py).
# Each test drives the editor through a pty and compares saved files
# byte for byte (tests 8 and 9 check the screen too - see their comments).

TS=${1:-./build/ts}
T=/tmp/ts_smoke.$$
PASS=0
FAIL=0

hex() { xxd -p "$1" 2>/dev/null | tr -d '\n'; }

rm -rf "$T"
mkdir -p "$T"

# 1: start and quit
TERM=xterm expect -c "
	set timeout 15
	spawn $TS
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1 && ok=0 || ok=1
[ $ok = 0 ] && { echo "ok   - start and quit"; PASS=$((PASS+1)); } || { echo "FAIL - start and quit"; FAIL=$((FAIL+1)); }

# 2: type and save (default line endings)
TERM=xterm expect -c "
	set timeout 15
	spawn $TS $T/2.txt
	sleep 1
	send \"hello world\\r\"
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
[ "$(hex $T/2.txt)" = "68656c6c6f20776f726c640a" ] \
	&& { echo "ok   - type and save (LF)"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - type and save (LF)"; FAIL=$((FAIL+1)); }

# 3: -d saves CRLF
TERM=xterm expect -c "
	set timeout 15
	spawn $TS -d $T/3.txt
	sleep 1
	send \"hi\\r\"
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
[ "$(hex $T/3.txt)" = "68690d0a" ] \
	&& { echo "ok   - -d saves CRLF"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - -d saves CRLF"; FAIL=$((FAIL+1)); }

# 4: delete and undo round-trip
TERM=xterm expect -c "
	set timeout 15
	spawn $TS $T/4.txt
	sleep 1
	send \"hello world\"
	sleep 1
	send \"\\023\"		;# ^S  left
	send \"\\007\"		;# ^G  delete char under cursor
	send \"\\025\"		;# ^U  undo
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
[ "$(hex $T/4.txt)" = "68656c6c6f20776f726c64" ] \
	&& { echo "ok   - delete and undo"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - delete and undo"; FAIL=$((FAIL+1)); }

# 5: F1 is ignored inside the filename prompt
TERM=xterm expect -c "
	set timeout 15
	spawn $TS
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"$T/5.txt\"
	send \"\\033OP\"	;# F1 (xterm kf1) -> KEY_F(1), must be ignored
	sleep 1
	send \"\\r\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
[ -f "$T/5.txt" ] && [ "$(hex $T/5.txt)" = "" ] \
	&& { echo "ok   - F1 ignored in filename prompt"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - F1 ignored in filename prompt"; FAIL=$((FAIL+1)); }

# 6: ^Q D on the [EOF] marker line must clamp the cursor at the marker
#    start, never move it behind the marker (a split marker renders as
#    "[[EOF]" - the saved file alone can hide this, so check the screen)
printf 'abc\n' > "$T/6.txt"
TERM=xterm expect -c "
	log_file $T/6.log
	set timeout 15
	spawn $TS $T/6.txt
	sleep 1
	send \"\\030\\030\\030\"	;# ^X ^X ^X  down to the marker line
	sleep 1
	send \"A\"
	sleep 1
	send \"\\021s\"		;# ^Q S  beginning of line
	send \"\\021d\"		;# ^Q D  end of line
	sleep 1
	send \"X\"
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
[ "$(hex $T/6.txt)" = "6162630a4158" ] && ! grep -q '\[\[' "$T/6.log" \
	&& { echo "ok   - ^Q D clamps at the [EOF] marker"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - ^Q D clamps at the [EOF] marker"; FAIL=$((FAIL+1)); }

# 7: new file: no implicit trailing newline - typed text without a
#    RETURN saves without one (the empty buffer saves 0 bytes, test 5)
TERM=xterm expect -c "
	set timeout 15
	spawn $TS $T/7.txt
	sleep 1
	send \"abc\"
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
[ "$(hex $T/7.txt)" = "616263" ] \
	&& { echo "ok   - no implicit trailing newline"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - no implicit trailing newline"; FAIL=$((FAIL+1)); }

# 8: backspace inside a prompt must erase the echo, not the prompt
#    (io-conversion regression: the BS cleared from a column inside
#    the prompt text - "enter a space, press BS, prompt is gone").
#    The screen is the only witness (the input buffer was always
#    right), so the log ends MID-PROMPT (kill -9 - no handler, no
#    crash-save bytes) and vt.py replays that screen.
TERM=xterm expect -c "
	log_file $T/8.log
	set timeout 15
	spawn /bin/sh -c \"echo \$\$ > $T/8.pid; exec env TERM=xterm $TS $T/8.txt\"
	sleep 1
	send \"\\021F\"		;# ^Q F  find
	sleep 1
	send \"t\"
	send \"\\177\"		;# BS  must erase the t, keep the prompt
	sleep 1
	send \"x\"		;# echo must land after the intact prompt
	sleep 1
	exec kill -9 [exec cat $T/8.pid]
	expect { eof {} timeout {} }
" > /dev/null 2>&1
python3 tests/vt.py "$T/8.log" 2>/dev/null | grep -q "Find text: x" \
	&& { echo "ok   - BS in prompt keeps the prompt"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - BS in prompt keeps the prompt"; FAIL=$((FAIL+1)); }

# 9: place markers: drop (^K n), jump (^Q n), the ride (an edit above
#    moves the anchor with its byte), death (the anchored byte is
#    deleted - the bell is the only witness) and the file staying
#    clean of any marker bytes.
TERM=xterm expect -c "
	log_file $T/9.log
	set timeout 15
	spawn $TS $T/9.txt
	sleep 1
	send \"alpha\\rbeta\\r\"
	sleep 1
	send \"\\021R\\030\"		;# ^Q R ^X  line 2 (beta), col 1
	send \"\\0131\"			;# ^K 1     drop marker 1 on 'b'
	send \"\\016\"			;# ^N       empty line above (the ride)
	send \"\\0211\"			;# ^Q 1     jump: must land L3 C1
	sleep 1
	send \"\\007\"			;# ^G       delete the anchored 'b'
	send \"\\0211\"			;# ^Q 1     dead marker: the bell
	sleep 1
	send \"\\013s\"
	sleep 1
	send \"\\013q\"
	expect { eof {} timeout { exit 1 } }
" > /dev/null 2>&1
python3 tests/vt.py "$T/9.log" 2>/dev/null | grep -Eq "L +3 +C +1" \
	&& [ "$(tr -cd '\007' < "$T/9.log" | wc -c | tr -d ' ')" = "1" ] \
	&& [ "$(hex $T/9.txt)" = "616c7068610a0a6574610a" ] \
	&& { echo "ok   - place markers: jump lands, death beeps"; PASS=$((PASS+1)); } \
	|| { echo "FAIL - place markers: jump lands, death beeps"; FAIL=$((FAIL+1)); }

rm -rf "$T"
echo "smoke tests: $PASS passed, $FAIL failed"
[ $FAIL = 0 ]
