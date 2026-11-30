#!/bin/sh
# regen.sh - regenerate the help-table #defines in src/display.c
# from the editable sources in this directory (main.txt = ^J,
# q.txt = ^J Q, k.txt = ^J K, o.txt = ^J O; 12 rows each,
# authored for 80 columns). The backquote markup (bold keys)
# passes through unchanged. Run from anywhere:
#     sh docs/help/regen.sh
set -e
cd "$(dirname "$0")/../.."

TMP=/tmp/helptab.$$
{
for pair in main:CP q:CQ k:CB o:CO; do
	file=${pair%%:*}
	pfx=${pair##*:}
	awk -v pfx="$pfx" '{
		line = $0
		gsub(/\\/, "\\\\", line)
		gsub(/"/, "\\\"", line)
		printf "#define %s%d \"%s\"\n", pfx, NR - 1, line
	}' docs/help/$file.txt
done
} > $TMP

awk -v new="$TMP" '
	/=== HELP TABLES:/ {
		print
		intab = 1
		while ((getline line < new) > 0)
			print line
		close(new)
		next
	}
	/=== END HELP TABLES ===/ { intab = 0; print; next }
	intab == 0 { print }
' src/display.c > $TMP.c
mv $TMP.c src/display.c
rm -f $TMP
echo "help tables regenerated: src/display.c"
