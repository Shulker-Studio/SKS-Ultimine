# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- Project scaffold, AGPL-3.0 license, server-only CI/release workflows, and `SKS-Core` / optional `SKS-Ranks` & `SKS-Lands` manifest metadata (U1.1).
- Header-only public API in `include/sks/ultimine/`: `UltimineTypes.h`, `IUltimineService.h`, and cancellable `PreUltimineEvent.h` with emitter registration (U1.1).
- Split configuration: `UltimineConfigManager` (`config.json` with validation/clamping and i18n loading) and pure C++20 `BlockRuleRegistry` (`blocks.json` with SAX depth guard, lenient parsing, sorted serialization, atomic writes, and built-in log/ore presets), plus `block_rule_registry_test` (U1.1).
- Pure C++20 engine (`GridPos`, `BlockPosHash`, `BlockBfs`, `ShapeGenerator`, `DurabilityMath`) with zero `mc/`/`ll/` dependencies, standalone `ultimine_engine_test`, and CPU throughput benchmark (U1.2, U3.2).
- SQLite `sks_ultimine_prefs` persistence (`UltimineRepository`) with in-memory cache/cooldowns and single-loop `ConditionVariable` `TaskDispatcher` with 1-tick deferred confirmation (U1.3).
- BDS 26.60 `BlockBreakAdapter` using safe `flags=3` block destruction, `ProcessingBlocks` reentrancy guard, and optional `collectDropsToAnchor` item teleport aggregation (default `false`) (U2.1, U3.2).
- `UltimineTask` safe state machine (UUID re-lookup, Mending-aware tool fingerprint, food exhaustion, copy-on-write durability clamping), `SKS-Ranks` (10 registered permission nodes), `SKS-Lands` integration, `IUltimineService`, and `SKS-Core` PAPI placeholders (`sks_ultimine_enabled`, `sks_ultimine_mode`) (U2.2).
- `/ultimine` (`/um`) command, 4 GUI forms (`sks.ultimine.main`, `modes`, `blocks`, `block_edit`), `/sks` UI Hub entry, and `zh_CN`/`en_US` localization (U3.1).

### Fixed

- Reject non-finite and fractional floating-point dropdown indices in `UltimineForms` (`extractDropdownIndex`) so invalid values fall back cleanly (U3.2).
