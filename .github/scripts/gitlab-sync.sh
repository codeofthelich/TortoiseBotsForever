#!/usr/bin/env bash
# GitLab sync, run by .github/workflows/gitlab-sync.yml.
# 1. Copies GitHub dev and main to GitLab.
# 2. Each ready (non-draft) GitLab merge request to dev becomes a GitHub pull request from
#    branch gitlab/<source branch>; later pushes to the MR update it.
# 3. A merged or closed pull request closes its merge request, and a closed merge request
#    closes its pull request.
# 4. Issues are copied and kept open/closed in step both ways (see the last section).
# Needs GH_TOKEN, GH_ISSUES_TOKEN, GITLAB_TOKEN, GITLAB_PROJECT and GITHUB_REPOSITORY. DRY_RUN=1 only prints
# what it would change.
set -euo pipefail

api="https://gitlab.com/api/v4/projects/${GITLAB_PROJECT//\//%2F}"
gl_git="https://oauth2:${GITLAB_TOKEN}@gitlab.com/${GITLAB_PROJECT}.git"
gh_git="https://x-access-token:${GH_TOKEN}@github.com/${GITHUB_REPOSITORY}.git"

gl() { curl -fsS --max-time 30 --retry 3 -H "Authorization: Bearer ${GITLAB_TOKEN}" "$@"; }
run() {
  if [[ "${DRY_RUN:-}" == 1 ]]; then echo "DRY_RUN: $*" | sed "s/${GITLAB_TOKEN}/***/g; s/${GH_TOKEN}/***/g"; else "$@"; fi
}
note() { run gl -X POST "${api}/merge_requests/$1/notes" --data-urlencode "body=$2" -o /dev/null; }
close_mr() { note "$1" "$2"; run gl -X PUT "${api}/merge_requests/$1" -d state_event=close -o /dev/null; }

work=$(mktemp -d)
git init -q "${work}"
cd "${work}"

for branch in dev main; do
  git fetch -q "${gh_git}" "${branch}"
  run git push -q "${gl_git}" "FETCH_HEAD:refs/heads/${branch}"
done

project_id=$(gl "${api}" | jq -r .id)

gl "${api}/merge_requests?state=opened&target_branch=dev&wip=no&per_page=100" |
  jq -c --argjson pid "${project_id}" '.[] | select(.source_project_id == $pid)' |
  while read -r mr; do
    iid=$(jq -r .iid <<<"${mr}")
    src=$(jq -r .source_branch <<<"${mr}")
    head="gitlab/${src}"
    marker="<!-- gitlab-mr:${iid} -->"
    pr=$(gh pr list -R "${GITHUB_REPOSITORY}" --head "${head}" --state all --json number,state,url,body |
      jq -c --arg m "${marker}" '[.[] | select(.body | contains($m))] | first // empty')
    state=""
    [[ -z "${pr}" ]] || state=$(jq -r .state <<<"${pr}")

    case "${state}" in
      MERGED) close_mr "${iid}" "Merged on GitHub: $(jq -r .url <<<"${pr}")"; continue ;;
      CLOSED) close_mr "${iid}" "The GitHub pull request was closed without merging: $(jq -r .url <<<"${pr}")"; continue ;;
    esac

    git fetch -q "${gl_git}" "refs/heads/${src}" || { echo "::warning::MR !${iid}: cannot fetch ${src}"; continue; }
    run git push -q -f "${gh_git}" "FETCH_HEAD:refs/heads/${head}" ||
      { echo "::warning::MR !${iid}: push to ${head} refused (changes to .github/workflows are not allowed)"; continue; }

    if [[ -z "${state}" ]]; then
      # The @ is broken so GitLab usernames do not ping GitHub accounts of the same name.
      title=$(jq -r .title <<<"${mr}" | sed 's/@/@\xe2\x80\x8b/g')
      body="$(jq -r '.description // ""' <<<"${mr}" | sed 's/@/@\xe2\x80\x8b/g')

---
From GitLab merge request !${iid} by $(jq -r .author.username <<<"${mr}"): $(jq -r .web_url <<<"${mr}")
${marker}"
      url=$(run gh pr create -R "${GITHUB_REPOSITORY}" --base dev --head "${head}" --title "${title}" --body "${body}")
      note "${iid}" "GitHub pull request: ${url}"
    fi
  done

gh pr list -R "${GITHUB_REPOSITORY}" --state open --json number,headRefName,body --limit 200 |
  jq -c '.[] | select(.headRefName | startswith("gitlab/"))' |
  while read -r pr; do
    iid=$(jq -r '.body | capture("<!-- gitlab-mr:(?<i>[0-9]+) -->").i // empty' <<<"${pr}")
    [[ -n "${iid}" ]] || continue
    mr_state=$(gl "${api}/merge_requests/${iid}" | jq -r .state)
    if [[ "${mr_state}" != opened ]]; then
      run gh pr close -R "${GITHUB_REPOSITORY}" "$(jq -r .number <<<"${pr}")" --delete-branch \
        --comment "The GitLab merge request !${iid} was ${mr_state}."
    fi
  done

# 4. Issues: every open GitHub issue gets a GitLab copy titled "[GH #N] <title>" (label
#    from-github). Closing or reopening an issue on either side does the same on the other.
#    The GitLab label gh-closed records the last synced state, so a run can tell which side
#    changed; if both changed, GitHub wins. Issues this token cannot see are left alone.
gi() { GH_TOKEN="${GH_ISSUES_TOKEN}" gh "$@"; }

gh_states=$(gi issue list -R "${GITHUB_REPOSITORY}" --state all --limit 5000 --json number,state |
  jq -c 'map({key: (.number | tostring), value: .state}) | from_entries')

page=1
while :; do
  gl "${api}/issues?scope=all&state=all&per_page=100&page=${page}" >"gl-issues-${page}.json"
  [[ $(jq length "gl-issues-${page}.json") -gt 0 ]] || break
  page=$((page + 1))
done
jq -s '[add[] | select(.title | test("^\\[GH #[0-9]+\\]"))
  | {n: (.title | capture("^\\[GH #(?<n>[0-9]+)\\]").n), iid, state, web_url,
     last_closed: (.labels | index("gh-closed") != null)}]' gl-issues-*.json >copies.json

gi issue list -R "${GITHUB_REPOSITORY}" --state open --limit 1000 --json number,title,body,labels,url,author |
  jq -c --slurpfile c copies.json '($c[0] | map(.n)) as $have | .[] | select((.number | tostring) as $n | $have | index($n) | not)' |
  while read -r issue; do
    n=$(jq -r .number <<<"${issue}")
    title="[GH #${n}] $(jq -r .title <<<"${issue}")"
    body="$(jq -r '.body // ""' <<<"${issue}" | sed 's/@/@\xe2\x80\x8b/g')

---
From GitHub issue #${n} by $(jq -r .author.login <<<"${issue}"): $(jq -r .url <<<"${issue}")"
    labels=$(jq -r '(["from-github"] + [.labels[].name]) | join(",")' <<<"${issue}")
    run gl -X POST "${api}/issues" --data-urlencode "title=${title}" --data-urlencode "description=${body}" \
      --data-urlencode "labels=${labels}" -o /dev/null
  done

jq -c '.[]' copies.json | while read -r copy; do
  n=$(jq -r .n <<<"${copy}")
  gh_state=$(jq -r --arg n "${n}" '.[$n] // empty' <<<"${gh_states}")
  [[ -n "${gh_state}" ]] || continue
  iid=$(jq -r .iid <<<"${copy}")
  gh_closed=false; [[ "${gh_state}" == CLOSED ]] && gh_closed=true
  gl_closed=false; [[ $(jq -r .state <<<"${copy}") == closed ]] && gl_closed=true
  last_closed=$(jq -r .last_closed <<<"${copy}")

  if [[ "${gh_closed}" != "${last_closed}" ]]; then
    want=${gh_closed}
    if [[ "${gl_closed}" != "${want}" ]]; then
      if [[ "${want}" == true ]]; then ev=close; verb=closed; else ev=reopen; verb=reopened; fi
      run gl -X POST "${api}/issues/${iid}/notes" --data-urlencode \
        "body=GitHub issue #${n} was ${verb}: https://github.com/${GITHUB_REPOSITORY}/issues/${n}" -o /dev/null
      run gl -X PUT "${api}/issues/${iid}" -d "state_event=${ev}" -o /dev/null
    fi
  elif [[ "${gl_closed}" != "${last_closed}" ]]; then
    want=${gl_closed}
    url=$(jq -r .web_url <<<"${copy}")
    if [[ "${want}" == true ]]; then
      run gi issue close -R "${GITHUB_REPOSITORY}" "${n}" --comment "Closed on GitLab: ${url}"
    else
      run gi issue reopen -R "${GITHUB_REPOSITORY}" "${n}" --comment "Reopened on GitLab: ${url}"
    fi
  else
    continue
  fi
  if [[ "${want}" == true ]]; then lbl=add_labels; else lbl=remove_labels; fi
  run gl -X PUT "${api}/issues/${iid}" -d "${lbl}=gh-closed" -o /dev/null
done
