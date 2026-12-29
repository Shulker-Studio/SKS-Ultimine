# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Project scaffold, AGPL-3.0 license, server-only CI/release workflows, and `SKS-Core` / optional `SKS-Ranks` & `SKS-Lands` manifest metadata.
- Header-only public API in `include/sks/ultimine/`: `UltimineTypes.h`, `IUltimineService.h`, `PreUltimineEvent.h`.
- `PreUltimineEvent` emitter registration.
- `UltimineConfigManager` (`config.json`) with JSON pre-validation, clamping, and i18n loading.
- Pure C++20 `BlockRuleRegistry` (`blocks.json`) with SAX depth guard, lenient parsing, sorted serialization, atomic writes, and built-in log/ore presets.
- Standalone `block_rule_registry_test` unit test binary.
