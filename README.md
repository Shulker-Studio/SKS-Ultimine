# SKS-Ultimine

100% clean-room chain mining and shape excavation plugin for LeviLamina `26.60.*` (part of the Shulker-Studio SKS suite).

## Features (Planned & In Progress)

- Public header-only API (`include/sks/ultimine/`): `UltimineTypes.h`, `IUltimineService.h`, `PreUltimineEvent.h`
- Split configuration: `config.json` (flat typed config via `ll::config`) and `blocks.json` (lenient, sorted rule registry with atomic saves)
- Six mining modes: Shapeless, SmallTunnel (1x2), LargeTunnel (3x3), SmallSquare (2x2), MiningTunnel, EscapeTunnel
- Soft integration with `SKS-Ranks` and `SKS-Lands`

## Dependencies

- Required: `LeviLamina 26.60.*`, `SKS-Core ^0.1.0`
- Optional: `SKS-Ranks`, `SKS-Lands`

## Build

```powershell
xmake f -p windows -a x64 -m release --target_type=server -y
xmake
```

Run standalone unit tests:

```powershell
xmake build block_rule_registry_test
xmake run block_rule_registry_test
```

## License

GNU Affero General Public License v3.0 (AGPL-3.0). See [LICENSE](LICENSE).
