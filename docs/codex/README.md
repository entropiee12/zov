# Optional Codex support

Codex can use repository guidance, task-specific agent roles, and reusable
skills when you choose to use it. None of these files is needed to build, test,
format, or contribute to ZOV. The existing contributor workflow and engineering
policy remain authoritative.

## Discovery and trust

Codex reads this repository's `AGENTS.md` as project guidance. In a trusted
project, it can also load `.codex/config.toml` and the role-specific files named
there. Codex asks you to trust a project before applying project configuration;
do not trust a repository solely to enable its agents. Review repository
configuration as you would other project-controlled instructions.

Skills use the Agent Skills format. Codex searches `.agents/skills` from the
directory where you start it up through the repository root. A skill is a
folder containing `SKILL.md` with `name` and `description` frontmatter.

In Codex CLI and the IDE extension, type `$` to select a skill or use
`/skills` to browse available skills. For example:

```text
$zov-review Review the current changes for correctness and portability.
```

Agent roles are available only when the installed Codex surface supports
subagents and multi-agent tools are enabled. They are optional helpers, not
independent approval or correctness guarantees. Give each delegated task clear
scope and file ownership. A single-agent workflow remains fully supported.

Official references: [Codex configuration and precedence](https://developers.openai.com/codex/config-reference/),
[build skills](https://developers.openai.com/codex/skills/),
[hooks](https://developers.openai.com/codex/hooks/), and the
[configuration schema](https://developers.openai.com/codex/config-schema.json).

## Models and configuration precedence

The checked-in project configuration deliberately does not choose a model.
Use your own Codex account and choose any model available to you. CLI model
selection and named profiles are supported in Codex CLI; other Codex surfaces
may expose different controls.

For local Codex CLI, the documented precedence is explicit command-line
settings, trusted project configuration, the selected profile, user
configuration, managed configuration, system configuration, then built-in
defaults. A nearer trusted project configuration layer takes precedence over
an outer project layer. Project configuration is therefore able to supply
repository defaults while personal model settings remain in your profile or
user configuration.

The profile selected with `--profile NAME` is read from
`$CODEX_HOME/NAME.config.toml`; when `CODEX_HOME` is unset, Codex uses its
default user configuration directory. Profiles layer on the base user config.
See [`maintainer-profiles.md`](maintainer-profiles.md) for optional examples.

## Multi-agent usage

The project sets a maximum of six concurrent agent threads as an upper bound;
it does not ask Codex to launch six agents automatically. For ordinary work,
delegate only independent tasks and usually keep the swarm to two or three
agents. Use a single agent for small or tightly coupled changes. Before
delegating implementation, define separate writable file sets and acceptance
criteria. Keep review independent where practical, then run the repository's
required checks yourself.

Availability varies by Codex version, product surface, and account. Check
`codex --version` and `codex features list` on the machine you use. On the
maintainer's CLI 0.177.1 installation, `multi_agent` was marked deprecated and
`multi_agent_v2` was not enabled by default. Other installations can differ.
If subagents are unavailable, complete the work in the primary session.

Codex CLI 0.177.1 is the version used to validate this setup; it is not a
declared minimum version. Older releases may not understand the current agent
role or skill format. Because this integration is optional, use the normal
contributor workflow if your Codex version does not support these features.

## Optional external integrations

GitHub, Linear, and other MCP connections are not configured or required by
this repository. Use integrations already configured for your own account if
useful. Do not commit credentials, account-specific server settings, or local
machine paths.

This rollout adds no project hooks or command allow-rules. No recurring
Codex-specific check justified adding executable project policy; any future
hook should be reviewed like repository code. Sandbox and approval settings
remain contributor-owned.

## Opting out

You can ignore the Codex files and continue with the regular commands in
[`CONTRIBUTING.md`](../../CONTRIBUTING.md). No Codex installation, account,
subagent feature, skill, or MCP connection is needed for a build, test run, or
pull request. In Codex CLI versions exposing the `multi_agent` feature flag,
`codex --disable multi_agent` disables that feature for the session; check
`codex features list` first because feature names and availability can change.

Do not treat generated agent output as approval. Follow CES, CI, and the normal
review process even when Codex reports that a check passed.
