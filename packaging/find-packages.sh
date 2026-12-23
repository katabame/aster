#!/bin/bash
# Finds the packages release.yml already built of a commit, when it was pushed or
# when it was started by hand for this version (a fix that came after the version
# was raised, and changes nothing in packaging/):
#
#   packaging/find-packages.sh <commit> <version>
#
# Prints the number of the run that has them, or nothing (the packages are
# then to be built). Waits for a run that is still going. Needs gh, and the
# commit in the git checkout it runs in. Only reads.
set -euo pipefail

commit=$(git rev-parse "$1^{commit}")
version=$2
source_version=$(git show "$commit:CMakeLists.txt" |
    sed -n 's/^set(ASTER_SOURCE_VERSION "\(.*\)")$/\1/p')
if [ "$source_version" != "$version" ]; then
    echo "The commit is version $source_version, not $version" >&2
    exit 0
fi

# Only pushes to main, and what was started by hand there: what anyone with a pull
# request cannot start. (release.yml names the latter after the version.)
run=$(gh run list --workflow release.yml --branch main --commit "$commit" \
    --json databaseId,event,displayTitle,status,conclusion |
    jq -r --arg title "Release $version" '
        map(select(.event == "push" or
                   (.event == "workflow_dispatch" and .displayTitle == $title))) |
        sort_by(if .conclusion == "success" then 0 elif .status != "completed" then 1 else 2 end) |
        .[0].databaseId // empty')
if [ -z "$run" ]; then
    echo "No packages were built of $commit" >&2
    exit 0
fi

while state=$(gh run view "$run" --json status,conclusion --jq '.status + " " + .conclusion') &&
    [ "${state%% *}" != completed ]; do
    echo "Run $run is $state: waiting" >&2
    sleep 15
done
if [ "$state" != "completed success" ]; then
    echo "Run $run: $state" >&2
    exit 0
fi

count=$(gh api "repos/{owner}/{repo}/actions/runs/$run/artifacts" \
    --jq '[.artifacts[] | select(.expired | not) | select(.name | startswith("package-"))] | length')
if [ "$count" -ne 9 ]; then # (one for each job of release.yml)
    echo "Run $run has $count packages, not 9" >&2
    exit 0
fi
echo "Run $run has the packages" >&2
echo "$run"
