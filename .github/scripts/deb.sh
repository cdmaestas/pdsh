#!/bin/bash
#
# Build or test the pdsh Debian package. Run as root in a clean container,
# with the source tree in /src. The package is left in, or taken from, /out.
#
#   deb.sh build VERSION RELEASE
#   deb.sh test VERSION RELEASE
#
set -euo pipefail

cmd=$1
version=$2
release=$3
export DEBIAN_FRONTEND=noninteractive

build() {
    local dist

    apt-get update -qq
    apt-get install -y -qq build-essential debhelper git libgenders0-dev \
        libreadline-dev lintian openssh-client

    # Tell the packages for each distribution apart, like %{dist} in an RPM
    # shellcheck source=/dev/null
    dist=$(. /etc/os-release && echo "$ID$VERSION_ID" | sed 's/^debian/deb/')

    # Only what is committed is packaged, so that files left in /src by
    # another build are not used.
    git config --global --add safe.directory '*'
    useradd -m builder
    git clone -q /src /home/builder/pdsh
    cd /home/builder/pdsh

    # The version that pdsh -V prints comes from git describe
    git -c user.name=builder -c user.email=builder@localhost \
        tag -f -a -m "pdsh-$version-$release" "pdsh-$version-$release"
    awk -v version="$version-$release+$dist" \
        'NR == 1 { sub(/\([^)]*\)/, "(" version ")") } { print }' \
        /src/debian/changelog > debian/changelog
    chown -R builder: /home/builder

    # The tests do not expect to run as root
    runuser -u builder -- env HOME=/home/builder dpkg-buildpackage -b -us -uc
    runuser -u builder -- lintian --profile debian ../pdsh_*.changes
    cp ../pdsh_*.deb /out/
}

test_packages() {
    apt-get update -qq
    apt-get install -y -qq /out/pdsh_*.deb
    "$(dirname "$0")/check-installed.sh" "$version-$release"
    apt-get purge -y -qq pdsh
}

case $cmd in
build) build ;;
test) test_packages ;;
*) echo "unknown command: $cmd" >&2; exit 1 ;;
esac
