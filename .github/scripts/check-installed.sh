#!/bin/bash
#
# Check that the installed pdsh works.
#
#   check-installed.sh VERSION
#
set -euo pipefail

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

pdsh -V
[[ $(pdsh -V) == "pdsh-$1 "* ]] || fail "expected version $1"

modules=$(pdsh -L)
for module in rcmd/ssh rcmd/exec misc/reachable misc/nodeclass; do
    grep -q "^Module: $module\$" <<<"$modules" || fail "no module $module"
done
! grep -q '^Module: rcmd/rsh$' <<<"$modules" || fail "rsh is included"
settings=$(pdsh -q -w n1)
grep -Eq '^Rcmd type[[:space:]]+ssh$' <<<"$settings" ||
    fail "ssh is not the default"

out=$(pdsh -R exec -w 'n[1-3]' echo hi %h | sort | tr '\n' ' ')
[[ $out == "n1: hi n1 n2: hi n2 n3: hi n3 " ]] || fail "wrong output: $out"
echo "installed pdsh works"
