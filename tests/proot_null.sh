#!/bin/sh
# Exercise actual PRoot path translation in a selected root without devfs.
set -eu
command -v proot >/dev/null && proot -r / /bin/true || exit 77
base=/tmp/mkchad-v1/container-tools-c11
mkdir -p "$base"
fixture=$(mktemp -d "$base/proot-null.XXXXXX")
trap 'rm -rf "$fixture"' EXIT
mkdir "$fixture/root"
cat >"$fixture/host.toml" <<EOF
version = 1
default_profile = "fixture"
[profiles.fixture]
root = "$fixture/root"
root_access = "inherit"
semantics = "full-root"
cwd_unmapped = "root"
path = ["/bin"]
EOF
for dir in /bin /usr/bin /lib /lib64 /usr/lib /usr/lib64; do
  [ -d "$dir" ] || continue
  cat >>"$fixture/host.toml" <<EOF
[[profiles.fixture.projections]]
visible = "$(realpath "$dir")"
target = "$dir"
access = "inherit"
required = true
EOF
done
"$1" host exec --config "$fixture/host.toml" --backend proot -- /bin/sh -ec '
  test -c /dev/null
  printf discarded >/dev/null
  /bin/sh -c "! read -r line" </dev/null
'
test ! -e "$fixture/root/dev/null"
