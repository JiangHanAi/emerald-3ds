#!/usr/bin/env python3
"""Resume publication from the exact preserved v0.6.5 artifact, not a rebuild.

The first two jobs succeeded, but the final check omitted the one versioned
Chinese follower text file intentionally present only in the desktop payload.
No ROM or private source is downloaded or rebuilt in this recovery.
"""
from __future__ import annotations

import os
from pathlib import Path
import re
import subprocess
import tempfile

import publish_v065 as pub

SOURCE = "dce424010dff73d7162742e1205c8ad5315738d1"
CI_RUN = 52354801288
BUILD_RUN = "52357055400"
ARTIFACT_ID = "18081681977"
ARTIFACT_DIGEST = "809aee44dba601b9c90cb4bfeaf1927bd8cd202043c5c89a165b603303a0e2d2"
ARTIFACT_SIZE = 53463374
RECOVERY_BRANCH = "release/recover-v0.6.5"
# The verifier and documentation may change. The built game/engine, builder,
# recipes and original workflow must be byte-identical to their original source.
RECOVERY_FILES = {
    ".github/workflows/release-v065-recovery.yml",
    "tools/publish_v065.py", "tools/recover_v065.py",
    "builder/tests/test_publish_v065.py", "docs/RELEASING.md",
}
CI_JOBS = {
    "build-3ds", "release-versions", "host-tests",
    "audit-and-python (3.11)", "audit-and-python (3.15.2)",
}


def get_ref(branch):
    return pub.api(f"repos/{pub.REPO}/git/ref/heads/{branch}")["object"]


def assert_original_ci(run, jobs):
    pub.require(run["id"] == CI_RUN and run["head_sha"] == SOURCE
                and run["head_branch"] == "main" and run["event"] == "push"
                and run["name"] == "CI"
                and run["status"] == "completed" and run["conclusion"] == "success",
                "Original exact-main CI does not match")
    pub.require(len(jobs) == 5 and {job["name"] for job in jobs} == CI_JOBS
                and all(job["status"] == "completed" and job["conclusion"] == "success"
                        for job in jobs), "Original exact-main CI five jobs not successful")


def assert_original_build(run, jobs):
    pub.require(str(run["id"]) == BUILD_RUN and run["head_sha"] == SOURCE
                and run["head_branch"] == pub.BRANCH and run["event"] == "create"
                and run["name"] == "Build Release"
                and run["status"] == "completed" and run["conclusion"] == "failure",
                "Original release build identity/state mismatch")
    expected = {"build-engine": "success", "package-windows": "success",
                "publish-v065": "failure", "publish-manual": "skipped"}
    pub.require(len(jobs) == len(expected)
                and {j["name"]: j["conclusion"] for j in jobs} == expected
                and all(j["status"] == "completed" for j in jobs),
                "Original build/strict audit/package jobs are not verified")
    by_job = {job["name"]: job for job in jobs}
    required_steps = {
        "build-engine": {"Check authorized automatic build source",
                         "Build 3DSX, recipes, precompiled voxels, and WebPayload in container",
                         "Clean temporary ROM bundle", "Upload engine and WebPayload artifacts"},
        "package-windows": {"Bundle Windows Builder EXE, zip release, audit, and checksum",
                            "Clean temporary ROM bundle", "Upload final release assets"},
    }
    for name, steps in required_steps.items():
        completed = {step["name"] for step in by_job[name]["steps"]
                     if step["status"] == "completed" and step["conclusion"] == "success"}
        pub.require(steps <= completed, "Original strict release step not successful: " + name)


def verify_original():
    ref = get_ref(pub.BRANCH)
    pub.require(ref["type"] == "commit" and ref["sha"] == SOURCE, "Original build ref moved")
    original_ci = pub.api(f"repos/{pub.REPO}/actions/runs/{CI_RUN}")
    ci_jobs = pub.api(f"repos/{pub.REPO}/actions/runs/{CI_RUN}/jobs")["jobs"]
    assert_original_ci(original_ci, ci_jobs)
    original_build = pub.api(f"repos/{pub.REPO}/actions/runs/{BUILD_RUN}")
    build_jobs = pub.api(f"repos/{pub.REPO}/actions/runs/{BUILD_RUN}/jobs")["jobs"]
    assert_original_build(original_build, build_jobs)


def assert_artifact(meta):
    pub.require(str(meta["id"]) == ARTIFACT_ID and meta["name"] == pub.ARTIFACT
                and not meta["expired"] and meta["size_in_bytes"] == ARTIFACT_SIZE
                and pub.digest_value(meta["digest"]) == ARTIFACT_DIGEST
                and str(meta["workflow_run"]["id"]) == BUILD_RUN
                and meta["workflow_run"]["head_sha"] == SOURCE
                and meta["workflow_run"]["head_branch"] == pub.BRANCH,
                "Preserved artifact metadata mismatch")


def assert_recovery_tree(sha):
    subprocess.run(["git", "merge-base", "--is-ancestor", SOURCE, sha], check=True)
    changes = subprocess.check_output(["git", "diff", "--name-only", SOURCE, sha],
                                      text=True).splitlines()
    pub.require(set(changes) == RECOVERY_FILES,
                "Recovery must change only the approved audit code, test, workflow and documentation")


def main():
    sha = os.environ["GITHUB_SHA"]
    recovery_run = os.environ["GITHUB_RUN_ID"]
    pub.require(os.environ["GITHUB_REPOSITORY"] == pub.REPO
                and os.environ["GITHUB_EVENT_NAME"] == "create"
                and os.environ["GITHUB_REF_TYPE"] == "branch"
                and os.environ["GITHUB_REF_NAME"] == RECOVERY_BRANCH
                and re.fullmatch(r"[a-f0-9]{40}", sha)
                and recovery_run.isdigit()
                and subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip() == sha,
                "Unauthorized source or event for release recovery")
    assert_recovery_tree(sha)
    pub.current_source(sha, RECOVERY_BRANCH)
    pub.require(not pub.tag_refs() and not pub.existing_releases(),
                "A tag or release already exists; refusing overwrite")
    verify_original()
    verifier_ci = pub.exact_main_ci(sha, release_branch=RECOVERY_BRANCH)

    def validate_provenance():
        assert_recovery_tree(sha)
        pub.current_source(sha, RECOVERY_BRANCH)
        verify_original()
        pub.require(pub.exact_main_ci(sha, wait=False, release_branch=RECOVERY_BRANCH) == verifier_ci,
                    "Recovery verifier CI changed")
        assert_artifact(pub.api(f"repos/{pub.REPO}/actions/artifacts/{ARTIFACT_ID}"))

    assert_artifact(pub.api(f"repos/{pub.REPO}/actions/artifacts/{ARTIFACT_ID}"))
    with tempfile.TemporaryDirectory() as td:
        work = Path(td)
        archive = work / "preserved.zip"
        meta = pub.acquire_artifact(archive, SOURCE, BUILD_RUN, ARTIFACT_ID, ARTIFACT_DIGEST)
        assert_artifact(meta)
        output = work / "audited"
        facts = pub.verify_artifact(archive, output, ARTIFACT_SIZE, ARTIFACT_DIGEST)
        pub.publish_audited(output, facts, meta, SOURCE, CI_RUN, BUILD_RUN, validate_provenance,
                            {"recovery_source": sha, "recovery_ci_run_id": verifier_ci,
                             "recovery_run_id": recovery_run})


if __name__ == "__main__":
    main()
