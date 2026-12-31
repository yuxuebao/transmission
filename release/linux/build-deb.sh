#!/usr/bin/env bash
set -euo pipefail

usage() {
    echo "usage: $0 <staged-root> <version> <arch> <output-dir> [full|daemon-cli]" >&2
    exit 2
}

if [[ $# -lt 4 || $# -gt 5 ]]; then
    usage
fi

STAGE=$1
VERSION=$2
ARCH=$3
OUTDIR=$4
VARIANT=${5:-full}

case "$VARIANT" in
    full | daemon-cli) ;;
    *)
        echo "unknown variant: $VARIANT" >&2
        usage
        ;;
esac

if [[ ! -d "$STAGE/usr/bin" ]]; then
    echo "missing staged binaries in $STAGE/usr/bin" >&2
    exit 1
fi

mkdir -p "$OUTDIR"

WORK_ROOT=$STAGE
TEMP_ROOT=""
SHLIBS_FILE=""
cleanup() {
    if [[ -n "$SHLIBS_FILE" ]]; then
        rm -f "$SHLIBS_FILE"
    fi
    if [[ -n "$TEMP_ROOT" ]]; then
        rm -r "$TEMP_ROOT"
    else
        if [[ -d "$STAGE/debian" ]]; then
            rm -r "$STAGE/debian"
        fi
        if [[ -d "$STAGE/DEBIAN" ]]; then
            rm -r "$STAGE/DEBIAN"
        fi
    fi
}
trap cleanup EXIT

if [[ "$VARIANT" == "daemon-cli" ]]; then
    TEMP_ROOT=$(mktemp -d)
    WORK_ROOT=$TEMP_ROOT
    mkdir -p "$WORK_ROOT/usr/bin" "$WORK_ROOT/usr/lib/systemd/system" "$WORK_ROOT/usr/share"

    for binary in \
        transmission-daemon \
        transmission-cli \
        transmission-create \
        transmission-edit \
        transmission-remote \
        transmission-show; do
        if [[ ! -x "$STAGE/usr/bin/$binary" ]]; then
            echo "missing staged binary $STAGE/usr/bin/$binary" >&2
            exit 1
        fi
        cp -a "$STAGE/usr/bin/$binary" "$WORK_ROOT/usr/bin/"
    done

    cp -a "$STAGE/usr/lib/systemd/system/transmission-daemon.service" "$WORK_ROOT/usr/lib/systemd/system/"

    if [[ -d "$STAGE/usr/share/transmission" ]]; then
        cp -a "$STAGE/usr/share/transmission" "$WORK_ROOT/usr/share/"
    fi
    if [[ -d "$STAGE/usr/share/doc/transmission" ]]; then
        mkdir -p "$WORK_ROOT/usr/share/doc"
        cp -a "$STAGE/usr/share/doc/transmission" "$WORK_ROOT/usr/share/doc/"
    fi
    if [[ -d "$STAGE/usr/share/man/man1" ]]; then
        mkdir -p "$WORK_ROOT/usr/share/man/man1"
        for man in \
            transmission-daemon.1 \
            transmission-cli.1 \
            transmission-create.1 \
            transmission-edit.1 \
            transmission-remote.1 \
            transmission-show.1; do
            if [[ -f "$STAGE/usr/share/man/man1/$man" ]]; then
                cp -a "$STAGE/usr/share/man/man1/$man" "$WORK_ROOT/usr/share/man/man1/"
            fi
        done
    fi
fi

# Debian convention: run the daemon as debian-transmission (the user our
# postinst creates), not upstream's 'transmission'. A fresh install has no
# drop-in to override the unit, so the unit itself must name the right user.
UNIT="$WORK_ROOT/usr/lib/systemd/system/transmission-daemon.service"
if [[ -f "$UNIT" ]]; then
    sed -i 's/^User=transmission$/User=debian-transmission/' "$UNIT"
fi

# dpkg-shlibdeps expects a debian/control file and binaries relative to it.
mkdir -p "$WORK_ROOT/debian"
cat > "$WORK_ROOT/debian/control" <<'EOF'
Source: transmission
Section: net
Priority: optional
Maintainer: yuxuebao <yuxuebao@users.noreply.github.com>
Standards-Version: 4.6.2

Package: transmission
Architecture: any
EOF

SHLIBS_FILE=$(mktemp)
(
    cd "$WORK_ROOT"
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

rm -r "$WORK_ROOT/debian"

INSTALLED_SIZE=$(du -sk "$WORK_ROOT/usr" | cut -f1)
mkdir -p "$WORK_ROOT/DEBIAN"

if [[ "$VARIANT" == "daemon-cli" ]]; then
    PACKAGE=transmission-daemon-cli
    DEB="$OUTDIR/transmission-daemon-cli_${VERSION}_${ARCH}.deb"
    TARBALL="$OUTDIR/transmission-daemon-cli-${VERSION}-ubuntu-26.04-${ARCH}.tar.gz"
    TARBALL_PREFIX="transmission-daemon-cli-${VERSION}-ubuntu-26.04-${ARCH}"
    DESCRIPTION_SHORT="Transmission BitTorrent client (daemon/CLI, Ubuntu 26.04 build)"
    DESCRIPTION_LONG=" This package contains transmission-daemon, transmission-cli, the
 transmission-* command-line utilities, the web UI, and the systemd unit,
 without the GTK or Qt desktop clients, built from yuxuebao/transmission
 on Ubuntu 26.04."
    CONFLICTS="transmission, transmission-daemon, transmission-cli, transmission-common"
    PROVIDES="transmission-daemon, transmission-cli, transmission-common"
else
    PACKAGE=transmission
    DEB="$OUTDIR/transmission_${VERSION}_${ARCH}.deb"
    TARBALL="$OUTDIR/transmission-${VERSION}-ubuntu-26.04-${ARCH}.tar.gz"
    TARBALL_PREFIX="transmission-${VERSION}-ubuntu-26.04-${ARCH}"
    DESCRIPTION_SHORT="Transmission BitTorrent client (Ubuntu 26.04 build)"
    DESCRIPTION_LONG=" This package contains transmission-daemon, transmission-cli, the
 transmission-* utilities, and the GTK and Qt desktop clients, built
 from yuxuebao/transmission on Ubuntu 26.04."
    CONFLICTS="transmission-daemon-cli, transmission-daemon, transmission-cli, transmission-common, transmission-gtk, transmission-qt"
    PROVIDES="transmission-daemon, transmission-cli, transmission-common, transmission-gtk, transmission-qt"
fi

cat > "$WORK_ROOT/DEBIAN/control" <<EOF
Package: $PACKAGE
Version: $VERSION
Architecture: $ARCH
Maintainer: yuxuebao <yuxuebao@users.noreply.github.com>
Installed-Size: $INSTALLED_SIZE
Depends: $DEPENDS, adduser
Provides: $PROVIDES
Conflicts: $CONFLICTS
Replaces: $CONFLICTS
Section: net
Priority: optional
Homepage: https://github.com/yuxuebao/transmission
Description: $DESCRIPTION_SHORT
 Transmission is a fast, easy and free BitTorrent client.
 .
$DESCRIPTION_LONG
EOF

cat > "$WORK_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e

if ! getent passwd debian-transmission >/dev/null; then
    adduser --system --group --home /var/lib/transmission-daemon --no-create-home --quiet debian-transmission
fi
# Only create the state dir when it does not exist yet. Never chown an
# existing dir: the service may run as a different user (e.g. the
# debian-transmission convention or a unit drop-in), and resetting
# ownership here breaks daemon access to its config/state.
if [ ! -d /var/lib/transmission-daemon ]; then
    install -d -o debian-transmission -g debian-transmission -m 750 /var/lib/transmission-daemon
fi
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload >/dev/null 2>&1 || true
fi
exit 0
EOF
chmod 0755 "$WORK_ROOT/DEBIAN/postinst"

dpkg-deb --root-owner-group --build "$WORK_ROOT" "$DEB"

tar -C "$WORK_ROOT" \
    --exclude=DEBIAN \
    --transform "s,^usr,${TARBALL_PREFIX}/usr," \
    -czf "$TARBALL" \
    usr

echo "built $DEB"
echo "built $TARBALL"
