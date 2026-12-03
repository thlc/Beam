#!/bin/bash
# Build Beamap and pack it as a Haiku package (.hpkg). Run on Haiku from
# anywhere inside the source tree:
#   scripts/make-hpkg.sh [revision]        (default revision: 1)
# The version comes from resources/BmAppResources.rdef. Result:
#   generated/beamap-<version>-<revision>-<arch>.hpkg
# Install with: pkgman install generated/beamap-*.hpkg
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
hpkg="$top/generated/beamap-$version-$revision-$arch.hpkg"

rm -rf "$stage" "$hpkg"
mkdir -p "$stage/apps" "$stage/data/deskbar/menu/Applications"
cp -a "$distro" "$stage/apps/Beamap"
ln -s ../../../../apps/Beamap/Beamap "$stage/data/deskbar/menu/Applications/Beamap"

cat > "$stage/.PackageInfo" <<EOF
name			beamap
version			$version-$revision
architecture	$arch
summary			"Beamap, a mail client with native IMAP support"
description		"Beamap is a mail client for Haiku, forked from Beam (BEware, Another Mailer). It mirrors IMAP accounts locally as regular Haiku mail files and sends mail via SMTP."
packager		"$(id -un) <$(id -un)@$(hostname)>"
vendor			"Thomas Lecomte"
urls			{
	"https://github.com/thlc/Beamap"
}
source-urls		{
	"https://github.com/thlc/Beamap"
}
licenses		{
	"GNU GPL v2"
}
copyrights		{
	"2000-2026 project beam"
}
provides		{
	beamap = $version-$revision
	app:Beamap = $version
}
requires		{
	haiku
	lib:libcrypto >= 3
	lib:libiconv >= 2
	lib:liblayout >= 1.4
	lib:libpcre >= 1
	lib:libpcreposix
	lib:libssl >= 3
	lib:libwebkitlegacy
}
EOF

package create -C "$stage" "$hpkg"
echo "$hpkg"
