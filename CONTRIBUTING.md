# Contributing to Kiwix Desktop

Thank you for your interest in contributing to Kiwix Desktop! This guide covers
how to report bugs, propose features, and submit pull requests to this
repository.

## Table of Contents

- [Getting Started](#getting-started)
- [Reporting Bugs](#reporting-bugs)
- [Proposing Features](#proposing-features)
- [Submitting a Pull Request](#submitting-a-pull-request)
- [Coding Standards](#coding-standards)
- [Commit Message Conventions](#commit-message-conventions)
- [License](#license)

## Getting Started

### Prerequisites

Kiwix Desktop is written in C++ with Qt 6 and is built with qmake. Before
contributing, make sure you have the following installed:

- **Qt 6.8.3** (modules: `qtwebengine`, `qtwebchannel`, `qtpositioning`,
  `qtserialport` on Linux)
- **libzim** >= 9.0.0, < 10.0.0
- **libkiwix** >= 15.0.0, < 16.0.0
- **aria2** (for download functionality)
- A C++17-compatible compiler

The easiest way to obtain dependencies is via
[kiwix-build](https://github.com/kiwix/kiwix-build).

### Building the Project

Configure and build:

```bash
qmake PREFIX=$HOME/BUILD_linux-x86_64/INSTALL
make
```

On systems where multiple Qt versions are installed, ensure `qmake` uses Qt 6:

```bash
qtchooser -install qt6 $(which qmake6)
export QT_SELECT=qt6
```

See the [README.md](README.md) for full build instructions, including Windows
compilation and troubleshooting tips.

### Running Tests

There is no automated test suite in this repository at the moment. Before
submitting a change, please build the project successfully and manually verify
that your change works as expected.

## Reporting Bugs

Before opening a new issue:

1. Search existing issues to check for duplicates.
2. Verify the bug still occurs in the latest version of Kiwix Desktop.
3. If it is a desktop-specific issue, confirm whether it also occurs (or not)
   in the latest release.

When filing a bug report, include:

- A clear, descriptive title
- Steps to reproduce the bug
- Expected vs. actual behavior
- Screenshots or logs, if applicable
- Debug info (AnkiDroid version, OS, Qt version, etc.)
- Whether you confirmed the issue is not resolved in the latest alpha release

## Proposing Features

Open an issue describing:

- The problem or limitation you encountered
- Your proposed solution
- Any alternatives you considered
- Additional context (screenshots, mocks, links to related issues)

## Submitting a Pull Request

1. **Fork** the repository and create a branch from `main`:

   ```bash
   git checkout -b fix/your-issue-slug main
   ```

2. Make your changes. Keep commits focused and atomic.

3. Run the build to ensure the project compiles without errors or warnings:

   ```bash
   qmake PREFIX=$HOME/BUILD_linux-x86_64/INSTALL
   make
   ```

4. Push your branch to your fork:

   ```bash
   git push origin fix/your-issue-slug
   ```

5. Open a Pull Request against `main`. The PR must pass CI checks before it
   can be reviewed.

### Pull Request Checklist

- [ ] The change builds cleanly with `qmake` + `make`
- [ ] No new compiler warnings are introduced
- [ ] Commit messages follow the conventions below
- [ ] The PR references the related issue (e.g. `Fixes #1234`)
- [ ] The change is focused and does not include unrelated modifications

## Coding Standards

- **Language:** C++17, Qt 6
- **Build system:** qmake (`kiwix-desktop.pro`)
- **Formatting:** Follow the existing code style in the repository
- **Headers:** Include the corresponding header first in each `.cpp` file
- **Warnings:** Treat warnings as errors (`-Werror` is enabled on non-Windows
  builds). Do not introduce new warnings.
- **Qt APIs:** Avoid deprecated Qt APIs (`QT_DISABLE_DEPRECATED_BEFORE=0x060000`
  is defined). New code should not use APIs deprecated before Qt 6.0.

## Commit Message Conventions

Use clear, imperative-style commit messages. When a commit fixes an issue,
reference it in the message:

```
Fix #1234: Short description of the change

Longer explanation of what was changed and why, if needed.
```

Examples:
- `Fix #1510: Add Language column to library view`
- `Add dark UI theme version`
- `Use theme colors for choice box list items`

## Communication

Available communication channels:

- [Web Public Chat channel](https://chat.kiwix.org)
- [Email](mailto:contact+android@kiwix.org)
- [Mailing list](mailto:kiwix-developer@lists.sourceforge.net)
- [Slack](https://slack.kiwix.org/): #android channel
  [Get an invite](https://slack-invite.kiwix.org/)
- IRC: `#kiwix` on `ircs://irc.libera.chat:6697`
  ([Webchat](https://chat.kiwix.org/))

For more information, see
[https://wiki.kiwix.org/wiki/Communication](https://wiki.kiwix.org/wiki/Communication).

## License

By contributing to Kiwix Desktop, you agree that your contributions will be
licensed under the [GPLv3](LICENSE) or later.
