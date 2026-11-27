# zmk-feature-default-layer-os

Per-endpoint **and per-OS** default layers for ZMK, with a custom Studio RPC
subsystem so [DYA Studio](https://github.com/lionexile-cpu/dya-studio) can configure
them over BLE/USB.

This is a drop-in replacement for
[`cormoran/zmk-feature-default-layer`](https://github.com/cormoran/zmk-feature-default-layer),
which only supports one default layer per endpoint and exposes no RPC. Use one
or the other, never both: they share the same Kconfig symbols, the same
`zmk,behavior-default-layer` compatible and the same `&df` behavior node.

## What it does

Every endpoint (USB, BLE profile 0..N) holds a value:

| value | meaning                                                    |
| ----- | ---------------------------------------------------------- |
| `>=0` | always use this layer index for that endpoint               |
| `-1`  | unset: fall back to the keymap's own default layer          |
| `-2`  | resolve through the per-OS mapping using the detected OS    |

The per-OS mapping holds one value per OS (`windows`, `macos`, `linux`, `ios`,
`android`), each either a layer index or `-1` for unset. So you can leave every
endpoint on "follow the OS" and just say "macOS uses layer 3".

The resolved layer is applied when the endpoint changes, when the detected OS
changes, and at boot. Everything is persisted through Zephyr settings with the
usual ZMK save debounce.

## Setup

`west.yml`:

```yaml
- name: zmk-feature-default-layer-os
  remote: bakajaan
  revision: main
  path: modules/zmk-feature-default-layer-os
```

`<board>.conf`:

```ini
CONFIG_ZMK_DEFAULT_LAYER=y
CONFIG_ZMK_DEFAULT_LAYER_MIN_INDEX=0
CONFIG_ZMK_DEFAULT_LAYER_MAX_INDEX=4

# Per-OS mapping (requires zmk-feature-os-detection)
CONFIG_ZMK_OS_DETECTION=y
CONFIG_ZMK_DEFAULT_LAYER_OS_MAPPING=y

# Studio UI (requires ZMK Studio with custom RPC subsystems)
CONFIG_ZMK_DEFAULT_LAYER_STUDIO_RPC=y
```

## Keymap behavior

Unchanged from the upstream module:

```dts
#include <dt-bindings/zmk_behavior_default_layer/default_layer.h>

&df DF_SEL 2   // make layer 2 the default for the current endpoint
&df DF_INC     // cycle to the next default layer
```

## Studio RPC

Subsystem identifier: `cormoran__default_layer`.

| request              | effect                                              |
| -------------------- | --------------------------------------------------- |
| `GetState`           | endpoints, per-OS mapping, active endpoint, detected OS, resolved layer |
| `SetEndpointLayer`   | set one endpoint's value (`>=0`, `-1`, `-2`)        |
| `SetOsLayer`         | set one OS's value (`>=0`, `-1`)                    |

Every request answers in the RPC response itself. Nothing is pushed as a
notification: a Studio notification larger than a single BLE indicate (27
bytes) cannot be raised from the system work queue without deadlocking it.

## Migration

The settings key is still `default_layer/settings`. Records written by the
upstream module (one byte per endpoint) are detected by size and migrated on
first boot, so existing per-endpoint choices survive the switch.
