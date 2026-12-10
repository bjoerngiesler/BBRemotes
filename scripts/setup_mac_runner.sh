#!/bin/bash
# setup_mac_runner.sh -- makes this Mac the macOS build machine for BBRemotes' CI (a GitHub self-hosted runner), or
# for another repository's: BBDroids' Simulator workflow uses one the same way (label "bbdroids-mac").
#
# The macOS job of .github/workflows/build.yml runs on a runner with the label "bbremotes-mac" for pushes to main,
# version tags and manual runs; pull requests keep using GitHub's hosted macos-latest, so code from a fork never
# runs here. Run this once, in a terminal, as the user who is logged in on the Mac (the runner is a launchd agent
# of that user: it runs while the user is logged in and the Mac is awake).
#
#   scripts/setup_mac_runner.sh            install, register and start the runner
#   scripts/setup_mac_runner.sh remove     stop it and unregister it from GitHub
#   scripts/setup_mac_runner.sh BBDroids   the same for bjoerngiesler/BBDroids (its own runner, folder and label;
#                                          "BBDroids remove" removes it). Both can run on the same Mac
#
# Needs Homebrew. Registering needs the repository's owner (or an admin): with gh logged in as one, the
# registration token is fetched by itself; otherwise paste the token from GitHub: Settings > Actions > Runners >
# New self-hosted runner (the --token value on that page; it is valid for an hour).
set -euo pipefail

NAME="BBRemotes"
if [ -n "${1:-}" ] && [ "$1" != "remove" ]; then NAME="$1"; shift; fi
REPO="bjoerngiesler/$NAME"
LOWER=$(echo "$NAME" | tr '[:upper:]' '[:lower:]')
VERSION="2.338.2"
SHA256="25a065af409ffa317ab4d5a3b614dd15fc9c40f2172bc1b35a1b1258e919a388"   # actions-runner-osx-arm64, from the release page
DIR="$HOME/actions-runner-$LOWER"
LABEL="$LOWER-mac"

token() {   # $1: registration-token or remove-token
    local t=""
    if command -v gh >/dev/null; then t=$(gh api -X POST "repos/$REPO/actions/runners/$1" -q .token 2>/dev/null || true); fi
    if [ -z "$t" ]; then
        echo "gh couldn't get a token (not logged in as the repository's owner?)." >&2
        read -r -s -p "Paste the token from GitHub > Settings > Actions > Runners: " t; echo >&2
    fi
    echo "$t"
}

if [ "${1:-}" = "remove" ]; then
    cd "$DIR"
    ./svc.sh stop || true
    ./svc.sh uninstall || true
    ./config.sh remove --token "$(token remove-token)"
    echo "Runner removed. $DIR can be deleted."
    exit 0
fi

[ "$(uname -s)/$(uname -m)" = "Darwin/arm64" ] || { echo "This script is for a Mac with Apple silicon." >&2; exit 1; }
command -v brew >/dev/null || { echo "Homebrew is needed: https://brew.sh" >&2; exit 1; }

echo "== Build tools (GitHub's macOS runners have them; the macOS job needs them)"
brew install cmake pkgconf

echo "== Runner $VERSION in $DIR"
mkdir -p "$DIR"
cd "$DIR"
if [ ! -x ./config.sh ]; then
    tarball="actions-runner-osx-arm64-$VERSION.tar.gz"
    curl -fsSL -o "$tarball" "https://github.com/actions/runner/releases/download/v$VERSION/$tarball"
    echo "$SHA256  $tarball" | shasum -a 256 -c -
    tar xzf "$tarball"
    rm "$tarball"
fi

echo "== Registering with $REPO (label $LABEL)"
./config.sh --unattended --replace --url "https://github.com/$REPO" --token "$(token registration-token)" \
            --name "$(scutil --get LocalHostName)-$LOWER" --labels "$LABEL"

echo "== Starting it as a launchd agent (also after a restart, once you are logged in)"
./svc.sh install
./svc.sh start

echo "== Fork pull requests: require approval before their workflows run"
if gh api -X PUT "repos/$REPO/actions/permissions/fork-pr-contributor-approval" -f approval_policy=all_external_contributors >/dev/null 2>&1; then
    echo "Set: GitHub asks you before a pull request from outside runs any workflow."
else
    echo "Couldn't set it with gh. Please set it by hand: Settings > Actions > General > 'Approval for running fork" >&2
    echo "pull request workflows from contributors' > 'Require approval for all external contributors'." >&2
fi

echo
echo "Done. The runner shows as Idle in GitHub > Settings > Actions > Runners."
echo "Keep the Mac awake while builds may run (System Settings > Energy, or 'caffeinate' while you push)."
