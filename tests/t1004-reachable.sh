#!/bin/sh

test_description='reachable module'

. ${srcdir:-.}/test-lib.sh

if ! test_have_prereq MOD_MISC_REACHABLE; then
	skip_all='skipping reachable tests, reachable module not available'
	test_done
fi

if ! test_have_prereq MOD_RCMD_SSH; then
	skip_all='skipping reachable tests, ssh module not available'
	test_done
fi

export PDSH_MISC_MODULES=reachable

#
#  Listen on a free port of 127.0.0.1 only, so that every other loopback
#   address is a target that does not answer.
#
cat >listen.pl <<EOF
use Socket;
socket (S, PF_INET, SOCK_STREAM, 0) or die;
bind (S, sockaddr_in (0, INADDR_LOOPBACK)) or die;
listen (S, 128) or die;
open (F, ">port.tmp") or die;
print F ((sockaddr_in (getsockname (S)))[0], "\n");
close (F);
rename ("port.tmp", "port");
sleep (300);
EOF
perl listen.pl &
LISTENER=$!
trap 'kill $LISTENER 2>/dev/null; die' EXIT

for i in 1 2 3 4 5 6 7 8 9 10; do
	test -f port && break
	sleep 1
done

test_expect_success 'create listener and ssh dummy script' '
	PORT=$(cat port) &&
	echo "#!$SHELL_PATH"  >ssh &&
	echo "echo \"\$@\"" >>ssh &&
	chmod 755 ssh
'
export PATH=.:$PATH
UP=127.0.0.1
DOWN=127.0.0.2

test_expect_success '-v keeps a target that answers' '
	pdsh -Rssh -W 1 -v -o $PORT -w $UP command >output 2>err &&
	grep "^$UP: .*command" output &&
	! grep excluding err
'
test_expect_success '-v excludes a target that does not answer' '
	pdsh -Rssh -W 1 -v -o $PORT -w $UP,$DOWN command >output 2>err &&
	grep "^$UP: .*command" output &&
	! grep "^$DOWN" output &&
	grep "excluding unreachable hosts: $DOWN" err
'
test_expect_success 'targets are not checked without -v' '
	pdsh -Rssh -w $UP,$DOWN command >output &&
	grep "^$DOWN: .*command" output
'
test_expect_success 'pdsh fails if no target answers' '
	test_must_fail pdsh -Rssh -W 1 -v -o $PORT -w $DOWN command
'
test_expect_success 'all targets are checked if there are more than fanout' '
	pdsh -Rssh -W 1 -v -o $PORT -f 2 -U report \
		-w $DOWN,$UP,127.0.0.3,$UP,127.0.0.4 command >output &&
	test $(grep -c "^$UP: " output) = 2 &&
	test $(wc -l <report) = 3
'
test_expect_success 'every address of a target is tried' '
	pdsh -Rssh -W 1 -v -o $PORT -w localhost command >output &&
	grep "^localhost: .*command" output
'
test_expect_success '-v works if SIGCHLD is ignored' '
	perl -e "\$SIG{CHLD} = q(IGNORE); exec @ARGV" \
		pdsh -Rssh -W 1 -v -o $PORT -w $UP command >output &&
	grep "^$UP: .*command" output
'
test_expect_success '-U writes excluded targets to a file' '
	pdsh -Rssh -W 1 -v -o $PORT -U report \
		-w $DOWN,$UP,127.0.0.3 command &&
	printf "$DOWN\n127.0.0.3\n" >expected &&
	test_cmp expected report
'
test_expect_success 'excluded targets do not change the exit value of -S' '
	pdsh -Rssh -W 1 -S -v -o $PORT -U report -w $UP,$DOWN command &&
	test -s report
'
test_expect_success '-U clears an old report' '
	echo old >report &&
	pdsh -Rssh -W 1 -v -o $PORT -U report -w $UP command &&
	test -f report && ! test -s report
'
test_expect_success '-U fails if the file cannot be written' '
	test_must_fail pdsh -Rssh -v -o $PORT -U missing/report -w $UP command
'
test_expect_success MOD_RCMD_EXEC 'exec targets are not checked' '
	pdsh -Rexec -v -w $DOWN echo %h >output &&
	grep "^$DOWN: $DOWN" output
'
test_expect_success MOD_RCMD_EXEC 'rcmd type of each target is used' '
	pdsh -Rssh -W 1 -v -o $PORT -U report \
		-w $DOWN,exec:127.0.0.3 echo %h >output &&
	grep "^127.0.0.3: 127.0.0.3" output &&
	echo $DOWN >expected &&
	test_cmp expected report
'
test_expect_success MOD_MISC_DSHGROUP 'targets excluded with -X are not checked' '
	mkdir -p group && echo $DOWN >group/down &&
	DSHGROUP_PATH=group PDSH_MISC_MODULES=reachable,dshgroup \
		pdsh -Rssh -W 1 -v -o $PORT -X down -U report \
		-w $UP,$DOWN command >output &&
	grep "^$UP: .*command" output &&
	! test -s report
'

#
#  Run pdsh with the stand-in for getaddrinfo() from lookup.c
#
LOOKUP=$(ls $TEST_DIRECTORY/.libs/liblookup.so \
	$TEST_DIRECTORY/.libs/liblookup.dylib 2>/dev/null)
test -n "$LOOKUP" && test_set_prereq LOOKUP

lookup_pdsh () {
	LD_PRELOAD=$LOOKUP DYLD_INSERT_LIBRARIES=$LOOKUP pdsh "$@"
}

test_expect_success LOOKUP 'targets are looked up at the same time' '
	start=$(date +%s) &&
	lookup_pdsh -Rssh -W 5 -v -o $PORT -w slow[1-6] command >output &&
	end=$(date +%s) &&
	test $(grep -c "^slow" output) = 6 &&
	test $((end - start)) -lt 5
'
test_expect_success LOOKUP 'lookups end after -W seconds' '
	lookup_pdsh -Rssh -W 1 -v -o $PORT -w slow[1-6],$UP command \
		>output 2>err &&
	grep "^$UP: .*command" output &&
	! grep "^slow" output &&
	grep "slow\[1-6\]" err
'
test_expect_success LOOKUP 'failed lookups are listed separately' '
	lookup_pdsh -Rssh -W 1 -v -o $PORT -U report \
		-w unknown1,$DOWN,slow1,$UP command 2>err &&
	grep "excluding unreachable hosts: $DOWN\$" err &&
	grep "excluding hosts that failed lookup: unknown1,slow1\$" err &&
	printf "$DOWN\nunknown1\nslow1\n" >expected &&
	test_cmp expected report
'
for opt in "-U report" "-W 1" "-o 22"; do
	test_expect_success "$opt requires -v" "
		test_must_fail pdsh -Rssh $opt -w $UP command 2>err &&
		grep 'require -v' err
	"
done
for opt in "-W 0" "-W 1x" "-o 0" "-o 65536" "-o ssh"; do
	test_expect_success "$opt is rejected" "
		test_must_fail pdsh -Rssh -v $opt -w $UP command 2>err &&
		grep 'Invalid argument' err
	"
done

test_done
