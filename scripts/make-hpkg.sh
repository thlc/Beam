#!/bin/bash
# Build Beam and pack it as a Haiku package (.hpkg). Run on Haiku from
# anywhere inside the source tree:
#   scripts/make-hpkg.sh [revision]        (default revision: 1)
# The version comes from resources/BmAppResources.rdef. Result:
#   generated/beam-<version>-<revision>-<arch>.hpkg
# Install with: pkgman install generated/beam-*.hpkg
set -euo pipefail

top=$(cd "$(dirname "$0")/.." && pwd)
revision=${1:-1}
arch=$(getarch)

rdef="$top/resources/BmAppResources.rdef"
field() { sed -n "/resource app_version/,/};/s/^[[:space:]]*$1[[:space:]]*=[[:space:]]*\([0-9]*\).*/\1/p" "$rdef"; }
version="$(field major).$(field middle).$(field minor)"
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "cannot read version from $rdef" >&2; exit 1; }

cd "$top"
jam -qj1
jam distro

distro="$top/generated/distro-haiku"
stage="$top/generated/hpkg"
hpkg="$top/generated/beam-$version-$revision-$arch.hpkg"

rm -rf "$stage" "$hpkg"
mkdir -p "$stage/apps" "$stage/data/deskbar/menu/Applications"
cp -a "$distro" "$stage/apps/Beam"
ln -s ../../../../apps/Beam/Beam "$stage/data/deskbar/menu/Applications/Beam"

cat > "$stage/.PackageInfo" <<EOF
name			beam
version			$version-$revision
architecture	$arch
summary			"Beam, a mail client with native IMAP support"
description		"Beam (BEware, Another Mailer) is a mail client for Haiku. It mirrors IMAP accounts locally as regular Haiku mail files and sends mail via SMTP."
packager		"$(id -un) <$(id -un)@$(hostname)>"
vendor			"HaikuArchives"
licenses		{
	"GNU GPL v2"
}
copyrights		{
	"2000-2026 project beam"
}
provides		{
	beam = $version-$revision
	app:Beam = $version
}
requires		{
	haiku
	lib:libcrypto >= 3
	lib:libiconv >= 2
	lib:liblayout >= 1.4
	lib:libpcre >= 1
	lib:libpcreposix
	lib:libssl >= 3
}
EOF

package create -C "$stage" "$hpkg"
echo "$hpkg"
