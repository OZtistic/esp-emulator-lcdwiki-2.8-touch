#!/usr/bin/env bash
# Check a FAT32 card image with fsck.fat and mtools (mdir, mtype).
# Install dosfstools and mtools for the current user in WSL Debian without root:
#   mkdir -p ~/.local/debs ~/.local/opt/dosfstools ~/.local/opt/mtools
#   cd ~/.local/debs
#   apt-get download dosfstools mtools
#   dpkg-deb -x dosfstools_*.deb ~/.local/opt/dosfstools
#   dpkg-deb -x mtools_*.deb ~/.local/opt/mtools
set -u

if [ "$#" -ne 1 ]; then
    echo "usage: $0 IMAGE" >&2
    exit 2
fi

image="$1"
if [ ! -f "$image" ]; then
    echo "check-fat32-wsl: image not found: $image" >&2
    exit 2
fi

fail() {
    echo "check-fat32-wsl: $*" >&2
    exit 1
}

fsck="${FSCK_VFAT:-}"
if [ -z "$fsck" ]; then
    if command -v fsck.vfat >/dev/null 2>&1; then
        fsck="$(command -v fsck.vfat)"
    elif [ -x "$HOME/.local/opt/dosfstools/usr/sbin/fsck.vfat" ]; then
        fsck="$HOME/.local/opt/dosfstools/usr/sbin/fsck.vfat"
    else
        echo "check-fat32-wsl: fsck.vfat not found" >&2
        echo "Install dosfstools for this user:" >&2
        echo "  mkdir -p ~/.local/debs ~/.local/opt/dosfstools" >&2
        echo "  cd ~/.local/debs && apt-get download dosfstools" >&2
        echo "  dpkg-deb -x dosfstools_*.deb ~/.local/opt/dosfstools" >&2
        exit 2
    fi
fi

output="$("$fsck" -n -v -l "$image" 2>&1)"
status=$?
printf '%s\n' "$output"

if [ "$status" -ne 0 ]; then
    fail "fsck.vfat failed with exit code $status"
fi

case "$output" in
    *"Auto-removing"*|*"There are differences"*|*"Free cluster summary wrong"*|\
    *"Reclaimed"*|*"Truncating"*|*"Unrecovered"*|*"Bad cluster"*)
        fail "fsck.vfat reported a filesystem problem"
        ;;
esac

mtools_dir="${MTOOLS_DIR:-}"
if [ -z "$mtools_dir" ]; then
    if command -v mdir >/dev/null 2>&1; then
        mtools_dir="$(dirname "$(command -v mdir)")"
    elif [ -x "$HOME/.local/opt/mtools/usr/bin/mdir" ]; then
        mtools_dir="$HOME/.local/opt/mtools/usr/bin"
    else
        echo "check-fat32-wsl: mdir and mtype were not found" >&2
        echo "Install mtools for this user:" >&2
        echo "  mkdir -p ~/.local/debs ~/.local/opt/mtools" >&2
        echo "  cd ~/.local/debs && apt-get download mtools" >&2
        echo "  dpkg-deb -x mtools_*.deb ~/.local/opt/mtools" >&2
        exit 2
    fi
fi
mdir="$mtools_dir/mdir"
mtype="$mtools_dir/mtype"
if [ ! -x "$mdir" ] || [ ! -x "$mtype" ]; then
    echo "check-fat32-wsl: mdir or mtype is missing in $mtools_dir" >&2
    exit 2
fi
check_entry() {
    local list="$1" name="$2" where="$3"
    if ! printf '%s\n' "$list" | grep -Fq -- "$name"; then
        fail "mdir: '$name' is missing in $where"
    fi
}

check_absent() {
    local list="$1" name="$2" where="$3"
    if printf '%s\n' "$list" | grep -Fq -- "$name"; then
        fail "mdir: deleted name '$name' is still visible in $where"
    fi
}

root_list="$("$mdir" -i "$image" :: 2>&1)" || fail "mdir root failed: $root_list"
printf '%s\n' "$root_list"
check_entry "$root_list" "Volume in drive : is ES3C28P" "root"
for name in "pictures" "hello.txt" "ES3C28P Long File Name.txt" "café.txt" "many"; do
    check_entry "$root_list" "$name" "root"
done
check_absent "$root_list" "delete-me.txt" "root"

pic_list="$("$mdir" -i "$image" ::/pictures 2>&1)" || fail "mdir pictures failed: $pic_list"
check_entry "$pic_list" "deep level" "pictures"
check_entry "$pic_list" "note.txt" "pictures"

many_list="$("$mdir" -i "$image" ::/many 2>&1)" || fail "mdir many failed: $many_list"
for ((i = 0; i < 30; ++i)); do
    name="file number $i with long name.txt"
    if [ "$i" -eq 3 ] || [ "$i" -eq 4 ]; then
        check_absent "$many_list" "$name" "many"
    else
        check_entry "$many_list" "$name" "many"
    fi
done
echo "check-fat32-wsl: mdir names ok"

tmpdir="$(mktemp -d)"
trap 'rm -rf "$tmpdir"' EXIT

check_file() {
    local path="$1" expected="$2" label="$3"
    if ! "$mtype" -i "$image" "::$path" > "$tmpdir/got" 2> "$tmpdir/err"; then
        fail "mtype failed for $label: $(cat "$tmpdir/err")"
    fi
    printf '%s' "$expected" > "$tmpdir/want"
    if ! cmp -s "$tmpdir/want" "$tmpdir/got"; then
        fail "mtype content mismatch for $label"
    fi
    echo "check-fat32-wsl: mtype ok: $label"
}

check_file "/hello.txt" $'hello from the SD card manager\n' "hello.txt"
check_file "/ES3C28P Long File Name.txt" $'long name content\n' "ES3C28P Long File Name.txt"
check_file "/café.txt" $'coffee\n' "café.txt"
check_file "/pictures/note.txt" $'a note in the folder\n' "pictures/note.txt"
check_file "/pictures/deep level/x.txt" $'deep\n' "pictures/deep level/x.txt"
check_file "/many/file number 10 with long name.txt" "data 10" "many/file number 10 with long name.txt"
check_file "/many/file number 29 with long name.txt" "data 29" "many/file number 29 with long name.txt"

echo "check-fat32-wsl: all checks passed"
