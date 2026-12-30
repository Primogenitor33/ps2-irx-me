#!/bin/bash
# Tests everything, then writes release/ps2-irx-me-<version>-<game>.zip for each
# real game. Contains no game data. Run from anywhere; needs the toolchain.
set -e
cd "$(dirname "$0")/.."
V=$(cat VERSION); R=$PWD/release; rm -rf "$PWD/release"; mkdir -p "$R"
make clean >/dev/null; make all-games >/dev/null; make test-all
W=$(mktemp -d)
for G in $(cd games && ls -d [!_]*/); do
	G=${G%/}; A=$W/$G; H=$A/next_to_game/irxme/$G; mkdir -p "$A/patches" "$H"
	cp dist/$G/patches/*.pnach "$A/patches/"
	cp dist/$G/next_to_game/irxme/$G/{irxme.irx,hostfs.irx} "$H/"
	printf '# One plugin per line: file.irx [args]\r\nhostfs.irx\r\n' > "$H/plugins.txt"
	if [ -d dist/$G/neutrino ]; then cp -r dist/$G/neutrino "$A/"; cp docs/HARDWARE.md "$A/"; fi
	cp docs/INSTALL.md CHANGELOG.md LICENSE "$A/"
	[ -f games/$G/README.md ] && cp games/$G/README.md "$A/GAME.md"
	(cd "$A" && zip -qr "$R/ps2-irx-me-$V-$G.zip" .)
done
(cd "$R" && sha256sum *.zip | tee SHA256SUMS)
