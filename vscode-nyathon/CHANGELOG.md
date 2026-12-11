# Changelog

## 1.0.0
- Version number moves to 1.0.0 with the Nyathon 1.0 release; no behavior changes.

## 0.6.0
- First version of the extension: Nyathon highlighting, snippets, language configuration and
  a packaging script that builds the .vsix without any downloads.
- Commands Run File, Run Selection, Check File and Open REPL.
- Live error squiggles for every error (the cap note shows as Information), hover and completion from `--help-json`.
- Works in folders VS Code has not trusted (Restricted Mode): everything but running stays on;
  Run File, Run Selection and Open REPL ask you to trust the folder first. Before this fix the
  whole extension, highlighting included, was turned off there (found in the first hand check).
