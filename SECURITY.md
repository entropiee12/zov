# Zov security policy

If you think you’ve found a vulnerability in the Zov compiler or its embedded package manager, [report it privately on GitHub](https://github.com/entropiee12/zov/security/advisories/new). You can report a suspected issue even if you’re unsure of its impact.

## Versions to report

| Version | What to include |
| --- | --- |
| Latest stable release | The release tag and how you installed it |
| Current development branch | The commit SHA and how you built it |

If you found the issue on an older release, include that version and say whether you were able to check a current build.

## What to include

- Your operating system, architecture, Zov version, and C backend if known.
- The command and flags you used, what you expected, and what happened.
- A minimal input or relevant logs, if you can share them safely through the private report. Remove credentials and personal data first.
- The potential impact and any conditions needed to trigger the issue, if known.

If GitHub’s private form is unavailable, contact the maintainer privately to arrange another reporting channel before sending details. Keep sensitive information out of public issues and pull requests.

## Disclosure

Coordinate public disclosure with the maintainer so there’s time to investigate and prepare a fix or mitigation. Use the [public issue tracker](https://github.com/entropiee12/zov/issues) for ordinary bugs and feature requests.
