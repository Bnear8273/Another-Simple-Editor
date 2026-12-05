# Agent instructions

## Project context

This repository uses a single project context. Read [CONTEXT.md](CONTEXT.md) before working on the editor, and consult relevant documents in [docs/](docs/) when changing the behavior they describe. Treat proposed designs as plans, not as descriptions of existing functionality. If a future `docs/adr/` exists, read decisions relevant to the work and flag conflicts rather than silently overriding them.

Preserve user-facing localization through wxWidgets gettext and respect native system appearance unless a design explicitly calls for otherwise. The application uses wxWidgets and native components; avoid introducing a web runtime for editor features.

## Workflow

如果完成小更改就立刻提交并推送。
