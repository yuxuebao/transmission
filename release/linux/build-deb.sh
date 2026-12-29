#!/usr/bin/env bash
set -euo pipefail

usage() {
    echo "usage: $0 <staged-root> <version> <arch> <output-dir>" >&2
    exit 2
}

if [[ $# -ne 4 ]]; then
    usage
fi

STAGE=$1
VERSION=$2
ARCH=$3
OUTDIR=$4

if [[ ! -d "$STAGE/usr/bin" ]]; then
    echo "missing staged binaries in $STAGE/usr/bin" >&2
    exit 1
fi

mkdir -p "$OUTDIR"

# dpkg-shlibdeps expects a debian/control file and binaries relative to it.
mkdir -p "$STAGE/debian"
cat > "$STAGE/debian/control" <<'EOF'
Source: transmission
Section: net
Priority: optional
Maintainer: yuxuebao <yuxuebao@users.noreply.github.com>
Standards-Version: 4.6.2

Package: transmission
Architecture: any
EOF

SHLIBS_FILE=$(mktemp)
cleanup() {
    rm -f "$SHLIBS_FILE"
    if [[ -d "$STAGE/debian" ]]; then
        rm -r "$STAGE/debian"
    fi
}
trap cleanup EXIT

(
    cd "$STAGE"
    args=()
    while IFS= read -r binary; do
        args+=(-e "$binary")
    done < <(find usr/bin -maxdepth 1 -type f -perm -111 | sort)
    dpkg-shlibdeps -O "${args[@]}"
) > "$SHLIBS_FILE"

DEPENDS=$(sed -n 's/^shlibs:Depends=//p' "$SHLIBS_FILE")
if [[ -z "$DEPENDS" ]]; then
    echo "failed to compute shared library dependencies" >&2
    exit 1
fi

rm -r "$STAGE/debian"

INSTALLED_SIZE=$(du -sk "$STAGE/usr" | cut -f1)
mkdir -p "$STAGE/DEBIAN"

cat > "$STAGE/DEBIAN/control" <<EOF
Package: transmission
Version: $VERSION
Architecture: $ARCH
Maintainer: yuxuebao <yuxuebao@users.noreply.github.com>
Installed-Size: $INSTALLED_SIZE
Depends: $DEPENDS, adduser
Section: net
Priority: optional
Homepage: https://github.com/yuxuebao/transmission
Description: Transmission BitTorrent client (Ubuntu 24.04 build)
 Transmission is a fast, easy and free BitTorrent client.
 .
 This package contains transmission-daemon, transmission-cli, the
 transmission-* utilities, and the GTK and Qt desktop clients, built
 from yuxuebao/transmission on Ubuntu 24.04.
EOF

cat > "$STAGE/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e

if ! getent passwd transmission >/dev/null; then
    adduser --system --group --home /var/lib/transmission-daemon --no-create-home --quiet transmission
fi
install -d -o transmission -g transmission -m 750 /var/lib/transmission-daemon
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload >/dev/null 2>&1 || true
fi
exit 0
EOF
chmod 0755 "$STAGE/DEBIAN/postinst"

DEB="$OUTDIR/transmission_${VERSION}_${ARCH}.deb"
dpkg-deb --root-owner-group --build "$STAGE" "$DEB"

TARBALL="$OUTDIR/transmission-${VERSION}-ubuntu-24.04-${ARCH}.tar.gz"
tar -C "$STAGE" \
    --exclude=DEBIAN \
    --transform "s,^usr,transmission-${VERSION}-ubuntu-24.04-${ARCH}/usr," \
    -czf "$TARBALL" \
    usr

echo "built $DEB"
echo "built $TARBALL"
