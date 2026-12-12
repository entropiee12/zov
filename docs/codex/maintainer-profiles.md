# Optional maintainer profiles

These examples are for the ZOV maintainer's own Codex setup. They are not
required by ZOV contributors and are not repository defaults. Each block is a
separate profile file; save it as `$CODEX_HOME/<name>.config.toml` (or
`~/.codex/<name>.config.toml` when `CODEX_HOME` is unset). They layer on the
existing user configuration and leave the base `config.toml` untouched.

Run Codex with the profile name, for example:

```sh
codex --profile zov
```

The slugs below were present in the maintainer's Codex CLI model catalog on
2026-12-11. Model access can vary by account and may change; replace a model
with one available in your account if needed. Repository configuration has
higher precedence than profile values, while explicit command-line model
selection can override the profile.

## `zov-fast.config.toml`

For small changes and quick exploration.

```toml
model = "gpt-6-luna"
model_reasoning_effort = "low"

[agents]
enabled = true
default_subagent_model = "gpt-6-luna"
default_subagent_reasoning_effort = "low"
```

## `zov.config.toml`

For everyday ZOV development: Luna High for the primary session, Luna Low for
subagents. Usually delegate only two or three independent tasks.

```toml
model = "gpt-6-luna"
model_reasoning_effort = "high"

[agents]
enabled = true
default_subagent_model = "gpt-6-luna"
default_subagent_reasoning_effort = "low"
```

## `zov-swarm.config.toml`

For substantial work with up to six genuinely independent workstreams. The
profile does not start agents automatically.

```toml
model = "gpt-6-luna"
model_reasoning_effort = "high"

[agents]
enabled = true
default_subagent_model = "gpt-6-luna"
default_subagent_reasoning_effort = "low"
```

## `zov-architecture.config.toml`

For architectural decisions where Sol is available. Keep routine exploration
and implementation on Luna unless the task warrants escalating them.

```toml
model = "gpt-6.2-sol"
model_reasoning_effort = "high"

[agents]
enabled = true
default_subagent_model = "gpt-6-luna"
default_subagent_reasoning_effort = "low"
```

## `zov-review.config.toml`

For a high-impact independent review. Keep the reviewer separate from the
implementation agent when practical.

```toml
model = "gpt-6.2-sol"
model_reasoning_effort = "high"

[agents]
enabled = true
default_subagent_model = "gpt-6-luna"
default_subagent_reasoning_effort = "low"
```

## `zov-release.config.toml`

For release readiness checks and preparation. This profile does not authorize
publishing a release, changing a tag, or bypassing project review.

```toml
model = "gpt-6-luna"
model_reasoning_effort = "high"

[agents]
enabled = true
default_subagent_model = "gpt-6-luna"
default_subagent_reasoning_effort = "low"
```

The shared repository config caps simultaneous subagent threads at six. The
profile examples above do not raise that cap, and the swarm profile does not
mean six agents should be used for every task. For routine development, ask for
only the small number of agents the independent work requires.
