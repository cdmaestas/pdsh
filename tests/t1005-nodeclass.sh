#!/bin/sh

test_description='nodeclass module'

. ${srcdir:-.}/test-lib.sh

if ! test_have_prereq MOD_MISC_NODECLASS; then
	skip_all='skipping nodeclass tests, nodeclass module not available'
	test_done
fi

if ! test_have_prereq MOD_RCMD_EXEC; then
	skip_all='skipping nodeclass tests, exec module not available'
	test_done
fi

export PDSH_MISC_MODULES=nodeclass
unset WCOLL

#
#  Create stand-ins for the GPFS commands. This allows the following tests
#   to run without GPFS installed. Node numbers 3 and 5-9 are not in use,
#   and node 4 has a different daemon and admin name.
#
cat >mmlscluster <<EOF
#!$SHELL_PATH
test "\$*" = "-Y" || exit 1
test -z "\$CLUSTER_FAILS" || exit 1
test -z "\$CLUSTER_OUTPUT" || exec cat \$CLUSTER_OUTPUT
cat <<END
mmlscluster:clusterSummary:HEADER:version:reserved:reserved:clusterName:
mmlscluster:clusterNode:HEADER:version:reserved:reserved:nodeNumber:daemonNodeName:ipAddress:adminNodeName:designation:
mmlscluster:commentNode:HEADER:version:reserved:reserved:nodeNumber:daemonNodeName:comment_enc:
mmlscluster:clusterSummary:0:1:::foo:
mmlscluster:clusterNode:0:1:::1:foo1:192.0.2.1:foo1:quorum:
mmlscluster:clusterNode:0:1:::2:foo2:192.0.2.2:foo2:quorum:
mmlscluster:clusterNode:0:1:::4:foo4-data:192.0.2.4:foo4::
mmlscluster:clusterNode:0:1:::10:foo10:192.0.2.10:foo10::
mmlscluster:commentNode:0:1:::2:bar2::
END
EOF

cat >mmlsnodeclass <<EOF
#!$SHELL_PATH
test "\$2" = "-Y" || exit 1
P=mmlsnodeclass::0:1::
echo mmlsnodeclass::HEADER:version:reserved:reserved:nodeClass:type:memberClasses:memberNodes:allMembers:
for class in \$(echo \$1 | tr , ' '); do
	case \$class in
	quorumNodes) echo \$P:quorumNodes:system::foo1,foo2:foo1,foo2: ;;
	nsdNodes)    echo \$P:nsdNodes:system::foo2,foo4-data:foo2,foo4-data: ;;
	nested)      echo \$P:nested:user:quorumNodes:foo10:foo1,foo2,foo10: ;;
	aixNodes)    echo \$P:aixNodes:system:::: ;;
	large)       L=\$(cat large)
	             echo \$P:large:user::\$L:\$L: ;;
	encoded)     echo \$P:encoded:user::foo1%2Cfoo4%2ddata:foo1%2Cfoo4%2ddata: ;;
	a%b)         echo \$P:a%25b:user::foo%zz,foo%00,foo%:foo%zz,foo%00,foo%: ;;
	cut)         printf \$P:cut:user::foo1,foo10:foo1,foo1 ;;
	short)       echo \$P:short:user::foo1 ;;
	lost)        ;;
	*)           echo "mmlsnodeclass: \$class was not found." >&2
	             RC=1 ;;
	esac
done
exit \$RC
EOF
chmod 755 mmlscluster mmlsnodeclass
export PATH=.:$PATH

#
#  Print the targets selected by the given options on one line
#
targets() {
	pdsh -Rexec -N "$@" echo %h >output &&
	echo $(sort output)
}

test_expect_success '-n targets a node class' '
	test "$(targets -n quorumNodes)" = "foo1 foo2"
'
test_expect_success 'nodes of nested classes are included' '
	test "$(targets -n nested)" = "foo1 foo10 foo2"
'
test_expect_success 'admin name is used instead of daemon name' '
	test "$(targets -n nsdNodes)" = "foo2 foo4"
'
test_expect_success '-n targets a node number' '
	test "$(targets -n 4)" = "foo4"
'
test_expect_success '-n targets a range with unused numbers' '
	test "$(targets -n 2-9)" = "foo2 foo4" &&
	test "$(targets -n 2..9)" = "foo2 foo4"
'
test_expect_success 'a very large range works' '
	test "$(targets -n 4-99999999999999999999)" = "foo10 foo4"
'
test_expect_success 'classes and numbers may be combined' '
	test "$(targets -n quorumNodes,nsdNodes,1-2,10)" = "foo1 foo10 foo2 foo4" &&
	test "$(targets -n quorumNodes -n 10)" = "foo1 foo10 foo2"
'
test_expect_success '-n may be combined with -w and -x' '
	test "$(targets -w bar -n quorumNodes -x foo1)" = "bar foo2"
'
for n in 60 80 100 150 2000; do
	test_expect_success "all nodes of a class with $n nodes are targeted" "
		for i in \$(seq 1 $n); do
			echo node\$i.cluster.example.com
		done >expected &&
		paste -s -d, expected >large &&
		pdsh -Rexec -N -n large echo %h | sort >output &&
		sort expected >expected.sorted &&
		test_cmp expected.sorted output
	"
done
test_expect_success 'pdsh fails if a class does not exist' '
	test_must_fail pdsh -Rexec -n quorumNodes,missing echo %h >output 2>err &&
	! test -s output &&
	grep "missing was not found" err &&
	grep "mmlsnodeclass failed" err
'
test_expect_success 'pdsh fails if mmlscluster fails' '
	(
		export CLUSTER_FAILS=1 &&
		test_must_fail pdsh -Rexec -n quorumNodes echo %h >output 2>err
	) &&
	! test -s output &&
	grep "mmlscluster failed" err
'
test_expect_success 'pdsh fails if no node has the given number' '
	test_must_fail pdsh -Rexec -n 1,5-9 echo %h >output 2>err &&
	! test -s output &&
	grep "no node with number 5-9" err
'
test_expect_success 'a class without nodes is reported' '
	test "$(targets -n aixNodes,quorumNodes 2>err)" = "foo1 foo2" &&
	grep "class aixNodes has no nodes" err
'
test_expect_success 'WCOLL is not used if a class has no nodes' '
	echo bar >wcoll &&
	(
		export WCOLL=wcoll &&
		test_must_fail pdsh -Rexec -n aixNodes echo %h >output
	) &&
	! test -s output
'
test_expect_success 'encoded values are decoded' '
	test "$(targets -n encoded)" = "foo1 foo4"
'
test_expect_success 'invalid encodings are left alone' '
	test "$(targets -n a%b)" = "foo% foo%00 foo%zz"
'
test_expect_success 'fields and records may be in any order' '
	cat >reordered <<-EOF &&
	mmlscluster:commentNode:HEADER:comment_enc:nodeNumber:adminNodeName:
	mmlscluster:clusterNode:HEADER:new:adminNodeName:version:nodeNumber:daemonNodeName:
	mmlscluster:clusterNode:0:x:bar4:2:4:foo4-data:
	mmlscluster:commentNode:0:x:4:wrong:
	mmlscluster:clusterNode:0:x:bar2:2:2:foo2:
	EOF
	(
		export CLUSTER_OUTPUT=reordered &&
		test "$(targets -n nsdNodes)" = "bar2 bar4" &&
		test "$(targets -n 4)" = "bar4"
	)
'
for class in cut short lost; do
	test_expect_success "pdsh fails if output for a class is incomplete ($class)" "
		test_must_fail pdsh -Rexec -n quorumNodes,$class echo %h \
			>output 2>err &&
		! test -s output &&
		grep 'output of mmlsnodeclass' err
	"
done
test_expect_success 'pdsh fails if output of mmlscluster is incomplete' '
	./mmlscluster -Y >full &&
	: >empty &&
	grep -v HEADER full >noheader &&
	grep -v "clusterNode:0" full >nonodes &&
	head -c $(($(wc -c <full) - 5)) full >cut &&
	for f in empty noheader nonodes cut; do
		(
			export CLUSTER_OUTPUT=$f &&
			test_must_fail pdsh -Rexec -n quorumNodes echo %h \
				>output 2>err
		) &&
		! test -s output &&
		grep "output of mmlscluster" err || return 1
	done
'
test_expect_success 'nodeclass works if SIGCHLD is ignored' '
	perl -e "\$SIG{CHLD} = q(IGNORE); exec @ARGV" \
		pdsh -Rexec -N -n 1 echo %h >output &&
	grep foo1 output
'
for arg in 0 4-2 1- 1-2-3 1.5 1... -5 --all; do
	test_expect_success "-n $arg is rejected" "
		test_must_fail pdsh -Rexec -n $arg echo %h >output 2>err &&
		! test -s output &&
		grep 'invalid argument' err
	"
done

test_done
