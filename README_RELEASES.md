# DEVICEControl release process

## Current release candidate

- Version: `0.8.1`
- Tag: `v0.8.1`
- Release notes: [`RELEASE_NOTES_v0.8.1.md`](RELEASE_NOTES_v0.8.1.md)

The version in `CMakeLists.txt` is authoritative. The release workflow checks
that a pushed tag matches it before building.

## Prepare and verify locally

The `v0.8.1` GitHub Release is configured to publish a **Windows x64** package
only. The regular CI workflow remains responsible for cross-platform checks.

```bash
git status --short
cmake --preset windows-release
cmake --build --preset windows-release --parallel
ctest --preset windows-release --output-on-failure
```

Review the changes and stage only project files intended for the release. Do not
stage local project spreadsheets, `.emberremote` files, or generated `build/`
outputs.

## Publish through GitHub Actions

After the release commit is on `feature/vban-provider`, push the branch and
create and push the matching tag:

```bash
git push -u origin feature/vban-provider
git tag -a v0.8.1 -m "DEVICEControl 0.8.1"
git push origin v0.8.1
```

Pushing the tag starts `.github/workflows/release.yml`. It verifies the version,
builds and tests Windows x64, packages the GUI and CLI, calculates SHA-256
checksums, and creates the GitHub Release. For `v0.8.1`, the workflow uses
`RELEASE_NOTES_v0.8.1.md`; other tags use GitHub-generated notes unless a
matching versioned notes file is added.

The resulting release includes ZIP packages and `SHA256SUMS.txt`. Build
artifacts belong on the GitHub Release, not in the source repository.

## Before pushing the tag

- Confirm the intended release commit is on `main`.
- Confirm the tag version matches `CMakeLists.txt`.
- Review the versioned release notes.
- Check the GitHub Actions Windows x64 build and test run.
- Confirm the GitHub Release contains the Windows ZIP and `SHA256SUMS.txt`.

The workflow publishes automatically when the tag is pushed. Do not push the
tag until the release commit and notes have been reviewed.
