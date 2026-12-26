#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Tests for scripts/commit-msg. Run from anywhere: test/commit-msg/run.sh

hook=$(dirname "$0")/../../scripts/commit-msg
file=$(mktemp) || exit 1
trap 'rm -f "$file"' EXIT
count=0
failed=0

# check <expected exit code> <name> <message in printf format>
check() {
  # shellcheck disable=SC2059
  printf "$3" > "$file"
  "$hook" "$file" 2>/dev/null
  actual=$?
  count=$((count + 1))
  if [ "$actual" -ne "$1" ]; then
    failed=$((failed + 1))
    printf 'FAIL: %s (expected %s, got %s)\n' "$2" "$1" "$actual"
  fi
}

a63=$(printf '%063d' 0) # "fix(dmx): " has 10 characters
a62=$(printf '%062d' 0)

check 0 'type and scope' 'feat(effects): add circle movement for pan/tilt\n'
check 0 'no scope' 'docs: add project guidelines\n'
check 0 'no trailing newline' 'docs: add project guidelines'
check 0 'body and footer' 'fix(dmx): keep channel 512\n\nBody.\n\nCo-Authored-By: A <a@example.org>\n'
check 0 'breaking change' 'feat(scenes)!: store speed\n\nBREAKING CHANGE: speed is in ms\n'
check 0 'breaking change without scope' 'feat!: store speed\n\nBREAKING CHANGE: speed is in ms\n'
check 0 'digit first' 'feat(dmx): 16-bit channels\n'
check 0 'colon in description' 'fix: handle time: overflow\n'
check 0 'exactly 72 characters' "fix(dmx): $a62\n"
check 0 'comments are ignored' '# comment\n\nfix: handle overflow\n# second\n'
check 0 'verbose diff is ignored' 'fix: handle overflow\n\n# ------------------------ >8 ------------------------\nBREAKING CHANGE: x\n'
for type in feat fix docs style refactor perf test build ci chore revert; do
  check 0 "type $type" "$type: do something\n"
done

check 1 'empty message' ''
check 1 'only comments' '# comment\n'
check 1 'no type' 'add circle movement\n'
check 1 'unknown type' 'feature: add circle movement\n'
check 1 'uppercase type' 'Feat: add circle movement\n'
check 1 'unknown scope' 'feat(foo): add circle movement\n'
check 1 'empty scope' 'feat(): add circle movement\n'
check 1 'scope is not a pattern' 'feat(dm.): add circle movement\n'
check 1 'missing space' 'feat:add circle movement\n'
check 1 'missing colon' 'feat add circle movement\n'
check 1 'empty description' 'feat: \n'
check 1 'uppercase description' 'feat: Add circle movement\n'
check 1 'trailing period' 'feat: add circle movement.\n'
check 1 'trailing space' 'feat: add circle movement \n'
check 1 '73 characters' "fix(dmx): $a63\n"
check 1 'second line not blank' 'fix: handle overflow\nBody.\n'
check 1 'mark without footer' 'feat!: store speed\n'
check 1 'footer without mark' 'feat: store speed\n\nBREAKING CHANGE: speed is in ms\n'
check 1 'merge message' 'Merge branch main\n'

"$hook" 2>/dev/null
[ $? -eq 2 ] || { failed=$((failed + 1)); echo 'FAIL: missing argument'; }
count=$((count + 1))

printf '%s tests, %s failed\n' "$count" "$failed"
[ "$failed" -eq 0 ]
