#!/bin/bash
#
# Build or test pdsh RPMs. Run as root in a clean container, with the
# source tree in /src. Packages are left in, or taken from, /out.
#
#   rpm.sh build VERSION RELEASE
#   rpm.sh test VERSION RELEASE
#
set -euo pipefail

cmd=$1
version=$2
release=$3

build() {
    dnf -y -q install autoconf automake diffutils findutils gcc git gzip \
        libtool make ncurses-devel openssh-clients perl readline-devel \
        rpm-build tar util-linux which

    # Only what is committed is packaged, so that files left in /src by
    # another build are not used.
    git config --global --add safe.directory '*'
    useradd -m builder
    git clone -q /src /home/builder/pdsh
    cd /home/builder/pdsh

    # The version that pdsh -V prints comes from git describe
    git -c user.name=builder -c user.email=builder@localhost \
        tag -f -a -m "pdsh-$version-$release" "pdsh-$version-$release"
    awk -v release="$release%{?dist}" \
        '/^Release:/ { $0 = "Release: " release } { print }' \
        /src/pdsh.spec > pdsh.spec
    chown -R builder: /home/builder

    # The tests do not expect to run as root
    runuser -u builder -- env HOME=/home/builder bash -euo pipefail -s \
        "$version" "$release$(rpm --eval '%{?dist}')" <<'END'
    ./bootstrap
    ./configure
    make dist distdir="pdsh-$1"
    mkdir -p ~/rpmbuild/SOURCES
    mv "pdsh-$1.tar.gz" ~/rpmbuild/SOURCES/"pdsh-$1-$2.tar.gz"
    rpmbuild -bb --with nodeclass pdsh.spec
END
    find /home/builder/rpmbuild/RPMS -name '*.rpm' ! -name '*-debug*' \
        -exec cp {} /out/ \;
}

test_packages() {
    local rpm rpms=()

    # gpfs.base is not in any public repository, so nodeclass can only
    # be installed without its dependencies. The packages are not signed,
    # which dnf allows for local files but newer versions of rpm do not.
    for rpm in /out/*.rpm; do
        [[ $rpm == *nodeclass* ]] || rpms+=("$rpm")
    done
    dnf -y -q install "${rpms[@]}"
    rpm -i --nodeps --nosignature /out/pdsh-mod-nodeclass-*.rpm

    "$(dirname "$0")/check-installed.sh" "$version-$release"
    dnf -y -q remove 'pdsh*'
}

case $cmd in
build) build ;;
test) test_packages ;;
*) echo "unknown command: $cmd" >&2; exit 1 ;;
esac
