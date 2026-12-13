# Agent Instructions — EvaPulse

## Git & Attribution Rules
- **Never** add `Co-Authored-By:` trailers, AI attribution lines, or generator footers to commit messages, pull requests, or code comments.
- **Never** override `git config` author/committer name or email (`--author`, `GIT_AUTHOR_*`, `GIT_COMMITTER_*`). Commits must use the user's configured Git identity.
- **Maximize commits (small, frequent, atomic commits):** Break work into small, logical increments and commit after each individual change (e.g., each new file, config tweak, bug fix, doc update, or sub-feature) rather than batching multiple changes into one large commit.

## Repo Conventions
- Keep large raw or auto-generated media binaries (`.mp4`, `.mp3`, `.mjpeg`, `music.h`, `video_blob.S`) out of Git; track source code, converter scripts, and documentation only.
- Keep hardware pin definitions modular so firmware can move cleanly between ESP32 DevKit, ESP32-C3, and ESP32-S3 targets.
