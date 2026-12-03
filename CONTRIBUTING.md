# Contributing to JERICHO

- **Building:** follow "Building" in [README.md](README.md) (Windows: `windows_dev_prepare.ps1`;
  Linux: `linux_dev_prepare.sh`, then `make config=release_x64` in `src_rebuild/build`).
  CI ([docs/CI.md](docs/CI.md)) is the reference build.
- **Engine hooks and modules:** [src_rebuild/Game/C/JERICHO/docs/HOOKS.md](src_rebuild/Game/C/JERICHO/docs/HOOKS.md)
  and [events.md](src_rebuild/Game/C/JERICHO/docs/events.md).
- **Before a pull request:** `python tools/doccheck.py` must pass, and record user-facing
  changes in [CHANGELOG.md](CHANGELOG.md). The first paragraph under that release's
  `## vX.Y.Z` heading must be a short plain summary of every change in the release;
  the sections below it hold the details.
- **No AI-agent attribution in commits:** no `Co-Authored-By`, `Claude-Session`,
  `Made-with:`, `Generated with ...` or bot author/committer for Claude, Cursor, Copilot,
  Codex, Gemini, Aider, Devin or any other coding agent. Run `python tools/install_hooks.py`
  once per clone (Windows and Linux): the `commit-msg` hook strips those lines and the
  `pre-push` hook checks what you push; `--all-mods` does the same for every mod repo
  under `JERICHO/MODS`. CI fails a push or PR that adds such a commit; already-shipped
  history is exempt. Alternative: `git config core.hooksPath .githooks` (same rules,
  tracked hooks). Details in [docs/CI.md](docs/CI.md).
- Bugs and requests: https://github.com/Njurse/JERICHO/issues

The upstream REDRIVER2 project's guidelines still apply to stock engine code:
https://github.com/OpenDriver2/REDRIVER2/wiki/Contributing-to-project
