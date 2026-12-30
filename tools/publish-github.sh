#!/bin/bash
# Pushes both local histories to one GitHub repository without the author's private e-mail.
# The rewrite happens in a temporary clone and gives the same hashes every time,
# so later runs only add new commits. Usage: publish-github.sh <owner/repo> <public e-mail> [gh.exe]
set -euo pipefail
repo=$1; mail=$2; gh=${3:-gh}
export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=safe.directory GIT_CONFIG_VALUE_0='*'
export FILTER_BRANCH_SQUELCH_WARNING=1 PUBLIC_MAIL=$mail
root=$(cd "$(dirname "$0")/.." && pwd); private=$(git -C "$root" config user.email)
export PRIVATE_MAIL=$private
work="$root/build/github-$$"; trap 'rm -rf "$work"' EXIT
push() { # <source repository> <local branch> <branch on GitHub>
	git clone -q --no-local --single-branch -b "$2" "$1" "$work/$3"
	cd "$work/$3"
	git filter-branch -f --env-filter '
		if [ "$GIT_AUTHOR_EMAIL" = "$PRIVATE_MAIL" ]; then export GIT_AUTHOR_EMAIL="$PUBLIC_MAIL"; fi
		if [ "$GIT_COMMITTER_EMAIL" = "$PRIVATE_MAIL" ]; then export GIT_COMMITTER_EMAIL="$PUBLIC_MAIL"; fi' -- "$2" >/dev/null
	if git log --format='%ae %ce %B' "$2" | grep -qiF "$private" || git grep -qiF "$private" "$2"; then echo 'Private e-mail found, nothing pushed' >&2; exit 1; fi
	[ "$(git rev-parse "$2^{tree}")" = "$(git -C "$1" rev-parse "$2^{tree}")" ]
	git -c credential.helper= -c credential.helper="!'$gh' auth git-credential" push -q "https://github.com/$repo.git" "$2:refs/heads/$3"
	echo "$3 $(git rev-parse "$2") $(git rev-list --count "$2") commits"
}
push "$root" development/0.6-dev main
push "$root/sources/reprisal-kit" development/0.6-dev engine
