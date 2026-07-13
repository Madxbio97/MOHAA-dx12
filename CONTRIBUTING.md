# Contributing

## Git flow

1. Update `develop` and create a short-lived branch: `feature/<name>` or `fix/<name>`.
2. Keep commits focused and use Conventional Commit subjects such as `feat:`, `fix:`, `build:`, `docs:`, or `chore:`.
3. Build the `windows-x64-release` preset before opening a pull request.
4. Open the pull request against `develop`; CI must pass before merge.
5. Prepare a release on `release/vX.Y.Z`, update the version and changelog, then merge it into `main` and `develop`.
6. Tag the merge commit on `main` as `vX.Y.Z`. The release workflow publishes the binary.

Do not commit generated build trees or game assets.
