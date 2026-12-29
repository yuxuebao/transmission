# Linux Packages (yuxuebao/transmission)

This fork builds Ubuntu 26.04 `.deb` packages and portable tarballs for `amd64` and `arm64` via the `Release (Linux)` GitHub Actions workflow (`.github/workflows/release-linux.yml`). The `Sanity` workflow (`.github/workflows/actions.yml`) runs Linux, BSD, and Android CI jobs only; macOS and Windows CI jobs have been removed.

## Variants

| Variant | Package name | Contents |
| --- | --- | --- |
| Full | `transmission` | `transmission-daemon`, `transmission-cli`, the `transmission-*` utilities, GTK and Qt desktop clients, web UI, systemd unit, desktop entries, and icons |
| Daemon/CLI | `transmission-daemon-cli` | `transmission-daemon`, `transmission-cli`, the `transmission-*` command-line utilities, web UI, and systemd unit, without GTK/Qt clients or their dependencies |

Shared library dependencies are computed from the binaries included in each variant with `dpkg-shlibdeps`, so the daemon/CLI package does not pull in GTK or Qt libraries.

Both variants declare `Conflicts` and `Replaces` against each other and against Ubuntu's split `transmission-*` packages, so `apt` can switch between variants without file conflicts. They also declare `Provides` for the corresponding Ubuntu package names (`transmission-daemon`, `transmission-cli`, `transmission-common`, plus `transmission-gtk` and `transmission-qt` for the full variant) so third-party packages that depend on those names remain satisfiable.

## Installing a .deb package

```bash
sudo apt install ./transmission_${version}_${arch}.deb          # full
sudo apt install ./transmission-daemon-cli_${version}_${arch}.deb  # daemon/CLI
```

The package `postinst` creates the `transmission` system user/group, creates `/var/lib/transmission-daemon` with mode `750`, and reloads the systemd daemon. The `transmission-daemon.service` unit runs as `User=transmission`.

## Installing a portable tarball

```bash
sudo tar -C / --strip-components=1 -xzf transmission-${version}-ubuntu-26.04-${arch}.tar.gz
```

Tarballs contain only the `usr` tree and do **not** run `postinst`. Before starting `transmission-daemon.service`, create the service account and data directory manually:

```bash
sudo adduser --system --group --home /var/lib/transmission-daemon --no-create-home --quiet transmission
sudo install -d -o transmission -g transmission -m 750 /var/lib/transmission-daemon
sudo systemctl daemon-reload
```

Then enable and start the daemon:

```bash
sudo systemctl enable --now transmission-daemon
```

## Verifying downloads

The `SHA256SUMS` file attached to each release lists SHA-256 checksums for all assets. Verify with:

```bash
sha256sum -c SHA256SUMS
```
