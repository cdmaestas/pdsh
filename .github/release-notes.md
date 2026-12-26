These packages are built from a personal fork of
[pdsh](https://github.com/chaos/pdsh). They are not an official pdsh
release, so please do not report problems with them to the pdsh project.

They differ from pdsh 2.36 in these ways:

- `ssh` is the default, and `rsh` is not included.
- `-v` skips targets that do not answer.
- `-n` targets GPFS (IBM Storage Scale) node classes and node numbers.

[NEWS](https://github.com/cdmaestas/pdsh/blob/master/NEWS) lists the other
changes. There are packages for x86-64 and 64-bit ARM.

### Debian 12 and 13, Ubuntu 22.04 and 24.04

Download the one `.deb` file for your release and architecture, and
install it from that directory:

```
sudo apt install ./pdsh_*.deb
```

### Enterprise Linux 8, 9, and 10, and Fedora

Download the `pdsh`, `pdsh-rcmd-ssh`, and `pdsh-mod-reachable` packages for
your release and architecture, and any other modules you want. Install them
from that directory:

```
sudo dnf install ./pdsh-*.rpm
```

- If the distribution's `pdsh-rcmd-rsh` package is installed, remove it
  first, or add `--allowerasing` to have `dnf` remove it.
- `pdsh-mod-nodeclass` needs `gpfs.base`, so install it only on GPFS nodes.

### Checking the downloads

The packages are not signed. To check them against `SHA256SUMS`:

```
sha256sum --ignore-missing -c SHA256SUMS
```
