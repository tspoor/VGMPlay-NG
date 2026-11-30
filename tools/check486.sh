#!/bin/sh
# Fail if the build contains instructions that were introduced after the Intel 80486.
#
# Usage: tools/check486.sh OBJDUMP file.exe allowlist file.s...
#
# Two gates:
#
#  A. Strict: compiler-generated assembly (.s) of every source file we compile
#     ourselves (our code and zlib). Objects are assembled from exactly these .s
#     files. Instructions and data directives are unambiguous in assembly, and
#     inline asm is included. No allowlist applies.
#
#  B. Linear-sweep disassembly of the final EXE. This also covers the prebuilt
#     DJGPP runtime (crt0, libc, libgcc) and assembler-generated alignment padding.
#     Limitation: DJGPP's GCC places read-only data (tables, string literals) in
#     .text, so the sweep also "decodes" data. Hits inside symbols listed as
#     "data:<symbol>" in the allowlist are ignored. Every entry must be checked
#     manually against the library source as a constant table and justified in a
#     comment. Hits elsewhere fail the check and must be investigated.
set -eu

OBJDUMP=$1
EXE=$2
ALLOW=$3
shift 3

# Mnemonics that are not valid on any 80486 (Pentium and later, or FPU P6 extensions).
#  cpuid is allowed: later 486 steppings implement it, and software must probe the ID flag first.
#  pause (F3 90) decodes as "rep nop" on a 486, so it is harmless.
#  ud2 is a deliberate trap, and an invalid opcode raises the same exception (#UD) on a 486.
BAD='(cmov[a-z]*|fcmov[a-z]*|fu?comip?|rdtscp?|rdpmc|rdmsr|wrmsr|cmpxchg8b|sysenter|sysexit|syscall|sysret|nop[wl]|prefetch[a-z0-9]*|[lsm]fence|clflush|emms|movnt[a-z]*|movd|movq|pxor|xorps|movaps|movups|movdq[au]|ldmxcsr|stmxcsr|fxsave|fxrstor|popcnt|lzcnt|tzcnt|movbe|crc32|xgetbv)'

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
STATUS=0

# ---- Gate A: assembly sources ------------------------------------------------
# Instruction lines are lines whose first token is not a directive (.xxx), a label
# (xxx:) or a comment (#, /). Inline asm may put several instructions on one line,
# separated by ';' or a newline inside the string, so each part is checked.
: > "$TMP/hits_a"
for s in "$@"; do
    awk -v bad="^$BAD\$" -v file="$s" '
        {
            line = $0; sub(/#.*/, "", line); if (line ~ /^[ \t]*\//) line = ""
            n = split(line, parts, ";")
            for (i = 1; i <= n; i++) {
                t = parts[i]; sub(/^[ \t]+/, "", t)
                if (t == "" || t ~ /^\./ || t ~ /^[^ \t]+:/) continue
                split(t, w, /[ \t]+/); m = w[1]
                if (m ~ /^(rep|repz|repe|repnz|repne|lock|data16|addr16)$/) m = w[2]
                if (m ~ bad || t ~ /%x?mm[0-9]/) print file ":" NR ": " t
            }
        }' "$s" >> "$TMP/hits_a"
done
if [ -s "$TMP/hits_a" ]; then
    echo "check486: FAIL (gate A) - post-486 instructions in compiled sources:" >&2
    cat "$TMP/hits_a" >&2
    STATUS=1
else
    echo "check486: gate A OK - $# assembly files, no post-486 instructions"
fi

# ---- Gate B: linear sweep of the EXE -----------------------------------------
sed -e 's/#.*//' "$ALLOW" | awk '/^data:/ { sub(/^data:/, ""); print $1 }' > "$TMP/datasyms"

"$OBJDUMP" -d --no-show-raw-insn "$EXE" > "$TMP/dis"
awk -v bad="^$BAD\$" -v dsf="$TMP/datasyms" '
    BEGIN { while ((getline s < dsf) > 0) if (s != "") data[s] = 1 }
    /^[0-9a-f]+ <.*>:$/ { fn = $2; gsub(/[<>:]/, "", fn); seen[fn] = 1; next }
    /^ *[0-9a-f]+:\t/ {
        if (fn in data) next
        split($0, p, "\t"); ins = p[2]; split(ins, w, " ");
        m = w[1];
        if (m ~ /^(rep|repz|repnz|lock|data16|addr16|cs|ds|es|ss|fs|gs)$/) m = w[2];
        if (m ~ bad || ins ~ /%x?mm[0-9]/) print fn ": " ins
    }
    END {
        for (s in data) if (!(s in seen))
            print "check486: note - allowlisted symbol " s " not in binary (stale entry?)" > "/dev/stderr"
    }' "$TMP/dis" > "$TMP/hits_b"
if [ -s "$TMP/hits_b" ]; then
    echo "check486: FAIL (gate B) - post-486 instructions in $EXE:" >&2
    sort "$TMP/hits_b" | uniq -c | sort -rn >&2
    STATUS=1
else
    echo "check486: gate B OK - $EXE linear sweep clean ($(wc -l < "$TMP/datasyms") allowlisted data symbols)"
fi
exit $STATUS
