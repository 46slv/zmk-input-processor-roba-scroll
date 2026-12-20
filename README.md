# zmk-input-processor-roba-scroll

A ZMK input processor that combines retained automatic axis selection,
active scroll scaling, velocity tracking, and inertial coasting in one state
machine.

It was developed for the roBa trackball keyboard, but the processor is not
tied to a specific sensor or shield. Initial movement is buffered while an
axis is selected, then flushed on the chosen wheel axis instead of being lost.
The same scale and state are used for active movement and direct-HID coast, so
the release transition does not introduce a separate scaler step.

## Features

- Automatic dominant-axis selection with configurable ratios and hysteresis
- Optional angular snap sectors with a rotatable physical-input center
- Retained low-speed and short-flick input during axis selection
- Shared active/coast scaling with independent X/Y fractional remainders
- Optional active-only low-speed gain or distance-neutral eager quantization
- Direction-aware active remainders for immediate slow reversals
- Inertial coast with EMA velocity, flick gates, decay, friction, and limits
- Horizontal, vertical, automatic snap, and explicit free-2D operation
- Per-axis inversion plus optional modifier-based swap and unlock
- State reset when the configured layer turns off or the HID endpoint changes

## Installation

Add the module to `config/west.yml`:

```yaml
manifest:
  remotes:
    - name: 46slv
      url-base: https://github.com/46slv
  projects:
    - name: zmk-input-processor-roba-scroll
      remote: 46slv
      revision: main
  self:
    path: config
```

Run `west update` after changing the manifest.

## Configuration

Define the processor in a central-side overlay. On split keyboards, keep this
node and its input listener off peripheral builds because coast reports are
sent through the central HID endpoint.

```dts
/ {
    scroll: scroll {
        compatible = "zmk,input-processor-roba-scroll";
        #input-processor-cells = <0>;

        axis-mode = <0>;
        snap-x-ratio = <5 8>;
        snap-y-ratio = <1 1>;
        snap-vertical-sector-deg = <120>;
        snap-angle-offset-deg = <30>;
        snap-events = <2>;
        snap-immediate = <200>;
        snap-lock-ms = <175>;
        snap-lock-events = <8>;
        snap-idle-ms = <175>;
        snap-switch = <1>;

        axis = <0>;
        layer = <11>;
        scale = <4>;
        scale-div = <60>;
        active-low-speed-threshold = <20>;
        active-low-speed-boost = <0>;
        active-low-speed-eager = <500>;
        tick = <8>;
        gain = <500>;
        blend = <500>;
        start = <12>;
        move = <20>;
        min-events = <4>;
        friction = <14>;
        stop = <3>;

        invert-y;
    };
};
```

Place it directly after an XY-to-wheel mapper:

```dts
scroller {
    layers = <11>;
    input-processors =
        <&zip_xy_to_scroll_mapper>,
        <&scroll>;
    process-next;
};
```

`scale` and `scale-div` apply to both active and coast output. Do not add a
second scroll scaler after this processor. Keep pointer acceleration out of
the scroll chain unless its effect on flick detection is intentional.

`friction` is subtracted from the tracked fixed-point input velocity (before
`scale`/`scale-div`) using `floor(friction * 256 / 1000)`. It is intentionally
kept in these units so existing hardware-tuned presets keep their behavior;
the binding documents the effective conversion rather than treating `friction`
as a per-output-unit permille.

`active-low-speed-threshold` and `active-low-speed-boost` affect only active
events below the threshold. The boost is strongest at the smallest nonzero
delta and tapers linearly to zero, leaving velocity tracking, inertia arming,
medium/high active input, and coast output unchanged. A value of `250` means
up to 25 percent additional active scale. Both properties default to zero.

`active-low-speed-eager` advances the first low-speed whole unit without
increasing continuous scroll distance. A value of `500` uses nearest-unit
quantization below the threshold: the early unit is retained as negative
remainder and repaid by later same-direction input. Reversing direction clears
only the old axis remainder, so a slow reversal does not pause while cancelling
fractional movement from the previous direction. It defaults to zero.

`decel-samples` controls in-event deceleration arming (default `3`). Set it to
`0` to disable in-event arming: coast then starts only from release/stop
detection, so continuing slow input never launches inertia while the ball is
still being moved.

When `CONFIG_ZMK_POINTING_SMOOTH_SCROLLING` is enabled, direct-HID coast reports
are normalized with the same HID Resolution Multiplier factor as the input
listener's active path (`roba_resolution_scale`). Pair this with a ZMK listener
that emits the scaled value using the physical multiplier `P = L + 1`; the
default `wheel = 15` (`P = 16`) is the identity and leaves output unchanged.

The example above is the current roBa low-speed trial preset. Sensor CPI,
polling rate, host smooth-scrolling support, and desired feel can require
different values. All supported properties and defaults are documented in
[`dts/bindings/zmk,input-processor-roba-scroll.yaml`](dts/bindings/zmk,input-processor-roba-scroll.yaml).

## Axis Modes

- `axis-mode = <0>`: automatically select and lock X or Y.
- `axis-mode = <1>`: pass both axes for free 2D scrolling.
- `axis = <0>`: track inertia on both possible axes; use this with auto snap.
- `axis = <1>` / `<2>`: constrain inertia to Y / X for dedicated layers.

The selector retains signed X/Y movement while undecided. Once it selects an
axis, all buffered movement on that axis is emitted. Cross-axis movement is
also retained during the lock window and emitted if an axis switch succeeds.

Set `snap-vertical-sector-deg` from `1` through `179` to use angular sectors.
The value is the width assigned to each of up and down; each horizontal
direction receives `180 - snap-vertical-sector-deg`. For example, `120` gives
up/down 120 degrees each and left/right 60 degrees each. Zero keeps the legacy
ratio selector.

`snap-angle-offset-deg` rotates the sector centers in physical input
coordinates before `invert-x` or `invert-y` is applied. Positive values rotate
the vertical center toward negative X (left), so `30` shifts it left by 30
degrees. This rotates classification boundaries only; output remains on the
selected HID wheel axis and keeps the existing per-axis scale.

## Runtime Configuration

`include/zmk/roba_scroll_runtime.h` exposes the live tuning API used by a
transport module (for example a Raw HID command handler):

- `roba_scroll_runtime_get_status()` / `roba_scroll_runtime_get_field()`
  report ABI version 1, 26 fixed field ids (`ROBA_SCROLL_FIELD_SCALE` = 1
  through `ROBA_SCROLL_FIELD_SNAP_IDLE_MS` = 26), min/max bounds, current
  RAM values, DT defaults, and the persisted baseline.
- `roba_scroll_runtime_set_fields()` validates the whole batch first, applies
  atomically to RAM only, recomputes derived fixed-point fields, and resets
  the active gesture/coast/remainder/axis-lock state.  Any invalid id or
  out-of-range value returns `-EINVAL` with no change.
- `roba_scroll_runtime_save()` writes the fixed 108-byte little-endian blob
  `[version=1][field_count=26][reserved=0][int32 values...]` to
  `settings_save_one("roba/scroll", ...)`; if the current configuration
  equals the DT defaults it calls `settings_delete("roba/scroll")` instead.
  Without `CONFIG_SETTINGS` it returns `-ENOTSUP`.
- `roba_scroll_runtime_revert()` restores the saved baseline (or DT defaults)
  in RAM; `roba_scroll_runtime_reset()` deletes the stored key and restores
  DT defaults.
- On boot, `roba_scroll_settings_set()` validates size, version, reserved
  bytes, and every field range.  Invalid blobs are warned about and ignored,
  leaving DT defaults active.

`CONFIG_ROBA_SCROLL_RUNTIME` defaults to `y` and can be disabled to compile
only `-ENOTSUP` API stubs.  The runtime API targets the first status-okay
`zmk,input-processor-roba-scroll` DT instance and serialises against the
input/tick/stop work handlers with a per-instance `k_mutex`.

## Tests

The host tests require a C11 compiler and Make:

```sh
make -C tests clean test
make -C tests clean
```

The suite contains 232 fixed-point math checks, axis-lock state-machine tests
for retained input, immediate selection, switching, idle reset, free mode,
zero-axis keepalive, saturation, and extreme vectors, plus processor
integration tests built with both `CONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0`
and `=1` (597 and 632 checks). The integration tests cover release-only coast
arming, HID sync preservation, gesture/stale timeout at uptime zero, extreme
and saturated input, opposite-direction output symmetry, and smooth remainder
reset on idle, direction reversal, layer off, and endpoint change.

Runtime API tests (`tests/test_runtime.c`) run across all four combinations
of `CONFIG_ZMK_POINTING_SMOOTH_SCROLLING=0/1` and `CONFIG_SETTINGS=0/1`,
checking field metadata, batch atomicity, derived fixed-point recomputation,
state reset on apply, Magic Trackpad fit profiles B/C/E switching in the
processor, and the save/load/revert/reset lifecycle including corrupted-blob
fallback. CI also reruns the full suite under ASan/UBSan.

## Hardware Status

The base `4/60` preset is verified on a roBa split keyboard with a PMW3610
sensor at an 8 ms scroll tick. Active vertical/horizontal scrolling, small
flicks, axis snap, direction mapping, and inertial coast were accepted on
hardware. The eager low-speed quantizer remains a hardware trial.

## Attribution

The inertia state machine and fixed-point math are derived from
[`mjmjm0101/zmk-input-processor-scroll-inertia`](https://github.com/mjmjm0101/zmk-input-processor-scroll-inertia)
at commit `f7dadef`, licensed under MIT. Axis-selection behavior was informed
by [`kot149/zmk-scroll-snap`](https://github.com/kot149/zmk-scroll-snap) at
commit `dd21a0f`, also licensed under MIT. This module adds retained selection,
shared active/coast scaling, coordinated resets, and one integrated state.

## License

MIT. See [LICENSE](LICENSE).
