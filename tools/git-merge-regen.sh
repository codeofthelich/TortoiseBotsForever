#!/bin/sh
# Git merge driver for the generated files listed in .gitattributes (merge=tbf-regen).
#
# Git calls it as: tools/git-merge-regen.sh %O %A %B %P
#   %O = merge base, %A = our version (the result goes here), %B = their version, %P = path in the repo
#
# Generated files are rebuilt from their sources, so hand-merging them is wrong: the driver keeps our
# version, records the path and both blob ids in .git/tbf-regen-pending, and leaves the path unresolved
# (non-zero exit)
# so git cannot commit the stale bytes. The pending list is per worktree (it lives in that worktree's
# git directory). tools/regen-after-merge.sh rebuilds the file, checks it, and only then stages it and
# clears the list; git's merge conflict for the path is resolved at that point, not before.
#
# If the pending path cannot be written the driver also exits non-zero, so the merge stops instead of
# silently keeping our version. It runs with set -eu, so a missing argument or a git command it cannot
# complete stops the merge too, never a partial record.

set -eu

ours=${2:-}
theirs=${3:-}
path=${4:-}

if [ -z "$path" ]; then
    echo "tbf-regen: merge driver called without a path" >&2
    exit 1
fi

git_dir=$(git rev-parse --absolute-git-dir) || {
    echo "tbf-regen: $path: cannot find the git directory" >&2
    exit 1
}
pending=$git_dir/tbf-regen-pending

# Record the conflict's own blobs, not just the path: the regen step must be able to tell this content
# conflict from a later modify/delete conflict on the same path (which never runs this driver).
ours_hash=$(git hash-object -- "$ours") || {
    echo "tbf-regen: $path: cannot hash our version" >&2
    exit 1
}
theirs_hash=$(git hash-object -- "$theirs") || {
    echo "tbf-regen: $path: cannot hash their version" >&2
    exit 1
}
record=$(printf '%s\t%s\t%s' "$path" "$ours_hash" "$theirs_hash")

if ! grep -qxF "$record" "$pending" 2>/dev/null; then
    printf '%s\n' "$record" >> "$pending" || {
        echo "tbf-regen: $path: cannot write $pending" >&2
        exit 1
    }
fi

echo "tbf-regen: $path: kept our version and left it unresolved; run tools/regen-after-merge.sh, then commit" >&2

# %A already holds our version. Exit non-zero: git reports the path as conflicted, so the merge cannot
# auto-commit our copy before the regen step has rebuilt and staged it.
exit 1
